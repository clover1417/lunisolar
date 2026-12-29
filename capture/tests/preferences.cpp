#include "../preferences.h"
#include "../desktop.h"
#include "../tokens.h"
#include <QAbstractSlider>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QInputMethodEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QTreeWidget>
#include <QWheelEvent>

class SettingsTest : public QObject {
    Q_OBJECT
    QWidget host;
    QString app;
    int saves = 0;

    QByteArray cli(QStringList arguments) {
        QProcess child;
        child.start(QCoreApplication::applicationDirPath() + "/" + app, arguments);
        if (!child.waitForFinished(5000) || child.exitCode())
            return {};
        return child.readAllStandardOutput().trimmed();
    }
    QPointer<QWidget> open() {
        shutter::openPreferences(&host, app == "lunar" ? "Viewer" : "Screenshots", {},
                                [this] { ++saves; });
        return host.findChild<QWidget*>("preferences");
    }

  private slots:
    void init() {
        saves = 0;
    }
    void navigation() {
        const auto mode = qEnvironmentVariable("SETTINGS_TEST_APPS");
        const bool solar = mode != "lunar";
        const shutter::Keys keys{"Print", "Ctrl + Print", "Shift + Print", "Super + Shift + R",
                                "Super + Alt + R", "Super + Alt + G"};
        host.resize(754, 558);
        host.show();
        shutter::openPreferences(&host, solar ? "Shortcuts" : "Viewer",
                                solar ? keys.list() : shutter::KeyList{}, [this] { ++saves; });
        QPointer<QWidget> dialog = host.findChild<QWidget*>("preferences");
        QVERIFY(dialog);
        auto* apply = dialog->findChild<QPushButton*>("apply");
        QTRY_VERIFY(apply && apply->isEnabled());
        const auto render = [&](const QString& name) {
            const auto folder = qEnvironmentVariable("SETTINGS_TEST_SHOTS");
            if (!folder.isEmpty()) {
                QTest::qWait(look::fade * 2);
                QVERIFY(dialog->grab().save(QDir(folder).filePath(mode + "-" + name + ".png")));
            }
        };
        render("initial");
        auto* tree = dialog->findChild<QTreeWidget*>("sections");
        QVERIFY(tree);
        auto* active = tree->currentItem();
        QVERIFY(active && active->parent() && active->parent()->isExpanded());
        QCOMPARE(active->text(0), solar ? "Shortcuts" : "Viewer");
        auto* branch = active->parent();
        QCOMPARE(branch->text(0), solar ? "Solar" : "Lunar");
        QCOMPARE(apply->text(), "Save");
        QVERIFY(dialog->findChild<QLabel*>("help")->text().isEmpty());
        if (solar) {
            QStringList labels;
            for (auto* item : dialog->findChildren<QLabel*>())
                if (item->isVisible())
                    labels << item->text();
            QVERIFY(labels.contains("Record now") && labels.contains("Record setup"));
            QVERIFY(labels.contains("Stop recording"));
            QVERIFY(labels.contains("Super+Alt+R"));
        }
        tree->setFocus();
        QTest::keyClick(tree, Qt::Key_Left);
        QCOMPARE(tree->currentItem(), branch);
        QTest::keyClick(tree, Qt::Key_Left);
        QTRY_VERIFY(!branch->isExpanded());
        QTest::qWait(look::fade * 2);
        QTest::keyClick(tree, Qt::Key_Right);
        QTRY_VERIFY(branch->isExpanded());
        QTest::qWait(look::fade * 2);
        tree->setCurrentItem(active);
        if (mode == "both") {
            auto* other = tree->topLevelItem(0);
            QVERIFY(!other->isExpanded());
            auto* search = dialog->findChild<QLineEdit*>("search");
            search->setText("playback.volume");
            QVERIFY(other->isExpanded() && branch->isHidden());
            search->clear();
            QVERIFY(!other->isExpanded() && branch->isExpanded());
            QCOMPARE(tree->currentItem(), active);
            QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier,
                              tree->visualItemRect(other).center());
            QTRY_VERIFY(other->isExpanded());
            render("expanded");
        }
        auto* cancel = dialog->findChild<QPushButton*>("cancel");
        QVERIFY(cancel);
        cancel->setFocus();
        QTest::keyClick(cancel, Qt::Key_Return);
        QTRY_VERIFY(!dialog);
        QCOMPARE(saves, 0);
    }
    void composingSearch() {
        const bool solar = qEnvironmentVariable("SETTINGS_TEST_APPS") != "lunar";
        app = solar ? "solar" : "lunar";
        host.resize(754, 558);
        host.show();
        auto dialog = open();
        QVERIFY(dialog);
        auto* search = dialog->findChild<QLineEdit*>("search");
        auto* tree = dialog->findChild<QTreeWidget*>("sections");
        QVERIFY(search && tree);
        QTRY_VERIFY(search->isEnabled());
        const auto matches = tree->findItems(solar ? "Sound" : "Playback",
                                             Qt::MatchExactly | Qt::MatchRecursive);
        QCOMPARE(matches.size(), 1);
        auto* page = matches.first();
        tree->setCurrentItem(page);
        auto* volume = dialog->findChild<QWidget*>(solar ? "record.sound_volume" : "playback.volume");
        auto* other = dialog->findChild<QWidget*>(solar ? "record.sound" : "playback.speed");
        auto* unrelated = dialog->findChild<QWidget*>(solar ? "record.microphone" : "playback.repeat");
        QVERIFY(volume && other && unrelated);
        QVERIFY(volume->isVisible() && other->isVisible() && unrelated->isVisible());
        QTest::keyClick(tree, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(search->hasFocus());
        const auto input = [search](const QString& composing, const QString& commit = {}) {
            QInputMethodEvent event(composing, {});
            event.setCommitString(commit);
            QApplication::sendEvent(search, &event);
        };
        const QString word = solar ? "computer" : "default";
        input(word);
        QVERIFY(search->text().isEmpty());
        QVERIFY(volume->isVisible() && other->isVisible() && !unrelated->isVisible());
        input({});
        QCOMPARE(tree->currentItem(), page);
        QVERIFY(unrelated->isVisible());

        const auto prefix = word + " ";
        input("volume", prefix);
        QCOMPARE(search->text(), prefix);
        QVERIFY(volume->isVisible() && !other->isVisible() && !unrelated->isVisible());
        input({});
        QCOMPARE(search->text(), prefix);
        QVERIFY(volume->isVisible() && other->isVisible() && !unrelated->isVisible());
        input("volume");
        input({}, "volume");
        QCOMPARE(search->text(), prefix + "volume");
        QVERIFY(volume->isVisible() && !other->isVisible());

        QTest::keyClick(search, Qt::Key_F, Qt::ControlModifier);
        QCOMPARE(search->selectedText(), search->text());
        QTest::keyClicks(search, solar ? "capture.cursor" : "viewer.background");
        QVERIFY(tree->currentItem() && tree->currentItem() != page);
        QTest::keyClick(search, Qt::Key_Escape);
        QVERIFY(dialog && dialog->isVisible() && search->text().isEmpty());
        QCOMPARE(tree->currentItem(), page);
        QVERIFY(volume->isVisible() && other->isVisible() && unrelated->isVisible());
        dialog->close();
        QTRY_VERIFY(!dialog);
        QCOMPARE(saves, 0);
    }
    void volumeControls() {
        const auto mode = qEnvironmentVariable("SETTINGS_TEST_APPS");
        app = mode == "solar" ? "solar" : "lunar";
        host.resize(740, 550);
        host.show();
        auto dialog = open();
        QVERIFY(dialog);
        auto* search = dialog->findChild<QLineEdit*>("search");
        QVERIFY(search);
        QTRY_VERIFY(search->isEnabled());
        QStringList keys;
        if (mode != "solar")
            keys << "playback.volume";
        if (mode != "lunar")
            keys << "record.sound_volume" << "record.microphone_volume";
        QMap<QString, double> initial;
        for (const auto& key : keys) {
            search->setText(key);
            auto* slider = dialog->findChild<QAbstractSlider*>("slider." + key);
            auto* percent = dialog->findChild<QDoubleSpinBox*>(key);
            auto* reset = dialog->findChild<QToolButton*>("reset." + key);
            QVERIFY2(slider && percent && reset, qPrintable(key));
            QTRY_VERIFY(slider->isVisible() && percent->isVisible());
            QVERIFY(!slider->accessibleName().isEmpty());
            QCOMPARE(slider->orientation(), Qt::Horizontal);
            QCOMPARE(slider->minimum(), 0);
            const bool playback = key == "playback.volume";
            QCOMPARE(slider->maximum(), playback ? 1000 : 200);
            QCOMPARE(percent->minimum(), 0.);
            QCOMPARE(percent->maximum(), double(slider->maximum()));
            QCOMPARE(percent->buttonSymbols(), QAbstractSpinBox::NoButtons);
            QVERIFY(percent->suffix().contains('%') && !percent->isReadOnly());
            initial[key] = percent->value();
            QCOMPARE(slider->value(), qRound(initial[key]));

            const QPoint center(slider->width() / 2, slider->height() / 2);
            const QPoint right(slider->width() * 3 / 4, center.y());
            QTest::mousePress(slider, Qt::LeftButton, {}, center);
            QCOMPARE(slider->value(), 100);
            QCOMPARE(percent->value(), 100.);
            QTest::mouseMove(slider, right);
            QTest::mouseRelease(slider, Qt::LeftButton, {}, right);
            QVERIFY(slider->value() > 100 && slider->value() < slider->maximum());
            QCOMPARE(percent->value(), double(slider->value()));
            QVERIFY(reset->property("changed").toBool() && !reset->icon().isNull());

            QTest::keyClick(slider, Qt::Key_Home);
            QCOMPARE(percent->value(), 0.);
            QTest::keyClick(slider, Qt::Key_End);
            QCOMPARE(percent->value(), percent->maximum());
            slider->setValue(100);
            QCOMPARE(percent->value(), 100.);
            QTest::keyClick(slider, Qt::Key_Left);
            QCOMPARE(percent->value(), 99.);
            for (QWidget* control : QList<QWidget*>{slider, percent}) {
                const QPoint at = control->rect().center();
                QWheelEvent wheel(at, control->mapToGlobal(at), {}, {0, 120}, Qt::NoButton,
                                  Qt::NoModifier, Qt::NoScrollPhase, false);
                QApplication::sendEvent(control, &wheel);
                QCOMPARE(slider->value(), 99);
                QCOMPARE(percent->value(), 99.);
            }

            const double typed = playback ? 51.75 : 137.;
            percent->setFocus();
            percent->selectAll();
            QTest::keyClicks(percent, percent->locale().toString(typed, 'f', playback ? 2 : 0));
            slider->setFocus();
            QCOMPARE(percent->value(), typed);
            QCOMPARE(slider->value(), qRound(typed));
            QVERIFY(reset->property("changed").toBool());
        }
        dialog->findChild<QPushButton*>("apply")->click();
        QTRY_VERIFY(!dialog);
        QCOMPARE(saves, 1);

        dialog = open();
        QVERIFY(dialog);
        auto* apply = dialog->findChild<QPushButton*>("apply");
        QTRY_VERIFY(apply && apply->isEnabled());
        for (const auto& key : keys) {
            const double saved = key == "playback.volume" ? 51.75 : 137.;
            QCOMPARE(cli({"config", "get", key}).toDouble(), saved);
            auto* slider = dialog->findChild<QAbstractSlider*>("slider." + key);
            auto* percent = dialog->findChild<QDoubleSpinBox*>(key);
            auto* reset = dialog->findChild<QToolButton*>("reset." + key);
            QVERIFY(slider && percent && reset);
            QCOMPARE(percent->value(), saved);
            QCOMPARE(slider->value(), qRound(saved));
            QVERIFY(reset->property("changed").toBool() && !reset->icon().isNull());
            reset->click();
            QCOMPARE(percent->value(), initial[key]);
            QCOMPARE(slider->value(), qRound(initial[key]));
            QVERIFY(!reset->property("changed").toBool());
        }
        apply->click();
        QTRY_VERIFY(!dialog);
        QCOMPARE(saves, 2);
        for (const auto& key : keys)
            QCOMPARE(cli({"config", "get", key}).toDouble(), initial[key]);
    }
    void settings() {
        const auto mode = qEnvironmentVariable("SETTINGS_TEST_APPS");
        app = mode == "solar" ? "solar" : "lunar";
        host.resize(740, 550);
        host.show();
        auto dialog = open();
        QVERIFY(dialog);
        auto* apply = dialog->findChild<QPushButton*>("apply");
        QVERIFY(apply);
        QTRY_VERIFY(apply->isEnabled());
        auto schema = QJsonDocument::fromJson(cli({"config", "list", "--json"})).array();
        QVERIFY(!schema.isEmpty());
        for (const QJsonValue entry : schema) {
            const auto key = entry["key"].toString();
            auto* control = dialog->findChild<QWidget*>(key);
            QVERIFY2(control, qPrintable(key));
            QVERIFY2(!control->accessibleName().isEmpty(), qPrintable(key));
            QVERIFY2(dialog->findChild<QToolButton*>("reset." + key), qPrintable(key));
        }
        auto* volume = dialog->findChild<QDoubleSpinBox*>("playback.volume");
        auto* cursor = dialog->findChild<QCheckBox*>("capture.cursor");
        QCOMPARE(bool(volume), mode != "solar");
        QCOMPARE(bool(cursor), mode != "lunar");
        auto* search = dialog->findChild<QLineEdit*>("search");
        QVERIFY(search);
        if (volume) {
            search->setText("playback.volume");
            QTRY_VERIFY(volume->isVisible());
            const double initial = volume->value();
            QTest::keyClick(volume, Qt::Key_Up);
            QCOMPARE(volume->value(), initial + 1);
            QTest::keyClick(volume, Qt::Key_Down);
            QCOMPARE(volume->value(), initial);
            volume->setValue(51);
        }
        if (cursor) {
            search->setText("camera");
            QTRY_VERIFY(dialog->findChild<QComboBox*>("record.camera")->isVisible());
            search->setText("Applications");
            auto* sound = dialog->findChild<QComboBox*>("record.sound");
            auto* apps = dialog->findChild<QLineEdit*>("record.sound_apps");
            QVERIFY(sound && sound->isVisible());
            QVERIFY(apps && apps->isVisible() && !apps->isEnabled());
            sound->setCurrentIndex(sound->findData("apps"));
            QVERIFY(apps->isEnabled());
            apply->click();
            QTRY_VERIFY(dialog->findChild<QLabel*>("problem"));
            QCOMPARE(saves, 0);
            apps->setText("Browser, Music");
            search->setText("capture.cursor");
            QTRY_VERIFY(cursor->isVisible());
            cursor->click();
        }
        apply->click();
        QTRY_VERIFY(!dialog);
        QCOMPARE(saves, 1);
        if (volume)
            QCOMPARE(cli({"config", "get", "playback.volume"}), QByteArray("51.0"));
        if (cursor)
            QCOMPARE(cli({"config", "get", "capture.cursor"}), QByteArray("true"));

        dialog = open();
        apply = dialog->findChild<QPushButton*>("apply");
        QTRY_VERIFY(apply->isEnabled());
        const QString key = app == "lunar" ? "playback.volume" : "capture.cursor";
        dialog->findChild<QToolButton*>("reset." + key)->click();
        if (cursor) {
            QCOMPARE(cli({"config", "get", "record.sound"}), QByteArray("apps"));
            dialog->findChild<QToolButton*>("reset.record.sound")->click();
            dialog->findChild<QToolButton*>("reset.record.sound_apps")->click();
            auto* fps = dialog->findChild<QComboBox*>("record.fps");
            fps->setCurrentIndex(fps->findData("120"));
        }
        apply->click();
        QTRY_VERIFY(!dialog);
        QCOMPARE(cli({"config", "get", key}),
                 app == "lunar" ? QByteArray("80.0") : QByteArray("false"));
        if (cursor) {
            QCOMPARE(cli({"config", "get", "record.sound"}), QByteArray("system"));
            QCOMPARE(cli({"config", "get", "record.fps"}), QByteArray("120"));
        }
        QFile config(QString::fromUtf8(cli({"config", "path"})));
        if (config.exists()) {
            QVERIFY(config.open(QIODevice::ReadOnly));
            for (const auto& line : config.readAll().split('\n'))
                QVERIFY(!line.trimmed().startsWith((key.section('.', 1) + " = ").toUtf8()));
        }
        if (app != "lunar")
            return;
        dialog = open();
        apply = dialog->findChild<QPushButton*>("apply");
        QTRY_VERIFY(apply->isEnabled());
        auto* color = dialog->findChild<QLineEdit*>("viewer.background");
        color->setText("invalid");
        apply->click();
        QTRY_VERIFY(dialog->findChild<QLabel*>("problem"));
        QVERIFY(dialog->isVisible());
        color->setText("#123456");
        dialog->close();
        QTRY_VERIFY(!dialog);
        QCOMPARE(cli({"config", "get", "viewer.background"}), QByteArray("#101116"));
    }
};

int main(int argc, char** argv) {
    Q_INIT_RESOURCE(icons);
    QApplication qt(argc, argv);
    if (argc == 1) {
        QTemporaryDir home;
        if (!home.isValid())
            return 1;
        for (const auto* name : {"LUNAR_SOLAR_CONFIG", "LUNAR_CONFIG", "SOLAR_CONFIG"})
            qunsetenv(name);
        qputenv("HOME", home.path().toUtf8());
        qputenv("XDG_CONFIG_HOME", home.path().toUtf8());
        SettingsTest tests;
        return QTest::qExec(&tests);
    }
    if (!QFileInfo::exists(argv[1]))
        return 77;
    for (const auto& mode : QStringList{"lunar", "solar", "both"}) {
        QTemporaryDir root;
        const auto probe = root.filePath("preferences-test");
        if (!root.isValid() || !QFile::copy(qt.applicationFilePath(), probe) ||
            !QFile::copy(argv[1], root.filePath("lunar-solar")))
            return 1;
        for (const auto& name : QStringList{"lunar", "solar"})
            if ((name == mode || mode == "both") &&
                !QFile::link(root.filePath("lunar-solar"), root.filePath(name)))
                return 1;
        qputenv("SETTINGS_TEST_APPS", mode.toUtf8());
        if (QProcess::execute(probe, {}) != 0)
            return 1;
    }
    return 0;
}
#include "preferences.moc"
