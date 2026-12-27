#include "backend.h"

#include <QCollator>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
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
        {QStringLiteral("work"), QStringLiteral("Work"), QColor(QStringLiteral("#FFF4E6")), 75},
        {QStringLiteral("night"), QStringLiteral("Night"), QColor(QStringLiteral("#FF9E44")), 30},
        {QStringLiteral("focus"), QStringLiteral("Focus"), QColor(QStringLiteral("#7AA2F7")), 65},
        {QStringLiteral("vivid"), QStringLiteral("Vivid"), QColor(QStringLiteral("#C678DD")), 100},
    };
}

} // namespace

Backend::Backend(const QString &ledsRoot,
                 const QString &configPath,
                 const QString &platformModePath,
                 QObject *parent)
    : QObject(parent),
      m_ledsRoot(ledsRoot),
      m_configPath(configPath.isEmpty() ? defaultConfigPath() : configPath),
      m_platformModePath(platformModePath) {
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(250);
    connect(&m_saveTimer, &QTimer::timeout, this, &Backend::saveConfigNow);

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
}

Backend::~Backend() {
    if (m_dirtyConfig)
        saveConfigNow();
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
        list.append(map);
    }
    return list;
}

QString Backend::activePresetId() const {
    if (m_matchTheme || m_brightness == 0)
        return QString();
    const QColor current = activeColor();
    for (const Preset &p : m_presets) {
        if (p.brightness == m_brightness && (!supportsRgb() || p.color == current))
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
        applyToHardware();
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
        applyToHardware();
        scheduleSave();
    }
    emit stateChanged();
}

void Backend::refresh() {
    detectHardware();
    if (!m_zones.isEmpty()) {
        const Zone &z = m_zones[qBound(0, m_selectedZone, m_zones.size() - 1)];
        m_brightness = rawToPercent(z.rawBrightness, z.maxBrightness);
        if (m_brightness > 0)
            m_lastOnBrightness = m_brightness;
        syncHsvFromColor(z.color);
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
    applyToHardware();
    scheduleSave();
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
    // If the keyboard was off when the user explicitly chose a color, turn it
    // on to their remembered brightness so they can see the new color.
    if (m_brightness == 0) {
        m_brightness = m_lastOnBrightness > 0 ? m_lastOnBrightness : 70;
        for (Zone &z : m_zones)
            z.rawBrightness = percentToRaw(m_brightness, z.maxBrightness);
    }
    applyToHardware();
    scheduleSave();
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
    // Avoid hue wrapping 1.0 to -1 in QColor::fromHsvF.
    const qreal safeHue = m_hue >= 1.0 ? 0.0 : m_hue;
    const QColor c = QColor::fromHsvF(safeHue, m_saturation, m_value);
    m_matchTheme = false;
    setActiveColorInternal(c);
    if (m_brightness == 0) {
        m_brightness = m_lastOnBrightness > 0 ? m_lastOnBrightness : 70;
        for (Zone &z : m_zones)
            z.rawBrightness = percentToRaw(m_brightness, z.maxBrightness);
    }
    applyToHardware();
    scheduleSave();
    emit stateChanged();
}

void Backend::setMatchTheme(bool enabled) {
    if (m_matchTheme == enabled)
        return;
    m_matchTheme = enabled;
    if (m_matchTheme && supportsRgb()) {
        setActiveColorInternal(m_themeAccent);
        syncHsvFromColor(m_themeAccent);
        if (m_brightness == 0) {
            m_brightness = m_lastOnBrightness > 0 ? m_lastOnBrightness : 70;
            for (Zone &z : m_zones)
                z.rawBrightness = percentToRaw(m_brightness, z.maxBrightness);
        }
        applyToHardware();
    }
    scheduleSave();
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
        // Switching back to custom/static mode needs color and brightness re-applied.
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
    for (Zone &z : m_zones)
        z.rawBrightness = percentToRaw(m_brightness, z.maxBrightness);
    if (supportsRgb() && p.color.isValid()) {
        for (Zone &z : m_zones)
            z.color = p.color;
        syncHsvFromColor(p.color);
    }
    applyToHardware();
    scheduleSave();
    emit stateChanged();
}

void Backend::savePreset(const QString &name) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return;
    const QColor current = activeColor();
    const int pct = m_brightness > 0 ? m_brightness : m_lastOnBrightness;
    // Update an existing preset with the same name rather than duplicating it.
    for (Preset &p : m_presets) {
        if (p.name.compare(trimmed, Qt::CaseInsensitive) == 0) {
            p.name = trimmed;
            p.color = current;
            p.brightness = pct;
            scheduleSave();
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
    m_presets.append(p);
    scheduleSave();
    emit presetsChanged();
    emit stateChanged();
}

void Backend::removePreset(const QString &id) {
    const auto it = std::remove_if(m_presets.begin(), m_presets.end(),
                                   [&](const Preset &p) { return p.id == id; });
    if (it == m_presets.end())
        return;
    m_presets.erase(it, m_presets.end());
    scheduleSave();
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
        presetsArray.append(obj);
    }
    root.insert(QStringLiteral("presets"), presetsArray);

    // Save atomically without direct-write fallback so a permission failure
    // never truncates the existing config file.
    QSaveFile file(m_configPath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size())
        return false;
    return file.commit();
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

    // Restore saved zone colors onto newly detected zones if we loaded a config.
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

    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject())
        return;

    const QJsonObject root = doc.object();
    m_hasSavedConfig = true;
    m_brightness = qBound(0, root.value(QStringLiteral("brightness")).toInt(70), 100);
    m_lastOnBrightness = qBound(1, root.value(QStringLiteral("lastOnBrightness")).toInt(70), 100);
    m_matchTheme = root.value(QStringLiteral("matchTheme")).toBool(false);
    m_linkZones = root.value(QStringLiteral("linkZones")).toBool(true);
    m_hardwareMode = qBound(0, root.value(QStringLiteral("hardwareMode")).toInt(0), 7);

    const QColor savedColor(root.value(QStringLiteral("color")).toString(QStringLiteral("#FFFFFF")));
    const QColor effectiveColor = savedColor.isValid() ? savedColor : Qt::white;
    syncHsvFromColor(effectiveColor);

    const QJsonArray zoneColorsArray = root.value(QStringLiteral("zoneColors")).toArray();
    if (!zoneColorsArray.isEmpty()) {
        m_zones.clear();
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
            loaded.append(p);
        }
        m_presets = loaded;
    }
}

void Backend::scheduleSave() {
    m_dirtyConfig = true;
    m_saveTimer.start();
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
        // Clevo's multicolor LED driver caches multi_intensity until brightness
        // is written, so write RGB first and brightness second to commit both.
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

    m_statusCode = QStringLiteral("ok");
    m_errorDetail.clear();
    return true;
}

void Backend::syncHsvFromColor(const QColor &c) {
    float h = 0.0f, s = 0.0f, v = 0.0f;
    c.getHsvF(&h, &s, &v);
    // Keep the previous hue when the color is achromatic so the hue slider
    // doesn't snap back to red when picking white or gray.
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
