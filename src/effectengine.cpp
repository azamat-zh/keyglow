#include "effectengine.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <fcntl.h>
#include <linux/input.h>
#include <unistd.h>

namespace {

double smoothstep(double edge0, double edge1, double x) {
    if (edge1 <= edge0)
        return x >= edge1 ? 1.0 : 0.0;
    const double t = qBound(0.0, (x - edge0) / (edge1 - edge0), 1.0);
    return t * t * (3.0 - 2.0 * t);
}

QColor lerpColor(const QColor &a, const QColor &b, double t) {
    const double k = qBound(0.0, t, 1.0);
    return QColor(qRound(a.red() + (b.red() - a.red()) * k),
                  qRound(a.green() + (b.green() - a.green()) * k),
                  qRound(a.blue() + (b.blue() - a.blue()) * k));
}

} // namespace

QString EffectEngine::normalizeMode(const QString &mode) {
    const QString m = mode.trimmed().toLower();
    if (m == QStringLiteral("breathe")
        || m == QStringLiteral("gradient")
        || m == QStringLiteral("fireplace")
        || m == QStringLiteral("typing")) {
        return m;
    }
    return QStringLiteral("static");
}

bool EffectEngine::isDynamicMode(const QString &mode) {
    return normalizeMode(mode) != QStringLiteral("static");
}

EffectFrame EffectEngine::computeFrame(const EffectParams &params,
                                       double elapsedSec,
                                       double idleSec,
                                       double activeForSec) {
    const int target = qBound(0, params.targetBrightness, 100);
    const QColor base = params.baseColor.isValid() ? params.baseColor : Qt::white;
    if (!params.powerOn || target == 0)
        return {base, 0};

    const QString mode = normalizeMode(params.mode);
    const double speedNorm = qBound(0.0, (params.speed - 1.0) / 99.0, 1.0);

    if (mode == QStringLiteral("static"))
        return {base, target};

    if (mode == QStringLiteral("breathe")) {
        // Cycle period ranges from 7.5s (slow) down to 1.4s (fast).
        const double period = 7.5 - speedNorm * 6.1;
        const double wave = 0.5 - 0.5 * std::cos((2.0 * M_PI * elapsedSec) / period);
        const double eased = smoothstep(0.0, 1.0, wave);
        const double factor = 0.14 + 0.86 * eased;
        return {base, qBound(1, qRound(target * factor), 100)};
    }

    if (mode == QStringLiteral("gradient")) {
        // Smooth full-spectrum rainbow drift: 28s slow, 11s default, 3.2s fast.
        const double period = 28.0 - speedNorm * 24.8;
        const double hue = std::fmod(std::max(0.0, elapsedSec) / period, 1.0);
        return {QColor::fromHsvF(hue, 0.92, 1.0), target};
    }

    if (mode == QStringLiteral("fireplace")) {
        // Layered incommensurate waves produce an organic, cozy hearth flicker
        // without repetitive strobing.
        const double rate = 0.45 + speedNorm * 1.85;
        const double t = elapsedSec * rate;
        const double w1 = std::sin(t * 2.1);
        const double w2 = std::sin(t * 3.73 + 1.1) * 0.65;
        const double w3 = std::sin(t * 6.41 + 2.4) * 0.40;
        const double w4 = std::sin(t * 11.17 + 0.5) * 0.22;
        const double raw = (w1 + w2 + w3 + w4) / 2.27; // roughly [-1, 1]
        const double heat = qBound(0.0, 0.52 + 0.48 * raw, 1.0);

        const QColor deepEmber(255, 34, 0);
        const QColor fireOrange(255, 92, 6);
        const QColor warmAmber(255, 168, 28);
        const QColor flameColor = heat < 0.55
            ? lerpColor(deepEmber, fireOrange, heat / 0.55)
            : lerpColor(fireOrange, warmAmber, (heat - 0.55) / 0.45);

        const double brightnessFactor = 0.42 + 0.58 * heat;
        return {flameColor, qBound(1, qRound(target * brightnessFactor), 100)};
    }

    if (mode == QStringLiteral("typing")) {
        if (idleSec < 0.0)
            return {base, 0};
        const double holdSec = qBound(2, params.typingTimeoutSec, 60);
        const double fadeInSec = 0.18;
        const double fadeOutSec = 0.95;

        double factor = 0.0;
        if (idleSec <= holdSec) {
            factor = smoothstep(0.0, fadeInSec, std::max(0.0, activeForSec));
        } else if (idleSec < holdSec + fadeOutSec) {
            factor = 1.0 - smoothstep(0.0, fadeOutSec, idleSec - holdSec);
        } else {
            factor = 0.0;
        }
        return {base, qBound(0, qRound(target * factor), 100)};
    }

    return {base, target};
}

LaptopKeyWatcher::LaptopKeyWatcher(const QString &interruptsPath,
                                   const QString &sysInputRoot,
                                   QObject *parent)
    : QObject(parent),
      m_interruptsPath(interruptsPath),
      m_sysInputRoot(sysInputRoot) {
    m_irqTimer.setInterval(65);
    connect(&m_irqTimer, &QTimer::timeout, this, &LaptopKeyWatcher::pollInterrupts);
}

LaptopKeyWatcher::~LaptopKeyWatcher() {
    stop();
}

void LaptopKeyWatcher::start() {
    if (m_running)
        return;
    m_running = true;

    if (tryOpenBuiltInEvdev())
        return;

    // Fallback to IRQ 1 (built-in i8042 keyboard interrupt line).
    m_lastIrqCount = readKeyboardIrqCount(m_interruptsPath);
    m_irqTimer.start();
}

void LaptopKeyWatcher::stop() {
    if (!m_running)
        return;
    m_running = false;
    closeEvdev();
    m_irqTimer.stop();
    m_lastIrqCount = -1;
}

qint64 LaptopKeyWatcher::readKeyboardIrqCount(const QString &interruptsPath) {
    QFile file(interruptsPath);
    if (!file.open(QIODevice::ReadOnly))
        return -1;

    // Linux /proc/interrupts format:
    //   "   1:  0  0  12  0  IR-IO-APIC  1-edge  i8042"
    // IRQ 1 is the PS/2 AT keyboard (serio0); IRQ 12 is the touchpad (aux).
    while (!file.atEnd()) {
        const QByteArray line = file.readLine();
        const QByteArray trimmed = line.trimmed();
        if (!trimmed.startsWith("1:"))
            continue;
        if (!trimmed.contains("i8042"))
            continue;

        const QList<QByteArray> tokens = trimmed.split(' ');
        qint64 sum = 0;
        bool sawNumber = false;
        for (int i = 1; i < tokens.size(); ++i) {
            if (tokens[i].isEmpty())
                continue;
            bool ok = false;
            const qint64 n = tokens[i].toLongLong(&ok);
            if (!ok)
                break;
            sum += n;
            sawNumber = true;
        }
        if (sawNumber)
            return sum;
    }
    return -1;
}

bool LaptopKeyWatcher::tryOpenBuiltInEvdev() {
    QDir inputDir(m_sysInputRoot);
    if (!inputDir.exists())
        return false;

    const QStringList events = inputDir.entryList({QStringLiteral("event*")},
                                                  QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &ev : events) {
        QFile physFile(inputDir.filePath(ev + QStringLiteral("/device/phys")));
        if (!physFile.open(QIODevice::ReadOnly))
            continue;
        const QByteArray phys = physFile.readAll().trimmed();
        if (!phys.startsWith("isa0060/serio0"))
            continue;

        const QByteArray devPath = QByteArrayLiteral("/dev/input/") + ev.toLocal8Bit();
        const int fd = ::open(devPath.constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;

        m_evdevFd = fd;
        m_notifier = new QSocketNotifier(m_evdevFd, QSocketNotifier::Read, this);
        connect(m_notifier, &QSocketNotifier::activated, this, &LaptopKeyWatcher::onEvdevReadable);
        return true;
    }
    return false;
}

void LaptopKeyWatcher::closeEvdev() {
    if (m_notifier) {
        m_notifier->setEnabled(false);
        m_notifier->deleteLater();
        m_notifier = nullptr;
    }
    if (m_evdevFd >= 0) {
        ::close(m_evdevFd);
        m_evdevFd = -1;
    }
}

void LaptopKeyWatcher::onEvdevReadable() {
    if (m_evdevFd < 0)
        return;
    struct input_event ev {};
    bool pressed = false;
    while (::read(m_evdevFd, &ev, sizeof(ev)) == static_cast<ssize_t>(sizeof(ev))) {
        if (ev.type == EV_KEY && ev.value > 0)
            pressed = true;
    }
    if (pressed)
        emit activityDetected();
}

void LaptopKeyWatcher::pollInterrupts() {
    const qint64 count = readKeyboardIrqCount(m_interruptsPath);
    if (count < 0)
        return;
    if (m_lastIrqCount >= 0 && count > m_lastIrqCount)
        emit activityDetected();
    m_lastIrqCount = count;
}
