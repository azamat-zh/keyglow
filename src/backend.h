#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVector>

#include "effectengine.h"

class Backend : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool available READ available NOTIFY stateChanged)
    Q_PROPERTY(bool writable READ writable NOTIFY stateChanged)
    Q_PROPERTY(bool supportsRgb READ supportsRgb NOTIFY stateChanged)
    Q_PROPERTY(bool supportsModes READ supportsModes NOTIFY stateChanged)
    Q_PROPERTY(int zoneCount READ zoneCount NOTIFY stateChanged)
    Q_PROPERTY(int selectedZone READ selectedZone WRITE setSelectedZone NOTIFY stateChanged)
    Q_PROPERTY(bool linkZones READ linkZones WRITE setLinkZones NOTIFY stateChanged)
    Q_PROPERTY(QVariantList zoneColors READ zoneColors NOTIFY stateChanged)
    Q_PROPERTY(QString deviceName READ deviceName NOTIFY stateChanged)
    Q_PROPERTY(QString statusCode READ statusCode NOTIFY stateChanged)
    Q_PROPERTY(QString errorDetail READ errorDetail NOTIFY stateChanged)

    Q_PROPERTY(bool powerOn READ powerOn NOTIFY stateChanged)
    Q_PROPERTY(int brightness READ brightness NOTIFY stateChanged)
    Q_PROPERTY(int rawBrightness READ rawBrightness NOTIFY stateChanged)
    Q_PROPERTY(int maxBrightness READ maxBrightness NOTIFY stateChanged)

    Q_PROPERTY(QColor color READ color NOTIFY stateChanged)
    Q_PROPERTY(QString hexColor READ hexColor NOTIFY stateChanged)
    Q_PROPERTY(int red READ red NOTIFY stateChanged)
    Q_PROPERTY(int green READ green NOTIFY stateChanged)
    Q_PROPERTY(int blue READ blue NOTIFY stateChanged)
    Q_PROPERTY(qreal hue READ hue NOTIFY stateChanged)
    Q_PROPERTY(qreal saturation READ saturation NOTIFY stateChanged)
    Q_PROPERTY(qreal value READ value NOTIFY stateChanged)

    Q_PROPERTY(QString effectMode READ effectMode NOTIFY stateChanged)
    Q_PROPERTY(int effectSpeed READ effectSpeed NOTIFY stateChanged)
    Q_PROPERTY(int typingTimeout READ typingTimeout NOTIFY stateChanged)
    Q_PROPERTY(QColor previewColor READ previewColor NOTIFY previewChanged)
    Q_PROPERTY(int previewBrightness READ previewBrightness NOTIFY previewChanged)
    Q_PROPERTY(bool typingActive READ typingActive NOTIFY previewChanged)

    Q_PROPERTY(bool matchTheme READ matchTheme NOTIFY stateChanged)
    Q_PROPERTY(QColor themeAccent READ themeAccent NOTIFY stateChanged)
    Q_PROPERTY(int hardwareMode READ hardwareMode NOTIFY stateChanged)
    Q_PROPERTY(QVariantList presets READ presets NOTIFY presetsChanged)
    Q_PROPERTY(QString activePresetId READ activePresetId NOTIFY stateChanged)
    Q_PROPERTY(bool windowActive READ windowActive WRITE setWindowActive NOTIFY stateChanged)

public:
    struct Zone {
        QString name;
        QString path;
        int maxBrightness = 255;
        int rawBrightness = 0;
        bool rgb = false;
        bool writable = false;
        QColor color = Qt::white;
    };

    struct Preset {
        QString id;
        QString name;
        QColor color;
        int brightness = 100;
        QString mode = QStringLiteral("static");
        int speed = 50;
        int typingTimeout = 8;
    };

    explicit Backend(const QString &ledsRoot = QStringLiteral("/sys/class/leds"),
                     const QString &configPath = QString(),
                     const QString &platformModePath = QStringLiteral("/sys/devices/platform/tuxedo_keyboard/kbd_backlight_mode"),
                     bool daemonMode = false,
                     const QString &interruptsPath = QStringLiteral("/proc/interrupts"),
                     QObject *parent = nullptr);
    ~Backend() override;

    bool available() const { return !m_zones.isEmpty(); }
    bool writable() const;
    bool supportsRgb() const;
    bool supportsModes() const { return m_supportsModes; }
    int zoneCount() const { return m_zones.size(); }
    int selectedZone() const { return m_selectedZone; }
    bool linkZones() const { return m_linkZones; }
    QVariantList zoneColors() const;
    QString deviceName() const;
    QString statusCode() const { return m_statusCode; }
    QString errorDetail() const { return m_errorDetail; }

    bool powerOn() const { return m_brightness > 0; }
    int brightness() const { return m_brightness; }
    int rawBrightness() const;
    int maxBrightness() const;

    QColor color() const;
    QString hexColor() const;
    int red() const { return color().red(); }
    int green() const { return color().green(); }
    int blue() const { return color().blue(); }
    qreal hue() const { return m_hue; }
    qreal saturation() const { return m_saturation; }
    qreal value() const { return m_value; }

    QString effectMode() const { return m_effectMode; }
    int effectSpeed() const { return m_effectSpeed; }
    int typingTimeout() const { return m_typingTimeout; }
    QColor previewColor() const { return m_previewColor; }
    int previewBrightness() const { return m_previewBrightness; }
    bool typingActive() const { return m_typingActive; }

    bool matchTheme() const { return m_matchTheme; }
    QColor themeAccent() const { return m_themeAccent; }
    int hardwareMode() const { return m_hardwareMode; }
    QVariantList presets() const;
    QString activePresetId() const;
    bool windowActive() const { return m_windowActive; }

    void setThemeAccent(const QColor &accent);
    void setSelectedZone(int index);
    void setLinkZones(bool linked);
    void setWindowActive(bool active);
    void startConfigWatcher();

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void togglePower();
    Q_INVOKABLE void setPower(bool on);
    Q_INVOKABLE void setBrightness(int percent);
    Q_INVOKABLE void stepBrightness(int delta);

    Q_INVOKABLE void setColor(const QColor &color);
    Q_INVOKABLE bool setHexColor(const QString &hex);
    Q_INVOKABLE void setRgb(int r, int g, int b);
    Q_INVOKABLE void setHsv(qreal h, qreal s, qreal v);
    Q_INVOKABLE void setEffectMode(const QString &mode);
    Q_INVOKABLE void setEffectSpeed(int speed);
    Q_INVOKABLE void setTypingTimeout(int seconds);
    Q_INVOKABLE void triggerTypingActivity();
    Q_INVOKABLE void setMatchTheme(bool enabled);
    Q_INVOKABLE void toggleMatchTheme();
    Q_INVOKABLE void setHardwareMode(int mode);

    Q_INVOKABLE void applyPreset(int index);
    Q_INVOKABLE void savePreset(const QString &name);
    Q_INVOKABLE void removePreset(const QString &id);

    bool applySavedConfig();
    bool saveConfigNow();
    static QString daemonLockPath();
    static bool isDaemonRunning();

signals:
    void stateChanged();
    void presetsChanged();
    void previewChanged();

private:
    void detectHardware();
    void loadConfig();
    void reloadFromExternalConfig();
    void rearmConfigWatcher();
    void scheduleSave(bool immediate = false);
    bool deferToDaemon() const;
    void startTransition(const QColor &toColor, int toBrightnessPct, double durationSec);
    void updateEffectLoop();
    void onEffectTick();
    bool applyFrameToHardware(const QColor &frameColor, int brightnessPct, bool force = false);
    bool applyToHardware();
    void syncHsvFromColor(const QColor &c);
    QColor activeColor() const;
    void setActiveColorInternal(const QColor &c);
    static int percentToRaw(int percent, int maxVal);
    static int rawToPercent(int raw, int maxVal);
    static bool writeSysfsFile(const QString &path, const QByteArray &data, QString *error);
    static QString readSysfsFile(const QString &path);

    QString m_ledsRoot;
    QString m_configPath;
    QString m_platformModePath;
    bool m_daemonMode = false;
    bool m_windowActive = true;

    QVector<Zone> m_zones;
    bool m_supportsModes = false;
    bool m_modeWritable = false;
    int m_hardwareMode = 0;

    int m_selectedZone = 0;
    bool m_linkZones = true;
    int m_brightness = 50;
    int m_lastOnBrightness = 70;

    qreal m_hue = 0.6;
    qreal m_saturation = 0.0;
    qreal m_value = 1.0;

    QString m_effectMode = QStringLiteral("static");
    int m_effectSpeed = 50;
    int m_typingTimeout = 8;
    QColor m_previewColor = Qt::white;
    int m_previewBrightness = 50;
    bool m_typingActive = false;

    bool m_matchTheme = false;
    QColor m_themeAccent = QColor(QStringLiteral("#FFD60A"));

    QString m_statusCode = QStringLiteral("ok");
    QString m_errorDetail;

    QVector<Preset> m_presets;
    bool m_hasSavedConfig = false;
    bool m_dirtyConfig = false;
    bool m_suppressWatcher = false;
    QByteArray m_lastSavedPayload;

    QTimer m_saveTimer;
    QTimer m_effectTimer;
    QElapsedTimer m_clock;
    double m_lastTypingAtSec = -1000.0;
    double m_typingWakeAtSec = -1000.0;

    QColor m_lastHwColor;
    int m_lastHwRawBrightness = -1;

    // Smooth gradual transitions for On/Off, brightness, and static color changes.
    bool m_transitionActive = false;
    double m_transitionStartSec = 0.0;
    double m_transitionDurationSec = 0.45;
    QColor m_transitionFromColor = Qt::white;
    QColor m_transitionToColor = Qt::white;
    double m_transitionFromBrightness = 0.0;
    double m_transitionToBrightness = 0.0;
    QColor m_currentOutputColor = Qt::white;
    double m_currentOutputBrightness = 0.0;

    LaptopKeyWatcher m_keyWatcher;
    QFileSystemWatcher m_configWatcher;
};
