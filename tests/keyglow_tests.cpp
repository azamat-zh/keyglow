#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "effectengine.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

QString readText(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

bool makeFakeLed(const QString &ledsRoot,
                 const QString &name,
                 int brightness,
                 int maxBrightness,
                 const QByteArray &rgb = QByteArray()) {
    const QString dir = ledsRoot + '/' + name;
    if (!QDir().mkpath(dir))
        return false;
    if (!write(dir + "/brightness", QByteArray::number(brightness) + '\n'))
        return false;
    if (!write(dir + "/max_brightness", QByteArray::number(maxBrightness) + '\n'))
        return false;
    if (!rgb.isEmpty() && !write(dir + "/multi_intensity", rgb + '\n'))
        return false;
    return true;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class KeyglowTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void backendControlsSingleZoneRgb() {
        QTemporaryDir dir;
        const QString leds = dir.path() + "/leds";
        QVERIFY(makeFakeLed(leds, "rgb:kbd_backlight", 128, 255, "255 255 255"));

        Backend backend(leds, dir.path() + "/config.json", dir.path() + "/no_mode");
        QVERIFY(backend.available());
        QVERIFY(backend.writable());
        QVERIFY(backend.supportsRgb());
        QCOMPARE(backend.zoneCount(), 1);
        QCOMPARE(backend.deviceName(), QString("rgb:kbd_backlight"));
        QCOMPARE(backend.brightness(), 50);

        backend.setHexColor("#89B4FA");
        QCOMPARE(backend.hexColor(), QString("#89B4FA"));
        QCOMPARE(readText(leds + "/rgb:kbd_backlight/multi_intensity"), QString("137 180 250"));
        QCOMPARE(readText(leds + "/rgb:kbd_backlight/brightness"), QString("128"));

        backend.setBrightness(80);
        QCOMPARE(backend.brightness(), 80);
        QCOMPARE(readText(leds + "/rgb:kbd_backlight/brightness"), QString("204"));
    }

    void backendTogglesPowerAndRemembersBrightness() {
        QTemporaryDir dir;
        const QString leds = dir.path() + "/leds";
        QVERIFY(makeFakeLed(leds, "rgb:kbd_backlight", 153, 255, "100 150 200"));

        Backend backend(leds, dir.path() + "/config.json", dir.path() + "/no_mode");
        QVERIFY(backend.powerOn());
        QCOMPARE(backend.brightness(), 60);

        backend.togglePower();
        QVERIFY(!backend.powerOn());
        QCOMPARE(readText(leds + "/rgb:kbd_backlight/brightness"), QString("0"));
        // Color stays preserved when switched off.
        QCOMPARE(readText(leds + "/rgb:kbd_backlight/multi_intensity"), QString("100 150 200"));

        backend.togglePower();
        QVERIFY(backend.powerOn());
        QCOMPARE(backend.brightness(), 60);
        QCOMPARE(readText(leds + "/rgb:kbd_backlight/brightness"), QString("153"));
    }

    void backendTracksThemeAccent() {
        QTemporaryDir dir;
        const QString leds = dir.path() + "/leds";
        QVERIFY(makeFakeLed(leds, "rgb:kbd_backlight", 255, 255, "255 255 255"));

        Backend backend(leds, dir.path() + "/config.json", dir.path() + "/no_mode");
        backend.setThemeAccent(QColor("#89B4FA"));
        backend.setMatchTheme(true);
        QVERIFY(backend.matchTheme());
        QCOMPARE(backend.hexColor(), QString("#89B4FA"));
        QCOMPARE(readText(leds + "/rgb:kbd_backlight/multi_intensity"), QString("137 180 250"));

        // Switching Omarchy themes while Match Theme is active updates the keyboard live.
        backend.setThemeAccent(QColor("#A6E3A1"));
        QCOMPARE(backend.hexColor(), QString("#A6E3A1"));
        QCOMPARE(readText(leds + "/rgb:kbd_backlight/multi_intensity"), QString("166 227 161"));

        // Choosing a manual color leaves Match Theme mode cleanly.
        backend.setRgb(255, 0, 128);
        QVERIFY(!backend.matchTheme());
        QCOMPARE(readText(leds + "/rgb:kbd_backlight/multi_intensity"), QString("255 0 128"));
    }

    void backendPersistsPresetsAndConfig() {
        QTemporaryDir dir;
        const QString leds = dir.path() + "/leds";
        const QString cfg = dir.path() + "/config.json";
        QVERIFY(makeFakeLed(leds, "rgb:kbd_backlight", 0, 255, "255 255 255"));

        {
            Backend backend(leds, cfg, dir.path() + "/no_mode");
            backend.setHexColor("#FFAA33");
            backend.setBrightness(45);
            backend.savePreset("Late Night");
            QVERIFY(backend.saveConfigNow());
        }

        // Reset hardware to simulate a fresh boot, then restore from saved config.
        QVERIFY(write(leds + "/rgb:kbd_backlight/brightness", "0\n"));
        QVERIFY(write(leds + "/rgb:kbd_backlight/multi_intensity", "255 255 255\n"));

        Backend reloaded(leds, cfg, dir.path() + "/no_mode");
        QCOMPARE(reloaded.brightness(), 45);
        QCOMPARE(reloaded.hexColor(), QString("#FFAA33"));
        QVERIFY(reloaded.applySavedConfig());
        QCOMPARE(readText(leds + "/rgb:kbd_backlight/multi_intensity"), QString("255 170 51"));
        QCOMPARE(readText(leds + "/rgb:kbd_backlight/brightness"), QString("115"));

        bool foundPreset = false;
        for (const QVariant &v : reloaded.presets()) {
            const QVariantMap m = v.toMap();
            if (m.value("name").toString() == "Late Night") {
                QCOMPARE(m.value("color").toString(), QString("#FFAA33"));
                QCOMPARE(m.value("brightness").toInt(), 45);
                foundPreset = true;
            }
        }
        QVERIFY(foundPreset);
    }

    void backendReportsMissingAndReadOnlyDevices() {
        QTemporaryDir dir;
        Backend missing(dir.path() + "/empty_leds", dir.path() + "/c1.json", dir.path() + "/no_mode");
        QVERIFY(!missing.available());
        QCOMPARE(missing.statusCode(), QString("no_device"));

        const QString leds = dir.path() + "/ro_leds";
        QVERIFY(makeFakeLed(leds, "rgb:kbd_backlight", 100, 255, "255 255 255"));
        const QString brightPath = leds + "/rgb:kbd_backlight/brightness";
        QVERIFY(QFile::setPermissions(brightPath, QFile::ReadOwner | QFile::ReadGroup | QFile::ReadOther));

        Backend ro(leds, dir.path() + "/c2.json", dir.path() + "/no_mode");
        QVERIFY(ro.available());
        QVERIFY(!ro.writable());
        QCOMPARE(ro.statusCode(), QString("no_permission"));

        // Restore write permission so QTemporaryDir cleanup never complains.
        QFile::setPermissions(brightPath, QFile::ReadOwner | QFile::WriteOwner);
    }

    void backendSupportsMultiZoneAndMonochrome() {
        QTemporaryDir dir;
        const QString multi = dir.path() + "/multi";
        QVERIFY(makeFakeLed(multi, "rgb:kbd_backlight", 255, 255, "255 255 255"));
        QVERIFY(makeFakeLed(multi, "rgb:kbd_backlight_1", 255, 255, "255 255 255"));
        QVERIFY(makeFakeLed(multi, "rgb:kbd_backlight_2", 255, 255, "255 255 255"));

        Backend mb(multi, dir.path() + "/m.json", dir.path() + "/no_mode");
        QCOMPARE(mb.zoneCount(), 3);
        mb.setLinkZones(false);
        mb.setSelectedZone(1);
        mb.setHexColor("#00FF00");
        QCOMPARE(readText(multi + "/rgb:kbd_backlight/multi_intensity"), QString("255 255 255"));
        QCOMPARE(readText(multi + "/rgb:kbd_backlight_1/multi_intensity"), QString("0 255 0"));

        const QString mono = dir.path() + "/mono";
        QVERIFY(makeFakeLed(mono, "white:kbd_backlight", 1, 2));
        Backend wb(mono, dir.path() + "/w.json", dir.path() + "/no_mode");
        QVERIFY(wb.available());
        QVERIFY(!wb.supportsRgb());
        wb.setBrightness(100);
        QCOMPARE(readText(mono + "/white:kbd_backlight/brightness"), QString("2"));
    }

    void effectEngineComputesModes() {
        EffectParams p;
        p.baseColor = QColor("#89B4FA");
        p.targetBrightness = 80;
        p.speed = 50;
        p.typingTimeoutSec = 5;
        p.powerOn = true;

        p.mode = "static";
        const EffectFrame stat = EffectEngine::computeFrame(p, 1.5);
        QCOMPARE(stat.color, p.baseColor);
        QCOMPARE(stat.brightness, 80);

        p.mode = "breathe";
        const EffectFrame b0 = EffectEngine::computeFrame(p, 0.0);
        const EffectFrame bHalf = EffectEngine::computeFrame(p, 2.2);
        QVERIFY(b0.brightness < bHalf.brightness);
        QVERIFY(bHalf.brightness <= 80);

        p.mode = "gradient";
        const EffectFrame g0 = EffectEngine::computeFrame(p, 0.0);
        const EffectFrame g1 = EffectEngine::computeFrame(p, 5.0);
        QVERIFY(g0.color != g1.color);
        QCOMPARE(g1.brightness, 80);

        p.mode = "fireplace";
        const EffectFrame f0 = EffectEngine::computeFrame(p, 0.4);
        const EffectFrame f1 = EffectEngine::computeFrame(p, 2.7);
        QCOMPARE(f0.color.red(), 255);
        QVERIFY(f0.color.green() > f0.color.blue());
        QVERIFY(f0.color.blue() <= 35);
        QVERIFY(f0.brightness >= 30 && f0.brightness <= 80);
        QVERIFY(f0 != f1);

        p.mode = "typing";
        QCOMPARE(EffectEngine::computeFrame(p, 1.0, -1.0, 0.0).brightness, 0);
        QCOMPARE(EffectEngine::computeFrame(p, 2.0, 0.5, 0.5).brightness, 80);
        const EffectFrame fading = EffectEngine::computeFrame(p, 7.5, 5.4, 5.4);
        QVERIFY(fading.brightness > 0 && fading.brightness < 80);
        QCOMPARE(EffectEngine::computeFrame(p, 9.0, 7.0, 7.0).brightness, 0);
    }

    void laptopKeyWatcherDetectsIrq1Only() {
        QTemporaryDir dir;
        const QString irqFile = dir.path() + "/interrupts";
        const QString emptySysInput = dir.path() + "/sys_input";
        QVERIFY(QDir().mkpath(emptySysInput));
        QVERIFY(write(irqFile,
                      "           CPU0       CPU1\n"
                      "   1:         10          2   IR-IO-APIC    1-edge      i8042\n"
                      "  12:        100         55   IR-IO-APIC   12-edge      i8042\n"));

        QCOMPARE(LaptopKeyWatcher::readKeyboardIrqCount(irqFile), 12);

        LaptopKeyWatcher watcher(irqFile, emptySysInput);
        QSignalSpy spy(&watcher, &LaptopKeyWatcher::activityDetected);
        watcher.start();
        QVERIFY(!watcher.usingEvdev());

        // Touchpad / IRQ 12 change must not trigger laptop keyboard activity.
        QVERIFY(write(irqFile,
                      "           CPU0       CPU1\n"
                      "   1:         10          2   IR-IO-APIC    1-edge      i8042\n"
                      "  12:        120         60   IR-IO-APIC   12-edge      i8042\n"));
        QTest::qWait(160);
        QCOMPARE(spy.count(), 0);

        // Built-in keyboard IRQ 1 increment triggers activity.
        QVERIFY(write(irqFile,
                      "           CPU0       CPU1\n"
                      "   1:         11          2   IR-IO-APIC    1-edge      i8042\n"
                      "  12:        120         60   IR-IO-APIC   12-edge      i8042\n"));
        QTRY_VERIFY(spy.count() >= 1);
        watcher.stop();
    }

    void backendTypingModeLightsUpOnLaptopActivity() {
        QTemporaryDir dir;
        const QString leds = dir.path() + "/leds";
        const QString irqFile = dir.path() + "/interrupts";
        QVERIFY(makeFakeLed(leds, "rgb:kbd_backlight", 180, 255, "137 180 250"));
        QVERIFY(write(irqFile, "   1:  5  0  IR-IO-APIC  1-edge  i8042\n"));

        Backend backend(leds, dir.path() + "/cfg.json", dir.path() + "/no_mode", true, irqFile);
        backend.setEffectMode("typing");
        // Starts dark until a built-in laptop key is pressed.
        QCOMPARE(readText(leds + "/rgb:kbd_backlight/brightness"), QString("0"));

        backend.triggerTypingActivity();
        QTest::qWait(220);
        QVERIFY(readText(leds + "/rgb:kbd_backlight/brightness").toInt() > 0);
    }

    void daemonFadesOnAndOffGradually() {
        QTemporaryDir dir;
        const QString leds = dir.path() + "/leds";
        QVERIFY(makeFakeLed(leds, "rgb:kbd_backlight", 204, 255, "137 180 250"));

        Backend daemon(leds, dir.path() + "/cfg.json", dir.path() + "/no_mode", true);
        QCOMPARE(daemon.brightness(), 80);

        // Switching off should ramp down smoothly instead of snapping to 0 immediately.
        daemon.setPower(false);
        QTest::qWait(200);
        const int midOff = readText(leds + "/rgb:kbd_backlight/brightness").toInt();
        QVERIFY2(midOff > 0 && midOff < 204, qPrintable(QString("expected mid-fade, got %1").arg(midOff)));
        QTRY_COMPARE_WITH_TIMEOUT(readText(leds + "/rgb:kbd_backlight/brightness").toInt(), 0, 1000);

        // Switching back on should ramp up smoothly to 80% (204).
        daemon.setPower(true);
        QTest::qWait(200);
        const int midOn = readText(leds + "/rgb:kbd_backlight/brightness").toInt();
        QVERIFY2(midOn > 0 && midOn < 204, qPrintable(QString("expected mid-fade-in, got %1").arg(midOn)));
        QTRY_COMPARE_WITH_TIMEOUT(readText(leds + "/rgb:kbd_backlight/brightness").toInt(), 204, 1000);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // Temp language, theme, sysfs, and config so tests never touch the user's machine.
        QTemporaryDir dir;
        const QString leds = dir.path() + "/leds";
        QVERIFY(makeFakeLed(leds, "rgb:kbd_backlight", 128, 255, "137 180 250"));

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(leds, dir.path() + "/config.json", dir.path() + "/no_mode");
        backend.setThemeAccent(theme.accent());

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *brightnessValue = item(window->contentItem(), "brightnessValue");
        QVERIFY(brightnessValue);
        QCOMPARE(brightnessValue->property("text").toString(), QString("50%"));

        // Right arrow steps brightness up by 10%.
        QTest::keyClick(window, Qt::Key_Right);
        QCOMPARE(backend.brightness(), 60);
        QCOMPARE(brightnessValue->property("text").toString(), QString("60%"));

        // Space toggles off, then back on to 60%.
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(!backend.powerOn());
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(backend.powerOn());
        QCOMPARE(backend.brightness(), 60);

        // Highlighted power button caption reads on the accent: black on fallback yellow.
        auto *powerButton = item(window->contentItem(), "powerButton");
        QVERIFY(powerButton);
        QCOMPARE(powerButton->property("contentItem").value<QQuickItem *>()->property("color").value<QColor>(),
                 theme.accentForeground());

        // T toggles Match Theme on and adopts the fallback accent.
        QTest::keyClick(window, 't');
        QVERIFY(backend.matchTheme());
        QCOMPARE(backend.color(), theme.accent());

        // M cycles through lighting modes (static -> breathe -> gradient -> fireplace -> typing).
        QCOMPARE(backend.effectMode(), QString("static"));
        QTest::keyClick(window, 'm');
        QCOMPARE(backend.effectMode(), QString("breathe"));
        QTest::keyClick(window, 'm');
        QCOMPARE(backend.effectMode(), QString("gradient"));
        QTest::keyClick(window, 'm');
        QCOMPARE(backend.effectMode(), QString("fireplace"));
        QTest::keyClick(window, 'm');
        QCOMPARE(backend.effectMode(), QString("typing"));
        QTest::keyClick(window, 'm');
        QCOMPARE(backend.effectMode(), QString("static"));

        // S opens Save Preset dialog; typing letters including 'q' must not quit.
        auto *saveDialog = window->findChild<QObject *>("savePresetDialog");
        QVERIFY(saveDialog);
        QTest::keyClick(window, 's');
        QTRY_VERIFY(saveDialog->property("opened").toBool());
        const int beforePresets = backend.presets().size();
        for (const char ch : QByteArrayLiteral("quiet"))
            QTest::keyClick(window, ch);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!saveDialog->property("visible").toBool());
        QCOMPARE(backend.presets().size(), beforePresets + 1);

        // ? opens shortcuts overlay, Escape closes it.
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(KeyglowTests)
#include "keyglow_tests.moc"
