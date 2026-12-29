#pragma once
#include <QDateTime>
#include <QFile>
#include <QProcess>
#include <QQueue>
#include <QtEndian>
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>

namespace shutter {

struct LiveMatroska {
    static QByteArray number(quint64 value) {
        QByteArray out(8, '\0');
        qToBigEndian(value, out.data());
        return out;
    }
    static QByteArray element(const char* id, const QByteArray& body) {
        return QByteArray::fromHex(id) + number(quint64(body.size()) | 1ull << 56) + body;
    }
    static QByteArray trackHeader(const QByteArray& track) {
        const auto hex = [](const char* bytes) { return QByteArray::fromHex(bytes); };
        return element("1a45dfa3", element("4286", hex("01")) + element("42f7", hex("01")) +
                                       element("42f2", hex("04")) + element("42f3", hex("08")) +
                                       element("4282", "matroska") + element("4287", hex("04")) +
                                       element("4285", hex("02"))) +
               hex("1853806701ffffffffffffff") +
               element("1549a966", element("2ad7b1", hex("03e8")) + element("4d80", "Solar") +
                                       element("5741", "Solar")) +
               element("1654ae6b", element("ae", track));
    }
    static QByteArray cluster(qint64 us, bool key, const QByteArray& data) {
        return element("1f43b675",
                       element("e7", number(us)) +
                           element("a3", QByteArray::fromHex(key ? "81000080" : "81000000") + data));
    }
};

// Passes 48 kHz stereo PCM from parec to FFmpeg as live Matroska, so every block carries the time
// it was captured. FFmpeg can then align it with the picture and fill gaps with silence.
class AudioTap : private LiveMatroska {
    static constexpr int frame = 4, rate = 48000;
    static constexpr qsizetype limit = 4 * frame * rate;
    struct Chunk {
        qint64 time;
        QByteArray pcm;
    };
    QFile writer;
    QByteArray head, rest;
    qsizetype headSound = 0, queued = 0;
    QQueue<Chunk> queue;
    qint64 start = 0, samples = 0;
    bool silent = false, idle = false;

    static qint64 now() {
        return QDateTime::currentMSecsSinceEpoch() * 1000;
    }
    static qint64 length(qint64 count) {
        return count * 1'000'000 / rate;
    }
    qint64 end() const {
        return start + length(samples);
    }
    static QByteArray header() {
        const auto hex = [](const char* bytes) { return QByteArray::fromHex(bytes); };
        const auto sound =
            element("b5", hex("473b8000")) + element("9f", hex("02")) + element("6264", hex("10"));
        const auto track = element("d7", hex("01")) + element("73c5", hex("01")) +
                           element("83", hex("02")) + element("9c", hex("00")) +
                           element("86", "A_PCM/INT/LIT") + element("e1", sound);
        return trackHeader(track);
    }
    void push(QByteArray pcm) {
        const auto time = end();
        samples += pcm.size() / frame;
        if (silent)
            pcm.fill(0);
        if (queued + pcm.size() > limit)
            return;
        queued += pcm.size();
        queue.enqueue({time, std::move(pcm)});
    }
    void flush() {
        while (writer.isOpen()) {
            if (head.isEmpty()) {
                if (queue.isEmpty())
                    return;
                const auto chunk = queue.dequeue();
                queued -= chunk.pcm.size();
                headSound = chunk.pcm.size();
                head = cluster(chunk.time, true, chunk.pcm);
            }
            const auto wrote = ::write(writer.handle(), head.constData(), head.size());
            if (wrote < 0 && errno == EINTR)
                continue;
            if (wrote <= 0)
                return;
            head.remove(0, wrote);
        }
    }

  public:
    QProcess source;

    bool open(QFile& reader) {
        close();
        int fds[2];
        if (pipe2(fds, O_CLOEXEC) != 0)
            return false;
        const bool ok = reader.open(fds[0], QIODevice::ReadOnly, QFileDevice::AutoCloseHandle) &&
                        writer.open(fds[1], QIODevice::WriteOnly, QFileDevice::AutoCloseHandle);
        if (!ok || fcntl(fds[1], F_SETFL, O_NONBLOCK) < 0)
            return false;
        head = header();
        return true;
    }
    void read() {
        rest += source.readAllStandardOutput();
        const auto whole = rest.size() / frame * frame;
        if (!whole)
            return;
        const auto count = whole / frame;
        const auto arrived = now() - length(count);
        if (!start || idle || arrived - end() > 60'000) {
            start = start ? std::max(arrived, end()) : arrived;
            samples = 0;
            idle = false;
        }
        push(rest.first(whole));
        rest.remove(0, whole);
        flush();
    }
    void keepAlive() {
        const auto lag = start ? now() - end() : 0;
        if (lag > 250'000) {
            push(QByteArray((lag - 100'000) * rate / 1'000'000 * frame, '\0'));
            idle = true;
        }
        flush();
    }
    void mute(bool on) {
        silent = on;
        if (!on)
            return;
        for (auto& chunk : queue)
            chunk.pcm.fill(0);
        const auto sound = std::min(headSound, head.size());
        std::fill(head.end() - sound, head.end(), '\0');
    }
    void close() {
        writer.close();
        queue.clear();
        head.clear();
        rest.clear();
        headSound = queued = 0;
        start = samples = 0;
        idle = false;
    }
};

} // namespace shutter
