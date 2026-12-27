#include "backend.h"

#include <QCollator>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <QtMath>
#include <algorithm>

namespace {

QString defaultConfigPath() {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
    return (base.isEmpty() ? QDir::homePath() + QStringLiteral("/.config") : base)
        + QStringLiteral("/keyglow/config.json");
}

QColor parseMultiIntensity(const QString &text) {
    const QStringList parts = text.trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.size() < 3)
        return Qt::white;
    bool okR = false, okG = false, okB = false;
    const int r = qBound(0, parts[0].toInt(&okR), 255);
    const int g = qBound(0, parts[1].toInt(&okG), 255);
    const int b = qBound(0, parts[2].toInt(&okB), 255);
    if (!okR || !okG || !okB)
        return Qt::white;
    return QColor(r, g, b);
}

QVector<Backend::Preset> defaultPresets() {
    return {
        {QStringLiteral("work"), QStringLiteral("Work"), QColor(QStringLiteral("#FFF4E6")), 75, QStringLiteral("static"), 50, 8},
        {QStringLiteral("hearth"), QStringLiteral("Fireplace"), QColor(QStringLiteral("#FF6814")), 80, QStringLiteral("fireplace"), 55, 8},
        {QStringLiteral("flow"), QStringLiteral("Flow"), QColor(QStringLiteral("#7AA2F7")), 75, QStringLiteral("gradient"), 45, 8},
        {QStringLiteral("typing"), QStringLiteral("Typing"), QColor(QStringLiteral("#89B4FA")), 70, QStringLiteral("typing"), 50, 8},
    };
}

} // namespace

Backend::Backend(const QString &ledsRoot,
                 const QString &configPath,
                 const QString &platformModePath,
                 bool daemonMode,
                 const QString &interruptsPath,
                 QObject *parent)
    : QObject(parent),
      m_ledsRoot(ledsRoot),
      m_configPath(configPath.isEmpty() ? defaultConfigPath() : configPath),
      m_platformModePath(platformModePath),
      m_daemonMode(daemonMode),
      m_keyWatcher(interruptsPath, QStringLiteral("/sys/class/input"), this) {
    m_clock.start();

    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(200);
    connect(&m_saveTimer, &QTimer::timeout, this, &Backend::saveConfigNow);

    // 60ms ticks (~16 FPS) keep animations smooth while staying well within
    // Clevo's ~14ms EC ACPI transaction time.
    m_effectTimer.setInterval(60);
    connect(&m_effectTimer, &QTimer::timeout, this, &Backend::onEffectTick);

    connect(&m_keyWatcher, &LaptopKeyWatcher::activityDetected,
            this, &Backend::triggerTypingActivity);

    connect(&m_configWatcher, &QFileSystemWatcher::fileChanged,
            this, &Backend::reloadFromExternalConfig);
    connect(&m_configWatcher, &QFileSystemWatcher::directoryChanged,
            this, &Backend::reloadFromExternalConfig);

    m_presets = defaultPresets();
    loadConfig();
    detectHardware();

    // If hardware is present and we didn't have a saved config yet, adopt the
    // hardware's current brightness and color so opening the app never
    // unexpectedly jumps the user's lights.
    if (!m_hasSavedConfig && !m_zones.isEmpty()) {
        const Zone &z = m_zones.first();
        m_brightness = rawToPercent(z.rawBrightness, z.maxBrightness);
        if (m_brightness > 0)
            m_lastOnBrightness = m_brightness;
        syncHsvFromColor(z.color);
    }

    m_previewColor = activeColor();
    m_previewBrightness = m_brightness;
    if (!m_zones.isEmpty()) {
        m_currentOutputColor = m_zones.first().color;
        m_currentOutputBrightness = rawToPercent(m_zones.first().rawBrightness, m_zones.first().maxBrightness);
    } else {
        m_currentOutputColor = m_previewColor;
        m_currentOutputBrightness = m_brightness;
    }
    updateEffectLoop();
}

Backend::~Backend() {
    m_effectTimer.stop();
    m_keyWatcher.stop();
    if (m_dirtyConfig && !m_daemonMode)
        saveConfigNow();
}

QString Backend::daemonLockPath() {
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    const QString dir = runtime.isEmpty() ? QDir::tempPath() : runtime;
    return dir + QStringLiteral("/keyglow-daemon.lock");
}

bool Backend::isDaemonRunning() {
    QLockFile probe(daemonLockPath());
    probe.setStaleLockTime(0);
    if (probe.tryLock(0)) {
        probe.unlock();
        return false;
    }
    return true;
}

bool Backend::writable() const {
    if (m_zones.isEmpty())
        return false;
    return std::all_of(m_zones.begin(), m_zones.end(), [](const Zone &z) { return z.writable; });
}

bool Backend::supportsRgb() const {
    return std::any_of(m_zones.begin(), m_zones.end(), [](const Zone &z) { return z.rgb; });
}

QVariantList Backend::zoneColors() const {
    QVariantList list;
    list.reserve(m_zones.size());
    for (const Zone &z : m_zones)
        list.append(z.color);
    return list;
}

QString Backend::deviceName() const {
    if (m_zones.isEmpty())
        return QString();
    return m_zones.first().name;
}

int Backend::rawBrightness() const {
    return percentToRaw(m_brightness, maxBrightness());
}

int Backend::maxBrightness() const {
    return m_zones.isEmpty() ? 255 : m_zones.first().maxBrightness;
}

QColor Backend::color() const {
    return activeColor();
}

QString Backend::hexColor() const {
    return activeColor().name(QColor::HexRgb).toUpper();
}

QVariantList Backend::presets() const {
    QVariantList list;
    list.reserve(m_presets.size());
    for (const Preset &p : m_presets) {
        QVariantMap map;
        map.insert(QStringLiteral("id"), p.id);
        map.insert(QStringLiteral("name"), p.name);
        map.insert(QStringLiteral("color"), p.color.name(QColor::HexRgb).toUpper());
        map.insert(QStringLiteral("brightness"), p.brightness);
        map.insert(QStringLiteral("mode"), p.mode);
        map.insert(QStringLiteral("speed"), p.speed);
        map.insert(QStringLiteral("typingTimeout"), p.typingTimeout);
        list.append(map);
    }
    return list;
}

QString Backend::activePresetId() const {
    if (m_matchTheme || m_brightness == 0)
        return QString();
    const QColor current = activeColor();
    for (const Preset &p : m_presets) {
        if (p.mode != m_effectMode || p.brightness != m_brightness)
            continue;
        // Color-independent modes (gradient, fireplace) match on mode + brightness.
        if (p.mode == QStringLiteral("gradient") || p.mode == QStringLiteral("fireplace"))
            return p.id;
        if (!supportsRgb() || p.color == current)
            return p.id;
    }
    return QString();
}

void Backend::setThemeAccent(const QColor &accent) {
    if (!accent.isValid() || m_themeAccent == accent)
        return;
    m_themeAccent = accent;
    if (m_matchTheme && supportsRgb()) {
        setActiveColorInternal(m_themeAccent);
        syncHsvFromColor(m_themeAccent);
        if (!EffectEngine::isDynamicMode(m_effectMode)) {
            m_previewColor = m_themeAccent;
            applyToHardware();
            emit previewChanged();
        }
    }
    emit stateChanged();
}

void Backend::setSelectedZone(int index) {
    if (m_zones.isEmpty())
        return;
    const int clamped = qBound(0, index, m_zones.size() - 1);
    if (m_selectedZone == clamped)
        return;
    m_selectedZone = clamped;
    syncHsvFromColor(activeColor());
    emit stateChanged();
}

void Backend::setLinkZones(bool linked) {
    if (m_linkZones == linked)
        return;
    m_linkZones = linked;
    if (m_linkZones && !m_zones.isEmpty()) {
        const QColor c = activeColor();
        for (Zone &z : m_zones)
            z.color = c;
        if (!EffectEngine::isDynamicMode(m_effectMode))
            applyToHardware();
        scheduleSave();
    }
    emit stateChanged();
}

void Backend::setWindowActive(bool active) {
    if (m_windowActive == active)
        return;
    m_windowActive = active;
    updateEffectLoop();
    emit stateChanged();
}

void Backend::startConfigWatcher() {
    rearmConfigWatcher();
}

void Backend::refresh() {
    detectHardware();
    if (!m_zones.isEmpty() && !EffectEngine::isDynamicMode(m_effectMode)) {
        const Zone &z = m_zones[qBound(0, m_selectedZone, m_zones.size() - 1)];
        m_brightness = rawToPercent(z.rawBrightness, z.maxBrightness);
        if (m_brightness > 0)
            m_lastOnBrightness = m_brightness;
        syncHsvFromColor(z.color);
        m_previewColor = z.color;
        m_previewBrightness = m_brightness;
        emit previewChanged();
    }
    emit stateChanged();
}

void Backend::togglePower() {
    setPower(!powerOn());
}

void Backend::setPower(bool on) {
    if (on) {
        setBrightness(m_lastOnBrightness > 0 ? m_lastOnBrightness : 70);
    } else {
        setBrightness(0);
    }
}

void Backend::setBrightness(int percent) {
    const int clamped = qBound(0, percent, 100);
    if (clamped > 0)
        m_lastOnBrightness = clamped;
    const bool changed = (m_brightness != clamped);
    m_brightness = clamped;
    for (Zone &z : m_zones)
        z.rawBrightness = percentToRaw(m_brightness, z.maxBrightness);

    if (!EffectEngine::isDynamicMode(m_effectMode) || m_brightness == 0) {
        m_previewColor = activeColor();
        m_previewBrightness = m_brightness;
        if (m_daemonMode) {
            const bool powerEdge = (m_brightness == 0) != (qRound(m_currentOutputBrightness) == 0);
            startTransition(activeColor(), m_brightness, powerEdge ? 0.50 : 0.22);
        } else if (!deferToDaemon()) {
            applyToHardware();
        }
        emit previewChanged();
    }
    updateEffectLoop();
    scheduleSave(!m_daemonMode && (deferToDaemon() || EffectEngine::isDynamicMode(m_effectMode)));
    if (changed || m_statusCode != QStringLiteral("ok"))
        emit stateChanged();
}

void Backend::stepBrightness(int delta) {
    setBrightness(m_brightness + delta);
}

void Backend::setColor(const QColor &c) {
    if (!c.isValid())
        return;
    const QColor opaque(c.red(), c.green(), c.blue());
    m_matchTheme = false;
    setActiveColorInternal(opaque);
    syncHsvFromColor(opaque);
    // Picking a specific color while in a rainbow/fire mode switches back to
    // static so the user sees the color they picked immediately.
    if (m_effectMode == QStringLiteral("gradient") || m_effectMode == QStringLiteral("fireplace"))
        m_effectMode = QStringLiteral("static");
    if (m_brightness == 0) {
        m_brightness = m_lastOnBrightness > 0 ? m_lastOnBrightness : 70;
        for (Zone &z : m_zones)
            z.rawBrightness = percentToRaw(m_brightness, z.maxBrightness);
    }
    if (!EffectEngine::isDynamicMode(m_effectMode)) {
        m_previewColor = opaque;
        m_previewBrightness = m_brightness;
        if (m_daemonMode) {
            startTransition(opaque, m_brightness, 0.25);
        } else if (!deferToDaemon()) {
            applyToHardware();
        }
        emit previewChanged();
    }
    updateEffectLoop();
    scheduleSave(!m_daemonMode && deferToDaemon());
    emit stateChanged();
}

bool Backend::setHexColor(const QString &hex) {
    QString normalized = hex.trimmed();
    if (!normalized.startsWith(QLatin1Char('#')))
        normalized.prepend(QLatin1Char('#'));
    if (normalized.size() != 7)
        return false;
    const QColor parsed(normalized);
    if (!parsed.isValid())
        return false;
    setColor(parsed);
    return true;
}

void Backend::setRgb(int r, int g, int b) {
    setColor(QColor(qBound(0, r, 255), qBound(0, g, 255), qBound(0, b, 255)));
}

void Backend::setHsv(qreal h, qreal s, qreal v) {
    m_hue = qBound(0.0, h, 1.0);
    m_saturation = qBound(0.0, s, 1.0);
    m_value = qBound(0.0, v, 1.0);
    const qreal safeHue = m_hue >= 1.0 ? 0.0 : m_hue;
    const QColor c = QColor::fromHsvF(safeHue, m_saturation, m_value);
    m_matchTheme = false;
    setActiveColorInternal(c);
    if (m_effectMode == QStringLiteral("gradient") || m_effectMode == QStringLiteral("fireplace"))
        m_effectMode = QStringLiteral("static");
    if (m_brightness == 0) {
        m_brightness = m_lastOnBrightness > 0 ? m_lastOnBrightness : 70;
        for (Zone &z : m_zones)
            z.rawBrightness = percentToRaw(m_brightness, z.maxBrightness);
    }
    if (!EffectEngine::isDynamicMode(m_effectMode)) {
        m_previewColor = c;
        m_previewBrightness = m_brightness;
        if (m_daemonMode) {
            startTransition(c, m_brightness, 0.20);
        } else if (!deferToDaemon()) {
            applyToHardware();
        }
        emit previewChanged();
    }
    updateEffectLoop();
    scheduleSave();
    emit stateChanged();
}

void Backend::setEffectMode(const QString &mode) {
    const QString normalized = EffectEngine::normalizeMode(mode);
    if (m_effectMode == normalized)
        return;
    m_effectMode = normalized;
    if (m_brightness == 0) {
        m_brightness = m_lastOnBrightness > 0 ? m_lastOnBrightness : 70;
        for (Zone &z : m_zones)
            z.rawBrightness = percentToRaw(m_brightness, z.maxBrightness);
    }
    if (m_effectMode == QStringLiteral("typing")) {
        // Start idle (off) until a key is pressed on the laptop keyboard.
        m_lastTypingAtSec = -1000.0;
        m_typingWakeAtSec = -1000.0;
        m_typingActive = false;
    }
    if (!EffectEngine::isDynamicMode(m_effectMode)) {
        m_previewColor = activeColor();
        m_previewBrightness = m_brightness;
        if (m_daemonMode) {
            startTransition(activeColor(), m_brightness, 0.35);
        } else if (!deferToDaemon()) {
            applyToHardware();
        }
        emit previewChanged();
    }
    updateEffectLoop();
    scheduleSave(true);
    emit stateChanged();
}

void Backend::setEffectSpeed(int speed) {
    const int clamped = qBound(1, speed, 100);
    if (m_effectSpeed == clamped)
        return;
    m_effectSpeed = clamped;
    scheduleSave();
    emit stateChanged();
}

void Backend::setTypingTimeout(int seconds) {
    const int clamped = qBound(2, seconds, 60);
    if (m_typingTimeout == clamped)
        return;
    m_typingTimeout = clamped;
    scheduleSave();
    emit stateChanged();
}

void Backend::triggerTypingActivity() {
    const double now = m_clock.elapsed() / 1000.0;
    const double prevIdle = now - m_lastTypingAtSec;
    if (prevIdle > m_typingTimeout + 0.95 || m_lastTypingAtSec < 0.0)
        m_typingWakeAtSec = now;
    m_lastTypingAtSec = now;
    m_typingActive = true;
    if (m_effectMode == QStringLiteral("typing") && powerOn())
        onEffectTick();
}

void Backend::setMatchTheme(bool enabled) {
    if (m_matchTheme == enabled)
        return;
    m_matchTheme = enabled;
    if (m_matchTheme && supportsRgb()) {
        setActiveColorInternal(m_themeAccent);
        syncHsvFromColor(m_themeAccent);
        if (m_effectMode == QStringLiteral("gradient") || m_effectMode == QStringLiteral("fireplace"))
            m_effectMode = QStringLiteral("static");
        if (m_brightness == 0) {
            m_brightness = m_lastOnBrightness > 0 ? m_lastOnBrightness : 70;
            for (Zone &z : m_zones)
                z.rawBrightness = percentToRaw(m_brightness, z.maxBrightness);
        }
        if (!EffectEngine::isDynamicMode(m_effectMode)) {
            m_previewColor = m_themeAccent;
            m_previewBrightness = m_brightness;
            if (m_daemonMode) {
                startTransition(m_themeAccent, m_brightness, 0.30);
            } else if (!deferToDaemon()) {
                applyToHardware();
            }
            emit previewChanged();
        }
        updateEffectLoop();
    }
    scheduleSave(true);
    emit stateChanged();
}

void Backend::toggleMatchTheme() {
    setMatchTheme(!m_matchTheme);
}

void Backend::setHardwareMode(int mode) {
    if (!m_supportsModes)
        return;
    const int clamped = qBound(0, mode, 7);
    m_hardwareMode = clamped;
    QString err;
    if (!writeSysfsFile(m_platformModePath, QByteArray::number(clamped) + '\n', &err)) {
        m_statusCode = QStringLiteral("write_error");
        m_errorDetail = err;
    } else if (m_hardwareMode == 0) {
        applyToHardware();
    }
    scheduleSave();
    emit stateChanged();
}

void Backend::applyPreset(int index) {
    if (index < 0 || index >= m_presets.size())
        return;
    const Preset &p = m_presets[index];
    m_matchTheme = false;
    m_brightness = qBound(0, p.brightness, 100);
    if (m_brightness > 0)
        m_lastOnBrightness = m_brightness;
    m_effectMode = EffectEngine::normalizeMode(p.mode);
    m_effectSpeed = qBound(1, p.speed, 100);
    m_typingTimeout = qBound(2, p.typingTimeout, 60);
    for (Zone &z : m_zones)
        z.rawBrightness = percentToRaw(m_brightness, z.maxBrightness);
    if (supportsRgb() && p.color.isValid()) {
        for (Zone &z : m_zones)
            z.color = p.color;
        syncHsvFromColor(p.color);
    }
    if (m_effectMode == QStringLiteral("typing")) {
        m_lastTypingAtSec = -1000.0;
        m_typingWakeAtSec = -1000.0;
        m_typingActive = false;
    }
    if (!EffectEngine::isDynamicMode(m_effectMode)) {
        m_previewColor = activeColor();
        m_previewBrightness = m_brightness;
        if (m_daemonMode) {
            startTransition(activeColor(), m_brightness, 0.40);
        } else if (!deferToDaemon()) {
            applyToHardware();
        }
        emit previewChanged();
    }
    updateEffectLoop();
    scheduleSave(true);
    emit stateChanged();
}

void Backend::savePreset(const QString &name) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return;
    const QColor current = activeColor();
    const int pct = m_brightness > 0 ? m_brightness : m_lastOnBrightness;
    for (Preset &p : m_presets) {
        if (p.name.compare(trimmed, Qt::CaseInsensitive) == 0) {
            p.name = trimmed;
            p.color = current;
            p.brightness = pct;
            p.mode = m_effectMode;
            p.speed = m_effectSpeed;
            p.typingTimeout = m_typingTimeout;
            scheduleSave(true);
            emit presetsChanged();
            emit stateChanged();
            return;
        }
    }
    Preset p;
    p.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    p.name = trimmed;
    p.color = current;
    p.brightness = pct;
    p.mode = m_effectMode;
    p.speed = m_effectSpeed;
    p.typingTimeout = m_typingTimeout;
    m_presets.append(p);
    scheduleSave(true);
    emit presetsChanged();
    emit stateChanged();
}

void Backend::removePreset(const QString &id) {
    const auto it = std::remove_if(m_presets.begin(), m_presets.end(),
                                   [&](const Preset &p) { return p.id == id; });
    if (it == m_presets.end())
        return;
    m_presets.erase(it, m_presets.end());
    scheduleSave(true);
    emit presetsChanged();
    emit stateChanged();
}

bool Backend::applySavedConfig() {
    if (m_zones.isEmpty())
        return false;
    if (m_matchTheme && supportsRgb()) {
        for (Zone &z : m_zones)
            z.color = m_themeAccent;
        syncHsvFromColor(m_themeAccent);
    }
    for (Zone &z : m_zones)
        z.rawBrightness = percentToRaw(m_brightness, z.maxBrightness);
    if (EffectEngine::isDynamicMode(m_effectMode) && powerOn()) {
        onEffectTick();
        return m_statusCode == QStringLiteral("ok");
    }
    if (m_daemonMode) {
        // Fade smoothly in on startup/apply rather than snapping from 0.
        startTransition(activeColor(), m_brightness, 0.50);
        return m_statusCode == QStringLiteral("ok");
    }
    return applyToHardware();
}

bool Backend::saveConfigNow() {
    m_saveTimer.stop();
    m_dirtyConfig = false;

    const QFileInfo info(m_configPath);
    if (!QDir().mkpath(info.absolutePath()))
        return false;

    QJsonObject root;
    root.insert(QStringLiteral("brightness"), m_brightness);
    root.insert(QStringLiteral("lastOnBrightness"), m_lastOnBrightness);
    root.insert(QStringLiteral("color"), activeColor().name(QColor::HexRgb).toUpper());
    root.insert(QStringLiteral("mode"), m_effectMode);
    root.insert(QStringLiteral("speed"), m_effectSpeed);
    root.insert(QStringLiteral("typingTimeout"), m_typingTimeout);
    root.insert(QStringLiteral("matchTheme"), m_matchTheme);
    root.insert(QStringLiteral("linkZones"), m_linkZones);
    root.insert(QStringLiteral("hardwareMode"), m_hardwareMode);

    QJsonArray zonesArray;
    for (const Zone &z : m_zones)
        zonesArray.append(z.color.name(QColor::HexRgb).toUpper());
    root.insert(QStringLiteral("zoneColors"), zonesArray);

    QJsonArray presetsArray;
    for (const Preset &p : m_presets) {
        QJsonObject obj;
        obj.insert(QStringLiteral("id"), p.id);
        obj.insert(QStringLiteral("name"), p.name);
        obj.insert(QStringLiteral("color"), p.color.name(QColor::HexRgb).toUpper());
        obj.insert(QStringLiteral("brightness"), p.brightness);
        obj.insert(QStringLiteral("mode"), p.mode);
        obj.insert(QStringLiteral("speed"), p.speed);
        obj.insert(QStringLiteral("typingTimeout"), p.typingTimeout);
        presetsArray.append(obj);
    }
    root.insert(QStringLiteral("presets"), presetsArray);

    // Save atomically without direct-write fallback so a permission failure
    // never truncates the existing config file.
    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);
    m_suppressWatcher = true;
    m_lastSavedPayload = payload;
    QSaveFile file(m_configPath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        m_suppressWatcher = false;
        return false;
    }
    if (file.write(payload) != payload.size()) {
        m_suppressWatcher = false;
        return false;
    }
    const bool ok = file.commit();
    QTimer::singleShot(80, this, [this] { m_suppressWatcher = false; });
    return ok;
}

void Backend::detectHardware() {
    QVector<QColor> previousColors;
    for (const Zone &z : m_zones)
        previousColors.append(z.color);

    m_zones.clear();
    m_statusCode = QStringLiteral("ok");
    m_errorDetail.clear();

    QDir dir(m_ledsRoot);
    if (!dir.exists()) {
        m_statusCode = QStringLiteral("no_device");
        m_errorDetail = m_ledsRoot;
        return;
    }

    QStringList entries = dir.entryList({QStringLiteral("*kbd_backlight*")},
                                        QDir::Dirs | QDir::NoDotAndDotDot);
    QCollator collator;
    collator.setNumericMode(true);
    std::sort(entries.begin(), entries.end(), collator);

    for (const QString &name : entries) {
        const QString zonePath = dir.filePath(name);
        const QString brightnessPath = zonePath + QStringLiteral("/brightness");
        if (!QFileInfo::exists(brightnessPath))
            continue;

        Zone z;
        z.name = name;
        z.path = zonePath;
        const int maxVal = readSysfsFile(zonePath + QStringLiteral("/max_brightness")).trimmed().toInt();
        z.maxBrightness = maxVal > 0 ? maxVal : 255;
        z.rawBrightness = qBound(0, readSysfsFile(brightnessPath).trimmed().toInt(), z.maxBrightness);

        const QString multiPath = zonePath + QStringLiteral("/multi_intensity");
        z.rgb = QFileInfo::exists(multiPath);
        if (z.rgb) {
            z.color = parseMultiIntensity(readSysfsFile(multiPath));
            z.writable = QFileInfo(brightnessPath).isWritable() && QFileInfo(multiPath).isWritable();
        } else {
            z.color = Qt::white;
            z.writable = QFileInfo(brightnessPath).isWritable();
        }
        m_zones.append(z);
    }

    if (m_hasSavedConfig && !previousColors.isEmpty()) {
        for (int i = 0; i < m_zones.size(); ++i) {
            if (i < previousColors.size() && previousColors[i].isValid())
                m_zones[i].color = previousColors[i];
        }
    }

    if (m_selectedZone >= m_zones.size())
        m_selectedZone = 0;

    m_supportsModes = QFileInfo::exists(m_platformModePath);
    m_modeWritable = m_supportsModes && QFileInfo(m_platformModePath).isWritable();
    if (m_supportsModes)
        m_hardwareMode = qBound(0, readSysfsFile(m_platformModePath).trimmed().toInt(), 7);

    if (m_zones.isEmpty()) {
        m_statusCode = QStringLiteral("no_device");
        m_errorDetail = m_ledsRoot;
    } else if (!writable()) {
        m_statusCode = QStringLiteral("no_permission");
        m_errorDetail = m_zones.first().path;
    }
}

void Backend::loadConfig() {
    QFile file(m_configPath);
    if (!file.open(QIODevice::ReadOnly))
        return;

    const QByteArray raw = file.readAll();
    const QJsonDocument doc = QJsonDocument::fromJson(raw);
    if (!doc.isObject())
        return;

    m_lastSavedPayload = raw;
    const QJsonObject root = doc.object();
    m_hasSavedConfig = true;
    m_brightness = qBound(0, root.value(QStringLiteral("brightness")).toInt(70), 100);
    m_lastOnBrightness = qBound(1, root.value(QStringLiteral("lastOnBrightness")).toInt(70), 100);
    m_effectMode = EffectEngine::normalizeMode(root.value(QStringLiteral("mode")).toString(QStringLiteral("static")));
    m_effectSpeed = qBound(1, root.value(QStringLiteral("speed")).toInt(50), 100);
    m_typingTimeout = qBound(2, root.value(QStringLiteral("typingTimeout")).toInt(8), 60);
    m_matchTheme = root.value(QStringLiteral("matchTheme")).toBool(false);
    m_linkZones = root.value(QStringLiteral("linkZones")).toBool(true);
    m_hardwareMode = qBound(0, root.value(QStringLiteral("hardwareMode")).toInt(0), 7);

    const QColor savedColor(root.value(QStringLiteral("color")).toString(QStringLiteral("#FFFFFF")));
    const QColor effectiveColor = m_matchTheme ? m_themeAccent
                                               : (savedColor.isValid() ? savedColor : Qt::white);
    syncHsvFromColor(effectiveColor);

    const QJsonArray zoneColorsArray = root.value(QStringLiteral("zoneColors")).toArray();
    if (!m_zones.isEmpty()) {
        for (int i = 0; i < m_zones.size(); ++i) {
            const QColor zc = (i < zoneColorsArray.size())
                ? QColor(zoneColorsArray[i].toString())
                : effectiveColor;
            m_zones[i].color = m_matchTheme ? m_themeAccent : (zc.isValid() ? zc : effectiveColor);
        }
    } else if (!zoneColorsArray.isEmpty()) {
        for (const QJsonValue &v : zoneColorsArray) {
            Zone placeholder;
            const QColor c(v.toString());
            placeholder.color = c.isValid() ? c : effectiveColor;
            m_zones.append(placeholder);
        }
    } else {
        Zone placeholder;
        placeholder.color = effectiveColor;
        m_zones = {placeholder};
    }

    if (root.contains(QStringLiteral("presets")) && root.value(QStringLiteral("presets")).isArray()) {
        QVector<Preset> loaded;
        for (const QJsonValue &v : root.value(QStringLiteral("presets")).toArray()) {
            const QJsonObject obj = v.toObject();
            const QString name = obj.value(QStringLiteral("name")).toString().trimmed();
            const QColor c(obj.value(QStringLiteral("color")).toString());
            if (name.isEmpty() || !c.isValid())
                continue;
            Preset p;
            p.id = obj.value(QStringLiteral("id")).toString();
            if (p.id.isEmpty())
                p.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            p.name = name;
            p.color = c;
            p.brightness = qBound(0, obj.value(QStringLiteral("brightness")).toInt(70), 100);
            p.mode = EffectEngine::normalizeMode(obj.value(QStringLiteral("mode")).toString(QStringLiteral("static")));
            p.speed = qBound(1, obj.value(QStringLiteral("speed")).toInt(50), 100);
            p.typingTimeout = qBound(2, obj.value(QStringLiteral("typingTimeout")).toInt(8), 60);
            loaded.append(p);
        }
        m_presets = loaded;
    }
}

void Backend::reloadFromExternalConfig() {
    rearmConfigWatcher();
    if (m_suppressWatcher)
        return;

    QFile file(m_configPath);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QByteArray raw = file.readAll();
    if (raw.isEmpty() || raw == m_lastSavedPayload)
        return;

    const QString prevMode = m_effectMode;
    const bool prevPower = powerOn();
    loadConfig();
    if (m_effectMode == QStringLiteral("typing") && prevMode != QStringLiteral("typing")) {
        m_lastTypingAtSec = -1000.0;
        m_typingWakeAtSec = -1000.0;
        m_typingActive = false;
    }

    if (m_daemonMode) {
        if (!EffectEngine::isDynamicMode(m_effectMode) || !powerOn()) {
            const bool powerToggled = (prevPower != powerOn());
            startTransition(activeColor(), m_brightness, powerToggled ? 0.50 : 0.25);
        } else {
            m_transitionActive = false;
        }
    } else if (!EffectEngine::isDynamicMode(m_effectMode)) {
        m_previewColor = activeColor();
        m_previewBrightness = m_brightness;
        emit previewChanged();
    }

    updateEffectLoop();
    emit presetsChanged();
    emit stateChanged();
}

void Backend::rearmConfigWatcher() {
    if (!m_configWatcher.files().isEmpty())
        m_configWatcher.removePaths(m_configWatcher.files());
    if (!m_configWatcher.directories().isEmpty())
        m_configWatcher.removePaths(m_configWatcher.directories());

    const QFileInfo info(m_configPath);
    const QString dirPath = info.absolutePath();
    if (QFileInfo::exists(dirPath))
        m_configWatcher.addPath(dirPath);
    else if (QFileInfo::exists(QFileInfo(dirPath).absolutePath()))
        m_configWatcher.addPath(QFileInfo(dirPath).absolutePath());

    if (info.exists())
        m_configWatcher.addPath(m_configPath);
}

void Backend::scheduleSave(bool immediate) {
    if (m_daemonMode)
        return;
    if (immediate) {
        saveConfigNow();
    } else {
        m_dirtyConfig = true;
        m_saveTimer.start();
    }
}

bool Backend::deferToDaemon() const {
    return !m_daemonMode && m_ledsRoot == QStringLiteral("/sys/class/leds") && isDaemonRunning();
}

void Backend::startTransition(const QColor &toColor, int toBrightnessPct, double durationSec) {
    const double target = qBound(0, toBrightnessPct, 100);
    const QColor destColor = toColor.isValid() ? toColor : Qt::white;
    // If nothing changed, settle immediately without starting the timer.
    if (qRound(m_currentOutputBrightness) == qRound(target)
        && (!supportsRgb() || m_currentOutputColor == destColor)) {
        m_transitionActive = false;
        applyFrameToHardware(destColor, qRound(target), false);
        return;
    }

    m_transitionFromColor = m_currentOutputColor.isValid() ? m_currentOutputColor : destColor;
    m_transitionToColor = destColor;
    m_transitionFromBrightness = m_currentOutputBrightness;
    m_transitionToBrightness = target;
    m_transitionStartSec = m_clock.elapsed() / 1000.0;
    m_transitionDurationSec = qMax(0.06, durationSec);
    m_transitionActive = true;

    if (!m_effectTimer.isActive())
        m_effectTimer.start();
    onEffectTick();
}

void Backend::updateEffectLoop() {
    const bool dynamic = EffectEngine::isDynamicMode(m_effectMode) && powerOn();
    const bool shouldAnimate = (dynamic && (m_daemonMode || m_windowActive))
        || (m_transitionActive && m_daemonMode);

    if (m_effectMode == QStringLiteral("typing") && powerOn() && (m_daemonMode || m_windowActive)) {
        m_keyWatcher.start();
    } else {
        m_keyWatcher.stop();
        if (m_typingActive) {
            m_typingActive = false;
            emit previewChanged();
        }
    }

    if (shouldAnimate) {
        if (!m_effectTimer.isActive())
            m_effectTimer.start();
        onEffectTick();
    } else {
        m_effectTimer.stop();
        const QColor staticColor = activeColor();
        if (m_previewColor != staticColor || m_previewBrightness != m_brightness) {
            m_previewColor = staticColor;
            m_previewBrightness = m_brightness;
            emit previewChanged();
        }
    }
}

void Backend::onEffectTick() {
    const double now = m_clock.elapsed() / 1000.0;

    if (m_transitionActive && (!EffectEngine::isDynamicMode(m_effectMode) || !powerOn())) {
        const double t = qBound(0.0, (now - m_transitionStartSec) / m_transitionDurationSec, 1.0);
        // Cubic smoothstep easing for a natural, gradual fade on/off.
        const double eased = t * t * (3.0 - 2.0 * t);
        const double b = m_transitionFromBrightness
            + (m_transitionToBrightness - m_transitionFromBrightness) * eased;
        const QColor c(
            qRound(m_transitionFromColor.red() + (m_transitionToColor.red() - m_transitionFromColor.red()) * eased),
            qRound(m_transitionFromColor.green() + (m_transitionToColor.green() - m_transitionFromColor.green()) * eased),
            qRound(m_transitionFromColor.blue() + (m_transitionToColor.blue() - m_transitionFromColor.blue()) * eased));

        m_currentOutputColor = c;
        m_currentOutputBrightness = b;
        applyFrameToHardware(c, qRound(b), false);

        if (t >= 1.0) {
            m_transitionActive = false;
            m_currentOutputColor = m_transitionToColor;
            m_currentOutputBrightness = m_transitionToBrightness;
            applyFrameToHardware(m_transitionToColor, qRound(m_transitionToBrightness), false);
            m_effectTimer.stop();
        }
        return;
    }

    EffectParams params;
    params.mode = m_effectMode;
    params.baseColor = activeColor();
    params.targetBrightness = m_brightness;
    params.speed = m_effectSpeed;
    params.typingTimeoutSec = m_typingTimeout;
    params.powerOn = powerOn();

    const double idleSec = m_lastTypingAtSec < 0.0 ? -1.0 : (now - m_lastTypingAtSec);
    const double activeForSec = m_typingWakeAtSec < 0.0 ? 0.0 : (now - m_typingWakeAtSec);
    const EffectFrame frame = EffectEngine::computeFrame(params, now, idleSec, activeForSec);

    const bool nowTypingActive = (m_effectMode == QStringLiteral("typing") && frame.brightness > 0);
    if (m_previewColor != frame.color || m_previewBrightness != frame.brightness || m_typingActive != nowTypingActive) {
        m_previewColor = frame.color;
        m_previewBrightness = frame.brightness;
        m_typingActive = nowTypingActive;
        emit previewChanged();
    }

    // In daemon mode, always drive hardware; in standalone GUI mode, drive
    // hardware only if the background daemon isn't already running.
    if (m_daemonMode || !deferToDaemon()) {
        m_currentOutputColor = frame.color;
        m_currentOutputBrightness = frame.brightness;
        applyFrameToHardware(frame.color, frame.brightness, false);
    }
}

bool Backend::applyFrameToHardware(const QColor &frameColor, int brightnessPct, bool force) {
    if (m_zones.isEmpty()) {
        m_statusCode = QStringLiteral("no_device");
        m_errorDetail = m_ledsRoot;
        return false;
    }
    if (!writable()) {
        m_statusCode = QStringLiteral("no_permission");
        m_errorDetail = m_zones.first().path;
        return false;
    }

    const int raw = percentToRaw(brightnessPct, maxBrightness());
    if (!force && raw == m_lastHwRawBrightness && (!supportsRgb() || frameColor == m_lastHwColor))
        return true;

    QString err;
    for (const Zone &z : m_zones) {
        // Clevo's multicolor LED driver caches multi_intensity until brightness
        // is written, so write RGB first and brightness second to commit both.
        if (z.rgb) {
            const QByteArray rgbPayload = QByteArray::number(frameColor.red()) + ' '
                + QByteArray::number(frameColor.green()) + ' '
                + QByteArray::number(frameColor.blue()) + '\n';
            if (!writeSysfsFile(z.path + QStringLiteral("/multi_intensity"), rgbPayload, &err)) {
                m_statusCode = QStringLiteral("write_error");
                m_errorDetail = err;
                return false;
            }
        }
        const int zRaw = percentToRaw(brightnessPct, z.maxBrightness);
        if (!writeSysfsFile(z.path + QStringLiteral("/brightness"),
                            QByteArray::number(zRaw) + '\n', &err)) {
            m_statusCode = QStringLiteral("write_error");
            m_errorDetail = err;
            return false;
        }
    }

    m_lastHwColor = frameColor;
    m_lastHwRawBrightness = raw;
    m_statusCode = QStringLiteral("ok");
    m_errorDetail.clear();
    return true;
}

bool Backend::applyToHardware() {
    if (m_zones.isEmpty()) {
        m_statusCode = QStringLiteral("no_device");
        m_errorDetail = m_ledsRoot;
        return false;
    }
    if (!writable()) {
        m_statusCode = QStringLiteral("no_permission");
        m_errorDetail = m_zones.first().path;
        return false;
    }

    QString err;
    for (const Zone &z : m_zones) {
        if (z.rgb) {
            const QByteArray rgbPayload = QByteArray::number(z.color.red()) + ' '
                + QByteArray::number(z.color.green()) + ' '
                + QByteArray::number(z.color.blue()) + '\n';
            if (!writeSysfsFile(z.path + QStringLiteral("/multi_intensity"), rgbPayload, &err)) {
                m_statusCode = QStringLiteral("write_error");
                m_errorDetail = err;
                return false;
            }
        }
        const int raw = percentToRaw(m_brightness, z.maxBrightness);
        if (!writeSysfsFile(z.path + QStringLiteral("/brightness"),
                            QByteArray::number(raw) + '\n', &err)) {
            m_statusCode = QStringLiteral("write_error");
            m_errorDetail = err;
            return false;
        }
    }

    m_lastHwColor = activeColor();
    m_lastHwRawBrightness = rawBrightness();
    m_statusCode = QStringLiteral("ok");
    m_errorDetail.clear();
    return true;
}

void Backend::syncHsvFromColor(const QColor &c) {
    float h = 0.0f, s = 0.0f, v = 0.0f;
    c.getHsvF(&h, &s, &v);
    if (h >= 0.0f)
        m_hue = qBound(0.0, static_cast<qreal>(h), 1.0);
    m_saturation = qBound(0.0, static_cast<qreal>(s), 1.0);
    m_value = qBound(0.0, static_cast<qreal>(v), 1.0);
}

QColor Backend::activeColor() const {
    if (m_zones.isEmpty())
        return QColor::fromHsvF(m_hue >= 1.0 ? 0.0 : m_hue, m_saturation, m_value);
    return m_zones[qBound(0, m_selectedZone, m_zones.size() - 1)].color;
}

void Backend::setActiveColorInternal(const QColor &c) {
    if (m_zones.isEmpty())
        return;
    if (m_linkZones) {
        for (Zone &z : m_zones)
            z.color = c;
    } else {
        m_zones[qBound(0, m_selectedZone, m_zones.size() - 1)].color = c;
    }
}

int Backend::percentToRaw(int percent, int maxVal) {
    const int p = qBound(0, percent, 100);
    if (p == 0)
        return 0;
    return qBound(1, qRound(static_cast<double>(p) * maxVal / 100.0), maxVal);
}

int Backend::rawToPercent(int raw, int maxVal) {
    if (maxVal <= 0 || raw <= 0)
        return 0;
    return qBound(1, qRound(static_cast<double>(raw) * 100.0 / maxVal), 100);
}

bool Backend::writeSysfsFile(const QString &path, const QByteArray &data, QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = path + QStringLiteral(": ") + file.errorString();
        return false;
    }
    if (file.write(data) != data.size()) {
        if (error)
            *error = path + QStringLiteral(": ") + file.errorString();
        return false;
    }
    return true;
}

QString Backend::readSysfsFile(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(file.readAll());
}
