#pragma once

#include <QColor>
#include <QObject>
#include <QSocketNotifier>
#include <QString>
#include <QTimer>

struct EffectParams {
    QString mode = QStringLiteral("static");
    QColor baseColor = Qt::white;
    int targetBrightness = 70;
    int speed = 50;
    int typingTimeoutSec = 8;
    bool powerOn = true;
};

struct EffectFrame {
    QColor color = Qt::white;
    int brightness = 0;

    bool operator==(const EffectFrame &other) const {
        return color == other.color && brightness == other.brightness;
    }
    bool operator!=(const EffectFrame &other) const { return !(*this == other); }
};

class EffectEngine {
public:
    static QString normalizeMode(const QString &mode);
    static bool isDynamicMode(const QString &mode);
    static EffectFrame computeFrame(const EffectParams &params,
                                    double elapsedSec,
                                    double idleSec = -1.0,
                                    double activeForSec = 1.0);
};

// Detects typing strictly on the laptop's built-in AT keyboard (i8042/serio0),
// ignoring external USB/Bluetooth keyboards and the touchpad. Uses evdev when
// readable, and falls back to the world-readable IRQ 1 i8042 counter in
// /proc/interrupts so no extra group membership or root privileges are needed.
class LaptopKeyWatcher : public QObject {
    Q_OBJECT

public:
    explicit LaptopKeyWatcher(const QString &interruptsPath = QStringLiteral("/proc/interrupts"),
                              const QString &sysInputRoot = QStringLiteral("/sys/class/input"),
                              QObject *parent = nullptr);
    ~LaptopKeyWatcher() override;

    void start();
    void stop();
    bool isRunning() const { return m_running; }
    bool usingEvdev() const { return m_evdevFd >= 0; }

    static qint64 readKeyboardIrqCount(const QString &interruptsPath);

signals:
    void activityDetected();

private:
    bool tryOpenBuiltInEvdev();
    void closeEvdev();
    void onEvdevReadable();
    void pollInterrupts();

    QString m_interruptsPath;
    QString m_sysInputRoot;
    bool m_running = false;

    int m_evdevFd = -1;
    QSocketNotifier *m_notifier = nullptr;

    QTimer m_irqTimer;
    qint64 m_lastIrqCount = -1;
};
