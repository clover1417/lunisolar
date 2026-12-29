#pragma once
#include <QFile>
#include <QStringList>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
namespace shutter {
struct CameraMode {
    QString format;
    int width = 0, height = 0, rate = 0;
    QStringList input(QString device) const {
        QStringList args{"-f", "v4l2", "-timestamps", "abs"};
        if (width && height)
            args << "-input_format" << format << "-video_size"
                 << QString("%1x%2").arg(width).arg(height);
        if (rate)
            args << "-framerate" << QString::number(rate);
        return args << "-i" << device;
    }
};
inline CameraMode cameraMode(QString path, int fps, bool overlay) {
    QFile file(path);
    CameraMode best;
    if (!file.open(QFile::ReadOnly | QFile::Unbuffered))
        return best;
    qint64 score = 0;
    v4l2_fmtdesc fmt{};
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    for (; ioctl(file.handle(), VIDIOC_ENUM_FMT, &fmt) == 0; fmt.index++) {
        QString format;
        if (fmt.pixelformat == V4L2_PIX_FMT_MJPEG)
            format = "mjpeg";
        else if (fmt.pixelformat == V4L2_PIX_FMT_YUYV)
            format = "yuyv422";
        else if (fmt.pixelformat == V4L2_PIX_FMT_NV12)
            format = "nv12";
        else
            continue;
        v4l2_frmsizeenum sizes{};
        sizes.pixel_format = fmt.pixelformat;
        for (; ioctl(file.handle(), VIDIOC_ENUM_FRAMESIZES, &sizes) == 0; sizes.index++) {
            if (sizes.type != V4L2_FRMSIZE_TYPE_DISCRETE)
                continue;
            int w = sizes.discrete.width, h = sizes.discrete.height;
            if (w > (overlay ? 1280 : 1920) || h > (overlay ? 720 : 1080))
                continue;
            v4l2_frmivalenum times{};
            times.pixel_format = fmt.pixelformat;
            times.width = w;
            times.height = h;
            for (; ioctl(file.handle(), VIDIOC_ENUM_FRAMEINTERVALS, &times) == 0; times.index++) {
                if (times.type != V4L2_FRMIVAL_TYPE_DISCRETE || !times.discrete.numerator)
                    continue;
                int rate = qRound(double(times.discrete.denominator) / times.discrete.numerator);
                qint64 rank = qMin(rate, fps) * 10000000LL + w * h - qAbs(rate - fps);
                if (rank > score) {
                    score = rank;
                    best = {format, w, h, rate};
                }
            }
        }
    }
    return best;
}
} // namespace shutter
