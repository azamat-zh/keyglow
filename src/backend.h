#pragma once

#include <QColor>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVector>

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

    Q_PROPERTY(bool matchTheme READ matchTheme NOTIFY stateChanged)
    Q_PROPERTY(QColor themeAccent READ themeAccent NOTIFY stateChanged)
    Q_PROPERTY(int hardwareMode READ hardwareMode NOTIFY stateChanged)
    Q_PROPERTY(QVariantList presets READ presets NOTIFY presetsChanged)
    Q_PROPERTY(QString activePresetId READ activePresetId NOTIFY stateChanged)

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
    };

    explicit Backend(const QString &ledsRoot = QStringLiteral("/sys/class/leds"),
                     const QString &configPath = QString(),
                     const QString &platformModePath = QStringLiteral("/sys/devices/platform/tuxedo_keyboard/kbd_backlight_mode"),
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

    bool matchTheme() const { return m_matchTheme; }
    QColor themeAccent() const { return m_themeAccent; }
    int hardwareMode() const { return m_hardwareMode; }
    QVariantList presets() const;
    QString activePresetId() const;

    void setThemeAccent(const QColor &accent);
    void setSelectedZone(int index);
    void setLinkZones(bool linked);

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void togglePower();
    Q_INVOKABLE void setPower(bool on);
    Q_INVOKABLE void setBrightness(int percent);
    Q_INVOKABLE void stepBrightness(int delta);

    Q_INVOKABLE void setColor(const QColor &color);
    Q_INVOKABLE bool setHexColor(const QString &hex);
    Q_INVOKABLE void setRgb(int r, int g, int b);
    Q_INVOKABLE void setHsv(qreal h, qreal s, qreal v);
    Q_INVOKABLE void setMatchTheme(bool enabled);
    Q_INVOKABLE void toggleMatchTheme();
    Q_INVOKABLE void setHardwareMode(int mode);

    Q_INVOKABLE void applyPreset(int index);
    Q_INVOKABLE void savePreset(const QString &name);
    Q_INVOKABLE void removePreset(const QString &id);

    bool applySavedConfig();
    bool saveConfigNow();

signals:
    void stateChanged();
    void presetsChanged();

private:
    void detectHardware();
    void loadConfig();
    void scheduleSave();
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

    bool m_matchTheme = false;
    QColor m_themeAccent = QColor(QStringLiteral("#FFD60A"));

    QString m_statusCode = QStringLiteral("ok");
    QString m_errorDetail;

    QVector<Preset> m_presets;
    bool m_hasSavedConfig = false;
    bool m_dirtyConfig = false;
    QTimer m_saveTimer;
};
