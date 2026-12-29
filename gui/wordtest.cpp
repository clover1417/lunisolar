#include "words.h"
#include "insight.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QJsonDocument>
#include <QTimer>
#include <QUrlQuery>
#include <iostream>
#define CHECK(x)                                                                                       \
    do {                                                                                               \
        if (!(x)) {                                                                                    \
            std::cerr << "failed line " << __LINE__ << " : " << #x << "\n";                            \
            return 1;                                                                                  \
        }                                                                                              \
    } while (false)
#define SAME(a, b)                                                                                     \
    do {                                                                                               \
        if (const QString x = a, y = b; x != y) {                                                      \
            std::cerr << "failed line " << __LINE__ << "\n--- got\n"                                   \
                      << x.toStdString() << "\n--- expected\n"                                         \
                      << y.toStdString() << "\n";                                                      \
            return 1;                                                                                  \
        }                                                                                              \
    } while (false)

namespace {
struct Text {
    qreal x, y;
    QString text;
    qreal size = 16;
    bool mono = false;
};
qreal span(const QString& word, const Text& t) {
    if (t.mono)
        return word.size() * t.size * .6;
    qreal width = 0;
    for (QChar c : word)
        width += t.size * (QStringLiteral("iljt.,:!'").contains(c) ? .27
                           : QStringLiteral("mwMW@").contains(c)   ? .82
                                                                   : .53);
    return width;
}
Words::Page page(const QList<Text>& texts, bool read = true) {
    QList<Words::Line> found;
    QList<QList<Words::Word>> words;
    for (const Text& t : texts) {
        QList<Words::Word> row;
        qreal x = t.x;
        for (const QString& word : t.text.split(' ')) {
            const qreal width = span(word, t);
            if (!word.isEmpty())
                row.append({word, QRectF(x, t.y, width, t.size)});
            x += width + t.size * (t.mono ? .6 : .28);
        }
        Words::Line line;
        line.area = row.first().box | row.last().box;
        line.found = found.size();
        found.append(line);
        words.append(row);
    }
    Words::Page page;
    page.lay(found);
    if (read)
        for (int n = 0; n < words.size(); n++)
            page.fill(n, words[n]);
    return page;
}
QString whole(const QList<Text>& texts) {
    auto sheet = page(texts);
    sheet.selectAll();
    return sheet.text();
}
QPointF at(const Words::Page& page, const QString& word, qreal along = .5) {
    for (const auto& line : page.lines())
        for (const auto& w : line.words)
            if (w.text == word)
                return {w.box.left() + along * w.box.width(), w.box.center().y()};
    return {-1, -1};
}

int order() {
    SAME(
        whole({{420, 100, "right side opens with this line of text"},
               {40, 124, "and goes on until the column has ended."},
               {40, 20, "One headline over both of the columns here", 34},
               {420, 124, "and it is read after the left side is done."},
               {40, 100, "left side opens with a line that is full"},
               {420, 148, "Then the page stops."},
               {40, 148, "Then the eye moves up."}}),
        "One headline over both of the columns here\n\n"
        "left side opens with a line that is full and goes on until the column has ended. Then the eye "
        "moves up.\n\n"
        "right side opens with this line of text and it is read after the left side is done. Then the "
        "page stops.");
    SAME(whole({{40, 20, "Name"},
                {200, 20, "City"},
                {360, 20, "Age"},
                {40, 50, "Anna"},
                {200, 50, "Lyon"},
                {360, 50, "31"},
                {40, 80, "Minh"},
                {200, 80, "Hue"},
                {360, 80, "27"}}),
         "Name\tCity\tAge\nAnna\tLyon\t31\nMinh\tHue\t27");
    const auto text = whole({{20, 100, "Home"},
                             {20, 130, "About"},
                             {20, 160, "Contact"},
                             {20, 190, "Imprint"},
                             {160, 100, "The article starts here and runs across the wide part"},
                             {160, 124, "of the page with several lines that wrap on the right"},
                             {160, 148, "and nobody wants the menu to appear in the middle of"},
                             {160, 172, "a sentence when they copy it."}});
    SAME(text,
         "Home\nAbout\nContact\nImprint\n\nThe article starts here and runs across the wide part of "
         "the page with several lines that wrap on the right and nobody wants the menu to appear in "
         "the middle of a sentence when they copy it.");
    return 0;
}

int breaks() {
    SAME(whole({{40, 20, "A paragraph wraps at the right edge of its own column"},
                {40, 44, "and the parts become one line again when it is copied."},
                {40, 68, "This short line ends early."},
                {40, 92, "So the next sentence starts on a line of its own here"},
                {40, 160, "Another paragraph follows after some free space, and it"},
                {40, 184, "wraps as well."}}),
         "A paragraph wraps at the right edge of its own column and the parts become one line again "
         "when "
         "it is copied. This short line ends early.\nSo the next sentence starts on a line of its own "
         "here\n\nAnother paragraph follows after some free space, and it wraps as well.");
    SAME(whole({{40, 20, "- first item of a list that is quite long already"},
                {40, 44, "- second item of a list that is quite long as well"},
                {40, 68, "- third item"}}),
         "- first item of a list that is quite long already\n- second item of a list that is quite "
         "long as "
         "well\n- third item");
    const qreal c = 16 * .6;
    SAME(whole({{40, 20, "fn main() {", 16, true},
                {40 + 4 * c, 44, "let a = b + c;", 16, true},
                {40 + 4 * c, 68, "if a > 20 {", 16, true},
                {40 + 8 * c, 92, "return a;     // early", 16, true},
                {40 + 4 * c, 116, "}", 16, true},
                {40 + 4 * c, 164, "let next = a + 1;", 16, true},
                {40, 188, "}", 16, true}}),
         "fn main() {\n    let a = b + c;\n    if a > 20 {\n        return a;     // early\n    }\n\n  "
         "  "
         "let next = a + 1;\n}");
    return 0;
}

int selection() {
    auto sheet = page({{40, 20, "alpha beta gamma delta epsilon"},
                       {40, 44, "zeta eta theta iota kappa"},
                       {40, 68, "lambda mu nu xi omicron"}});
    sheet.press(at(sheet, "gamma", 0), 1, false);
    CHECK(!sheet.selected());
    sheet.drag(at(sheet, "theta", 1));
    SAME(sheet.text(), "gamma delta epsilon zeta eta theta");
    CHECK(sheet.marks().size() == 2);
    sheet.drag(at(sheet, "beta", 0));
    SAME(sheet.text(), "beta");
    sheet.press(at(sheet, "mu", 1), 1, true);
    CHECK(sheet.text().startsWith("gamma") && sheet.text().endsWith("mu"));
    sheet.press(at(sheet, "eta"), 2, false);
    SAME(sheet.text(), "eta");
    sheet.drag(at(sheet, "iota"));
    SAME(sheet.text(), "eta theta iota");
    sheet.press(at(sheet, "eta"), 3, false);
    SAME(sheet.text(), "zeta eta theta iota kappa");
    sheet.press(at(sheet, "eta"), 1, false);
    CHECK(!sheet.selected());
    sheet.press({14, 28}, 1, false);
    sheet.drag(at(sheet, "mu", 1));
    SAME(sheet.text(), "alpha beta gamma delta epsilon zeta eta theta iota kappa lambda mu");
    CHECK(sheet.marks().size() == 3);
    sheet.press(at(sheet, "mu", 1), 1, false);
    sheet.drag({14, 28});
    SAME(sheet.text(), "alpha beta gamma delta epsilon zeta eta theta iota kappa lambda mu");
    sheet.press(at(sheet, "gamma", .2), 1, false);
    sheet.drag(at(sheet, "gamma", .8));
    SAME(sheet.text(), "amm");
    const QPointF betweenRows{40, 41};
    sheet.press(betweenRows, 1, false, 6);
    sheet.drag(at(sheet, "eta", 1));
    SAME(sheet.text(), "zeta eta");
    sheet.press(at(sheet, "eta", 1), 1, false, 6);
    sheet.drag(betweenRows);
    SAME(sheet.text(), "zeta eta");
    auto accent = page({{40, 20, "ábc"}});
    accent.press({40, 28}, 1, false);
    accent.drag(at(accent, "ábc", 1. / 3));
    SAME(accent.text(), "á");
    sheet.press({600, 300}, 1, false);
    CHECK(!sheet.selected());
    sheet.press(at(sheet, "beta"), 2, false);
    sheet.step(1, 0);
    SAME(sheet.text(), "beta gamma");
    sheet.step(-1, 0);
    SAME(sheet.text(), "beta");
    sheet.step(-1, 0);
    SAME(sheet.text(), "alpha beta");
    sheet.press(at(sheet, "beta"), 2, false);
    sheet.step(0, 1);
    CHECK(sheet.text().startsWith("beta gamma delta epsilon zeta"));
    sheet.selectAll();
    sheet.step(-1, 0);
    CHECK(sheet.text().endsWith("nu xi"));
    return 0;
}

int reading() {
    auto sheet = page(
        {{40, 20, "alpha beta gamma delta epsilon"}, {40, 44, "zeta eta theta iota kappa"}}, false);
    sheet.press({40, 28}, 1, false);
    sheet.drag({130, 52});
    CHECK(sheet.selected() && sheet.waiting() && sheet.text().isEmpty());
    CHECK(sheet.marks().size() == 2);
    CHECK(sheet.wish().contains(QPointF(60, 50)));
    sheet.fill(0, {{"alpha", {40, 20, 40, 16}}, {"beta", {90, 20, 40, 16}}});
    CHECK(sheet.waiting());
    sheet.fill(1,
               {{"zeta", {40, 44, 40, 16}}, {"eta", {90, 44, 40, 16}}, {"theta", {150, 44, 40, 16}}});
    CHECK(!sheet.waiting());
    SAME(sheet.text(), "alpha beta zeta eta");
    auto noise = page({{40, 20, "alpha"}, {40, 220, "icon"}}, false);
    noise.fill(1, {});
    CHECK(noise.hit({50, 228}) < 0 && noise.hit({50, 28}) >= 0);
    noise.fill(0, {{"alpha", {40, 20, 40, 16}}});
    noise.settle();
    CHECK(!noise.cover().contains(QPointF(50, 228)) && noise.cover().contains(QPointF(50, 28)));
    auto blank = page({{40, 20, "noise"}}, false);
    blank.fill(0, {{" ", {40, 20, 40, 16}}, {"bad box", {}}});
    blank.settle();
    blank.selectAll();
    CHECK(!blank.selected() && blank.text().isEmpty() && blank.cover().isEmpty());
    Words::Line line;
    line.area = {100, 100, 400, 20};
    line.slope = .1;
    Words::Page slanted;
    slanted.lay({line});
    CHECK(slanted.hit({110, 92}) == 0 && slanted.hit({490, 128}) == 0);
    CHECK(slanted.hit({110, 128}) < 0 && slanted.hit({490, 92}) < 0);
    return 0;
}

int links() {
    using Words::address;
    SAME(address("https://example.org/a?b=c").toString(), "https://example.org/a?b=c");
    SAME(address("(www.example.org/night).").toString(), "https://www.example.org/night");
    SAME(address("example.com,").toString(), "https://example.com");
    SAME(address("https://en.example.org/wiki/Ring_(math)").toString(),
         "https://en.example.org/wiki/Ring_(math)");
    SAME(address("<name.last@example.org>").toString(), "mailto:name.last@example.org");
    for (const char* plain : {"main.rs", "README.md", "end.It", "3.14", "a.b", "etc.", "http://",
                              "@name", "node.js", "https://user:pass@example.org/"})
        CHECK(address(plain).isEmpty());
    auto sheet = page({{40, 20, "Write to ferry@harbor.example or see www.harbor.example/plan today"}});
    CHECK(sheet.targets().size() == 2);
    CHECK(sheet.linkAt(at(sheet, "ferry@harbor.example"))->url.scheme() == "mailto");
    CHECK(!sheet.linkAt(at(sheet, "today")));
    Words::Page qr;
    qr.addCode({{}, "copied QR", QPolygonF{{30, 10}, {50, 30}, {30, 50}, {10, 30}, {30, 10}}, true});
    qr.addCode({{}, "blank", {}, true});
    qr.lay({});
    qr.settle();
    CHECK(qr.cover().isEmpty() && qr.targets().size() == 1);
    CHECK(qr.linkAt({30, 30}) && !qr.linkAt({11, 11}, 3) && qr.linkAt({30, 9}, 2));
    qr.addCode({QUrl("https://example.org"), "next QR", QPolygonF(QRectF(51, 10, 40, 40)), true});
    CHECK(qr.linkAt({52, 30}, 5) == &qr.targets().at(1));
    CHECK(qr.linkAt({50.8, 30}, 5) == &qr.targets().at(1));
    return 0;
}

int search() {
    const auto text = QStringLiteral("Lunar  & Solar: 100% C++? x=3#test\nĐất trồng\t植木\n").repeated(12);
    CHECK(text.size() > 400 && text.simplified().split(' ').size() > 32);
    const auto url = Insight::lookup(text);
    CHECK(url.isValid() && url.scheme() == "https" && !url.hasFragment());
    SAME(QUrlQuery(url).queryItemValue("q", QUrl::FullyDecoded), text);
    CHECK(Insight::lookup(" \n\t").isEmpty());
    return 0;
}

int actions() {
    using Words::Picker;
    Picker picker(QCoreApplication::applicationFilePath());
    QString copied, translated;
    QUrl opened;
    QObject::connect(&picker, &Picker::copied, [&](QString text) { copied = text; });
    QObject::connect(&picker, &Picker::translated, [&](QString text) { translated = text; });
    QObject::connect(&picker, &Picker::opened, [&](QUrl url) { opened = url; });
    const auto trigger = [&] {
        picker.copy();
        picker.translate();
        picker.search();
    };
    const auto idle = [&] {
        return copied.isEmpty() && translated.isEmpty() && opened.isEmpty();
    };
    int request = 0;
    const auto read = [&](const QByteArray& output) {
        qputenv("LUNAR_WORD_TEST", output);
        picker.read(QString::number(++request), [] {
            QImage image(80, 40, QImage::Format_RGB32);
            image.fill(Qt::white);
            return image;
        });
        trigger();
        if (!picker.reading() || picker.ready() || !idle())
            return false;
        QEventLoop done;
        QObject::connect(&picker, &Picker::pageChanged, &done, [&] {
            if (!picker.reading())
                done.quit();
        });
        QTimer::singleShot(5000, &done, &QEventLoop::quit);
        done.exec();
        return !picker.reading();
    };
    CHECK(!picker.ready() && !picker.activate(-1) && !picker.activate(0));
    CHECK(read("{}") && picker.empty() && !picker.failed() && !picker.ready());
    trigger();
    CHECK(idle());
    CHECK(read("") && picker.failed() && !picker.empty() && !picker.ready());
    trigger();
    CHECK(idle());
    CHECK(read(R"({"text":"Plain text","pages":[]})") && picker.ready() && !picker.positioned());
    trigger();
    SAME(copied, "Plain text");
    SAME(translated, copied);
    CHECK(opened == Insight::lookup(copied));
    copied.clear();
    translated.clear();
    opened.clear();
    CHECK(read(R"({"pages":[{"words":[
        {"text":"one","x":1,"y":2,"width":24,"height":12},
        {"text":"two","x":32,"y":2,"width":24,"height":12}]}]})"));
    CHECK(picker.ready() && picker.positioned());
    picker.press({44, 8}, 2, false, 0);
    trigger();
    SAME(copied, "two");
    SAME(translated, copied);
    CHECK(opened == Insight::lookup(copied));
    picker.forget();
    CHECK(!picker.ready() && !picker.empty() && !picker.positioned() && !picker.selected());
    return 0;
}

int documents() {
    for (const char* tail : {R"(,"line":1)", ""}) {
        const auto data = QByteArray(R"({"pages":[{"width":300,"height":90,"words":[
            {"text":"one","x":10,"y":10,"width":30,"height":12)") +
                          tail + R"(},
            {"text":"two","x":46,"y":11,"width":30,"height":12)" +
                          tail + R"(},
            {"text":"three","x":10,"y":40,"width":40,"height":12}]}]})";
        Words::Page sheet;
        CHECK(sheet.load(QJsonDocument::fromJson(data).object()));
        CHECK(sheet.lines().size() == 2);
        sheet.selectAll();
        CHECK(sheet.text().simplified() == "one two three");
    }
    Words::Page none;
    CHECK(!none.load({}));
    CHECK(!none.load(QJsonDocument::fromJson(R"({"text":"only text","pages":[]})").object()));
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (app.arguments().value(1) == "ocr") {
        const auto output = qgetenv("LUNAR_WORD_TEST");
        if (output.isEmpty())
            return 1;
        std::cout << output.constData() << '\n';
        return 0;
    }
    return order() || breaks() || selection() || reading() || links() || search() || documents() ||
           actions();
}
