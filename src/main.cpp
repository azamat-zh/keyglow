// keyglow — configure keyboard backlight brightness, RGB color, and live effects on Linux.

#include <QCoreApplication>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QLockFile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTextStream>
#include <QTimer>
#include <QUrl>

#include "backend.h"
#include "theme.h"
#include "translator.h"

namespace {

bool isHeadlessCommand(int argc, char *argv[]) {
    if (argc < 2)
        return false;
    const QString arg = QString::fromLocal8Bit(argv[1]);
    return arg == QStringLiteral("--help") || arg == QStringLiteral("-h")
        || arg == QStringLiteral("--version") || arg == QStringLiteral("-v")
        || arg == QStringLiteral("apply") || arg == QStringLiteral("set")
        || arg == QStringLiteral("status") || arg == QStringLiteral("daemon");
}

int runDaemon(int argc, char *argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("keyglow"));
    app.setApplicationVersion(QStringLiteral("0.2.0"));

    QLockFile lock(Backend::daemonLockPath());
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0))
        return 0;

    Theme theme;
    Backend backend(QStringLiteral("/sys/class/leds"),
                    QString(),
                    QStringLiteral("/sys/devices/platform/tuxedo_keyboard/kbd_backlight_mode"),
                    true);
    backend.setThemeAccent(theme.accent());
    QObject::connect(&theme, &Theme::changed, &backend, [&theme, &backend] {
        backend.setThemeAccent(theme.accent());
    });
    backend.applySavedConfig();
    backend.startConfigWatcher();

    return app.exec();
}

int runCli(int argc, char *argv[]) {
    if (argc >= 2 && QString::fromLocal8Bit(argv[1]) == QStringLiteral("daemon"))
        return runDaemon(argc, argv);

    // Headless CLI commands run without a Wayland/X11 display, e.g. from a
    // systemd user service, bar plugin, or scripts.
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("keyglow"));
    app.setApplicationVersion(QStringLiteral("0.2.0"));

    QTextStream out(stdout);
    QTextStream err(stderr);
    const QStringList args = app.arguments();
    const QString cmd = args.value(1);

    if (cmd == QStringLiteral("--help") || cmd == QStringLiteral("-h")) {
        out << "Usage: keyglow [command] [options]\n\n"
            << "Commands:\n"
            << "  (none)                          Open the Keyglow window\n"
            << "  daemon                          Run background lighting effect service\n"
            << "  apply                           Restore saved mode, color, and brightness\n"
            << "  set [options]                   Update keyboard backlight and save:\n"
            << "      --brightness 0-100          Set brightness percentage\n"
            << "      --color #RRGGBB             Set RGB hex color\n"
            << "      --mode static|breathe|gradient|fireplace|typing\n"
            << "      --speed 1-100               Effect speed\n"
            << "      --timeout 2-60              Typing mode idle fade timeout (seconds)\n"
            << "      --match-theme on|off        Sync color to Omarchy theme accent\n"
            << "      --on | --off | --toggle     Turn backlight on, off, or toggle\n"
            << "  status [--json]                 Print current keyboard backlight state\n"
            << "  --version                       Print version\n";
        return 0;
    }

    if (cmd == QStringLiteral("--version") || cmd == QStringLiteral("-v")) {
        out << app.applicationName() << ' ' << app.applicationVersion() << '\n';
        return 0;
    }

    Theme theme;
    Backend backend;
    backend.setThemeAccent(theme.accent());

    if (cmd == QStringLiteral("status")) {
        const bool json = args.contains(QStringLiteral("--json"));
        if (json) {
            QJsonObject obj;
            obj.insert(QStringLiteral("available"), backend.available());
            obj.insert(QStringLiteral("writable"), backend.writable());
            obj.insert(QStringLiteral("device"), backend.deviceName());
            obj.insert(QStringLiteral("supportsRgb"), backend.supportsRgb());
            obj.insert(QStringLiteral("powerOn"), backend.powerOn());
            obj.insert(QStringLiteral("brightness"), backend.brightness());
            obj.insert(QStringLiteral("color"), backend.hexColor());
            obj.insert(QStringLiteral("mode"), backend.effectMode());
            obj.insert(QStringLiteral("speed"), backend.effectSpeed());
            obj.insert(QStringLiteral("typingTimeout"), backend.typingTimeout());
            obj.insert(QStringLiteral("matchTheme"), backend.matchTheme());
            obj.insert(QStringLiteral("daemonRunning"), Backend::isDaemonRunning());
            obj.insert(QStringLiteral("status"), backend.statusCode());
            out << QJsonDocument(obj).toJson(QJsonDocument::Compact) << '\n';
        } else {
            out << "Device: " << (backend.available() ? backend.deviceName() : QStringLiteral("none")) << '\n'
                << "Power: " << (backend.powerOn() ? QStringLiteral("on") : QStringLiteral("off")) << '\n'
                << "Mode: " << backend.effectMode() << '\n'
                << "Brightness: " << backend.brightness() << "%\n"
                << "Color: " << backend.hexColor() << '\n';
        }
        return backend.available() ? 0 : 1;
    }

    if (cmd == QStringLiteral("apply")) {
        if (!backend.applySavedConfig()) {
            err << "keyglow: " << backend.statusCode();
            if (!backend.errorDetail().isEmpty())
                err << " (" << backend.errorDetail() << ')';
            err << '\n';
            return 1;
        }
        return 0;
    }

    if (cmd == QStringLiteral("set")) {
        for (int i = 2; i < args.size(); ++i) {
            const QString &flag = args[i];
            if ((flag == QStringLiteral("--brightness") || flag == QStringLiteral("-b")) && i + 1 < args.size()) {
                bool ok = false;
                const int pct = args[++i].toInt(&ok);
                if (!ok || pct < 0 || pct > 100) {
                    err << "keyglow: brightness must be 0..100\n";
                    return 1;
                }
                backend.setBrightness(pct);
            } else if ((flag == QStringLiteral("--color") || flag == QStringLiteral("-c")) && i + 1 < args.size()) {
                if (!backend.setHexColor(args[++i])) {
                    err << "keyglow: color must be a #RRGGBB hex value\n";
                    return 1;
                }
            } else if ((flag == QStringLiteral("--mode") || flag == QStringLiteral("-m")) && i + 1 < args.size()) {
                const QString m = args[++i].trimmed().toLower();
                if (m != QStringLiteral("static") && m != QStringLiteral("breathe")
                    && m != QStringLiteral("gradient") && m != QStringLiteral("fireplace")
                    && m != QStringLiteral("typing")) {
                    err << "keyglow: mode must be static, breathe, gradient, fireplace, or typing\n";
                    return 1;
                }
                backend.setEffectMode(m);
            } else if (flag == QStringLiteral("--speed") && i + 1 < args.size()) {
                bool ok = false;
                const int sp = args[++i].toInt(&ok);
                if (!ok || sp < 1 || sp > 100) {
                    err << "keyglow: speed must be 1..100\n";
                    return 1;
                }
                backend.setEffectSpeed(sp);
            } else if (flag == QStringLiteral("--timeout") && i + 1 < args.size()) {
                bool ok = false;
                const int sec = args[++i].toInt(&ok);
                if (!ok || sec < 2 || sec > 60) {
                    err << "keyglow: timeout must be 2..60 seconds\n";
                    return 1;
                }
                backend.setTypingTimeout(sec);
            } else if (flag == QStringLiteral("--match-theme") && i + 1 < args.size()) {
                const QString v = args[++i].trimmed().toLower();
                backend.setMatchTheme(v == QStringLiteral("on") || v == QStringLiteral("true") || v == QStringLiteral("1"));
            } else if (flag == QStringLiteral("--on")) {
                backend.setPower(true);
            } else if (flag == QStringLiteral("--off")) {
                backend.setPower(false);
            } else if (flag == QStringLiteral("--toggle")) {
                backend.togglePower();
            } else {
                err << "keyglow: unknown option: " << flag << '\n';
                return 1;
            }
        }
        backend.saveConfigNow();
        if (backend.statusCode() != QStringLiteral("ok")) {
            err << "keyglow: " << backend.statusCode();
            if (!backend.errorDetail().isEmpty())
                err << " (" << backend.errorDetail() << ')';
            err << '\n';
            return 1;
        }
        return 0;
    }

    return 1;
}

} // namespace

int main(int argc, char *argv[]) {
    if (isHeadlessCommand(argc, argv))
        return runCli(argc, argv);

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("keyglow"));
    app.setApplicationVersion(QStringLiteral("0.2.0"));

    // Matches the window to keyglow.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName(QStringLiteral("keyglow"));
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("keyglow"), QIcon(QStringLiteral(":/keyglow.svg"))));

    QQuickStyle::setStyle(QStringLiteral("Material"));

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;
    backend.setThemeAccent(theme.accent());
    QObject::connect(&theme, &Theme::changed, &backend, [&theme, &backend] {
        backend.setThemeAccent(theme.accent());
    });
    backend.startConfigWatcher();
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &backend, &Backend::saveConfigNow);

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty(QStringLiteral("translator"), &translator);
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("backend"), &backend);
    engine.load(QUrl(QStringLiteral("qrc:/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split(QLatin1Char('x'));
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(QLatin1Char(' '), Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
