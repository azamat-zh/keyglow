import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 860
    height: 676
    minimumWidth: 720
    minimumHeight: 590
    visible: true
    title: "Keyglow"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    // Pause GUI preview ticks while the window is unfocused.
    onActiveChanged: backend.windowActive = active

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    // Single-key shortcuts pause whenever a text field or modal dialog owns input.
    readonly property bool typing: hexField.activeFocus || savePresetDialog.opened

    readonly property color panelColor: theme.colors.lighter_background || (theme.light ? "#ECEEF2" : "#252532")
    readonly property color subtleTextColor: theme.colors.dark_foreground || theme.foreground
    readonly property color borderColor: theme.colors.selection || theme.colors.muted || "#444444"

    readonly property var lightingModes: [
        { id: "static", label: qsTr("Static") },
        { id: "breathe", label: qsTr("Breathe") },
        { id: "gradient", label: qsTr("Flow") },
        { id: "fireplace", label: qsTr("Fireplace") },
        { id: "typing", label: qsTr("Typing") }
    ]

    readonly property var quickSwatches: [
        { hex: "#FFF4E6", label: qsTr("Warm White") },
        { hex: "#FFFFFF", label: qsTr("Pure White") },
        { hex: "#89B4FA", label: qsTr("Ice Blue") },
        { hex: "#50FA7B", label: qsTr("Emerald") },
        { hex: "#FFB86C", label: qsTr("Amber") },
        { hex: "#FF557F", label: qsTr("Rose") },
        { hex: "#CBA6F7", label: qsTr("Violet") },
        { hex: "#FF3B30", label: qsTr("Crimson") }
    ]

    function cycleMode() {
        for (let i = 0; i < lightingModes.length; ++i) {
            if (lightingModes[i].id === backend.effectMode) {
                backend.setEffectMode(lightingModes[(i + 1) % lightingModes.length].id)
                return
            }
        }
        backend.setEffectMode("static")
    }

    function statusBannerText() {
        if (backend.statusCode === "no_device")
            return qsTr("No keyboard backlight found in %1. Install and load the keyboard backlight driver (for Clevo laptops, tuxedo-drivers-nocompatcheck-dkms and clevo_acpi).").arg(backend.errorDetail)
        if (backend.statusCode === "no_permission")
            return qsTr("Cannot write to %1. Add a udev rule granting your user group write access to keyboard backlight controls.").arg(backend.errorDetail)
        if (backend.statusCode === "write_error")
            return qsTr("Could not update keyboard backlight: %1").arg(backend.errorDetail)
        return ""
    }

    function formatPercent(val) {
        // Read translator.language so the binding re-formats when the language switches.
        void translator.language
        return qsTr("%1%").arg(Number(val).toLocaleString(Qt.locale(), "f", 0))
    }

    function formatSeconds(val) {
        void translator.language
        return qsTr("%1 s").arg(Number(val).toLocaleString(Qt.locale(), "f", 0))
    }

    Shortcut { sequence: "Space"; enabled: !win.typing; onActivated: backend.togglePower() }
    Shortcut { sequence: "Left"; enabled: !win.typing; onActivated: backend.stepBrightness(-10) }
    Shortcut { sequence: "Right"; enabled: !win.typing; onActivated: backend.stepBrightness(10) }
    Shortcut { sequence: "-"; enabled: !win.typing; onActivated: backend.stepBrightness(-10) }
    Shortcut { sequence: "+"; enabled: !win.typing; onActivated: backend.stepBrightness(10) }
    Shortcut { sequence: "="; enabled: !win.typing; onActivated: backend.stepBrightness(10) }
    Shortcut { sequence: "M"; enabled: !win.typing; onActivated: win.cycleMode() }
    Shortcut { sequence: "T"; enabled: !win.typing && backend.supportsRgb; onActivated: backend.toggleMatchTheme() }
    Shortcut { sequence: "S"; enabled: !win.typing; onActivated: savePresetDialog.open() }
    Shortcut { sequence: "R"; enabled: !win.typing; onActivated: backend.refresh() }
    Shortcut { sequence: "1"; enabled: !win.typing; onActivated: backend.applyPreset(0) }
    Shortcut { sequence: "2"; enabled: !win.typing; onActivated: backend.applyPreset(1) }
    Shortcut { sequence: "3"; enabled: !win.typing; onActivated: backend.applyPreset(2) }
    Shortcut { sequence: "4"; enabled: !win.typing; onActivated: backend.applyPreset(3) }
    Shortcut { sequence: "5"; enabled: !win.typing; onActivated: backend.applyPreset(4) }
    Shortcut { sequence: "6"; enabled: !win.typing; onActivated: backend.applyPreset(5) }
    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: Qt.quit() }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 20
            spacing: 14

            // Header bar: title, device status, theme sync, and master power toggle.
            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2

                    Label {
                        text: "Keyglow"
                        font.pixelSize: 22
                        font.bold: true
                        horizontalAlignment: Text.AlignLeft
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }

                    Label {
                        objectName: "deviceSubtitle"
                        text: backend.available
                              ? (backend.zoneCount > 1
                                 ? qsTr("%1 (%Ln zones)", "", backend.zoneCount).arg(backend.deviceName)
                                 : backend.deviceName)
                              : qsTr("No keyboard backlight detected")
                        font.pixelSize: 12
                        horizontalAlignment: Text.AlignLeft
                        color: win.subtleTextColor
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                }

                Button {
                    id: matchThemeButton
                    objectName: "matchThemeButton"
                    visible: backend.supportsRgb
                    checkable: true
                    checked: backend.matchTheme
                    highlighted: backend.matchTheme
                    Material.roundedScale: theme.radius
                    focusPolicy: Qt.NoFocus
                    onClicked: backend.toggleMatchTheme()
                    contentItem: RowLayout {
                        spacing: 8
                        Rectangle {
                            Layout.preferredWidth: 10
                            Layout.preferredHeight: 10
                            radius: 5
                            color: theme.accent
                            border.width: 1
                            border.color: backend.matchTheme ? theme.accentForeground : win.borderColor
                        }
                        Label {
                            text: qsTr("Match Theme")
                            font: matchThemeButton.font
                            color: backend.matchTheme ? theme.accentForeground : theme.foreground
                        }
                    }
                }

                Button {
                    id: powerButton
                    objectName: "powerButton"
                    text: backend.powerOn ? qsTr("On") : qsTr("Off")
                    highlighted: backend.powerOn
                    Material.roundedScale: theme.radius
                    focusPolicy: Qt.NoFocus
                    onClicked: backend.togglePower()
                    contentItem: Label {
                        text: powerButton.text
                        font: powerButton.font
                        color: backend.powerOn ? theme.accentForeground : theme.foreground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }

            // Actionable hardware or permission warning when sysfs cannot be written.
            Rectangle {
                id: statusBanner
                objectName: "statusBanner"
                visible: backend.statusCode !== "ok"
                Layout.fillWidth: true
                implicitHeight: bannerRow.implicitHeight + 20
                radius: theme.radius
                color: Qt.rgba(
                    (theme.colors.red || "#f38ba8").r,
                    (theme.colors.red || "#f38ba8").g,
                    (theme.colors.red || "#f38ba8").b,
                    0.16)
                border.width: 1
                border.color: theme.colors.red || "#f38ba8"

                RowLayout {
                    id: bannerRow
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 12

                    Label {
                        objectName: "statusBannerLabel"
                        Layout.fillWidth: true
                        text: win.statusBannerText()
                        wrapMode: Text.Wrap
                        font.pixelSize: 13
                    }

                    Button {
                        text: qsTr("Refresh")
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        onClicked: backend.refresh()
                    }
                }
            }

            // Main two-column workspace: preview/modes/brightness/presets on the left,
            // interactive color controls on the right.
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 16

                // Left column
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredWidth: 1
                    spacing: 12

                    // Stylized keyboard live preview.
                    KeyboardPreview {
                        id: preview
                        objectName: "keyboardPreview"
                        Layout.fillWidth: true
                        Layout.preferredHeight: 152
                        ledColor: backend.previewColor
                        brightnessFraction: backend.previewBrightness / 100.0
                        zoneColors: backend.zoneColors
                        selectedZone: backend.selectedZone
                        multiZone: backend.zoneCount > 1 && !backend.linkZones && backend.effectMode === "static"
                        cornerRadius: theme.radius
                        surfaceColor: theme.light ? "#232530" : (theme.colors.darker_background || "#111118")
                        frameBorderColor: win.borderColor
                    }

                    // Multi-zone selector (only shown on keyboards with multiple zones).
                    RowLayout {
                        visible: backend.zoneCount > 1
                        Layout.fillWidth: true
                        spacing: 8

                        CheckBox {
                            text: qsTr("Link all zones")
                            checked: backend.linkZones
                            focusPolicy: Qt.NoFocus
                            onToggled: backend.linkZones = checked
                        }

                        Item { Layout.fillWidth: true }

                        Repeater {
                            model: backend.linkZones ? 0 : backend.zoneCount
                            delegate: Button {
                                id: zoneButton
                                required property int index
                                text: qsTr("Zone %1").arg(index + 1)
                                highlighted: backend.selectedZone === index
                                Material.roundedScale: theme.radius
                                focusPolicy: Qt.NoFocus
                                onClicked: backend.selectedZone = index
                                contentItem: Label {
                                    text: zoneButton.text
                                    color: backend.selectedZone === index ? theme.accentForeground : theme.foreground
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }
                        }
                    }

                    // Lighting mode card.
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: modeCol.implicitHeight + 24
                        radius: theme.radius
                        color: win.panelColor
                        border.width: 1
                        border.color: win.borderColor

                        ColumnLayout {
                            id: modeCol
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 8

                            RowLayout {
                                Layout.fillWidth: true

                                Label {
                                    text: qsTr("Mode")
                                    font.bold: true
                                    Layout.fillWidth: true
                                }

                                Label {
                                    objectName: "modeHint"
                                    visible: backend.effectMode === "typing"
                                    text: qsTr("Laptop keys only")
                                    font.pixelSize: 12
                                    color: theme.accent
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6

                                Repeater {
                                    model: win.lightingModes
                                    delegate: Button {
                                        id: modeBtn
                                        required property var modelData
                                        objectName: "mode_" + modelData.id
                                        readonly property bool active: backend.effectMode === modelData.id
                                        Layout.fillWidth: true
                                        implicitHeight: 32
                                        flat: !active
                                        highlighted: active
                                        Material.roundedScale: theme.radius
                                        focusPolicy: Qt.NoFocus
                                        onClicked: backend.setEffectMode(modelData.id)
                                        contentItem: Label {
                                            text: modeBtn.modelData.label
                                            font.pixelSize: 12
                                            elide: Text.ElideRight
                                            color: modeBtn.active ? theme.accentForeground : theme.foreground
                                            horizontalAlignment: Text.AlignHCenter
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                    }
                                }
                            }

                            // Speed control for animated modes.
                            RowLayout {
                                visible: backend.effectMode === "breathe"
                                         || backend.effectMode === "gradient"
                                         || backend.effectMode === "fireplace"
                                Layout.fillWidth: true
                                spacing: 8

                                Label {
                                    text: qsTr("Speed")
                                    font.pixelSize: 12
                                    color: win.subtleTextColor
                                }

                                Slider {
                                    Layout.fillWidth: true
                                    implicitHeight: 26
                                    from: 1
                                    to: 100
                                    stepSize: 1
                                    value: backend.effectSpeed
                                    focusPolicy: Qt.NoFocus
                                    onMoved: backend.setEffectSpeed(Math.round(value))
                                }

                                Label {
                                    Layout.preferredWidth: 36
                                    horizontalAlignment: Text.AlignRight
                                    text: win.formatPercent(backend.effectSpeed)
                                    font.pixelSize: 12
                                    color: win.subtleTextColor
                                }
                            }

                            // Idle fade timeout for Laptop Typing Only mode.
                            RowLayout {
                                visible: backend.effectMode === "typing"
                                Layout.fillWidth: true
                                spacing: 8

                                Label {
                                    text: qsTr("Auto-off")
                                    font.pixelSize: 12
                                    color: win.subtleTextColor
                                }

                                Slider {
                                    Layout.fillWidth: true
                                    implicitHeight: 26
                                    from: 2
                                    to: 60
                                    stepSize: 1
                                    value: backend.typingTimeout
                                    focusPolicy: Qt.NoFocus
                                    onMoved: backend.setTypingTimeout(Math.round(value))
                                }

                                Label {
                                    Layout.preferredWidth: 38
                                    horizontalAlignment: Text.AlignRight
                                    text: win.formatSeconds(backend.typingTimeout)
                                    font.pixelSize: 12
                                    color: win.subtleTextColor
                                }
                            }
                        }
                    }

                    // Brightness control card.
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: brightnessCol.implicitHeight + 22
                        radius: theme.radius
                        color: win.panelColor
                        border.width: 1
                        border.color: win.borderColor

                        ColumnLayout {
                            id: brightnessCol
                            anchors.fill: parent
                            anchors.margins: 11
                            spacing: 4

                            RowLayout {
                                Layout.fillWidth: true

                                Label {
                                    text: qsTr("Brightness")
                                    font.bold: true
                                    Layout.fillWidth: true
                                }

                                Label {
                                    objectName: "brightnessValue"
                                    text: win.formatPercent(backend.brightness)
                                    font.bold: true
                                    color: theme.accent
                                }
                            }

                            Slider {
                                id: brightnessSlider
                                objectName: "brightnessSlider"
                                Layout.fillWidth: true
                                from: 0
                                to: 100
                                stepSize: 1
                                value: backend.brightness
                                focusPolicy: Qt.NoFocus
                                onMoved: backend.setBrightness(Math.round(value))
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6

                                Repeater {
                                    model: [0, 25, 50, 75, 100]
                                    delegate: Button {
                                        required property int modelData
                                        Layout.fillWidth: true
                                        implicitHeight: 28
                                        flat: backend.brightness !== modelData
                                        highlighted: backend.brightness === modelData
                                        Material.roundedScale: theme.radius
                                        focusPolicy: Qt.NoFocus
                                        onClicked: backend.setBrightness(modelData)
                                        contentItem: Label {
                                            text: win.formatPercent(modelData)
                                            font.pixelSize: 12
                                            color: backend.brightness === modelData
                                                   ? theme.accentForeground
                                                   : win.subtleTextColor
                                            horizontalAlignment: Text.AlignHCenter
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Presets card.
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        radius: theme.radius
                        color: win.panelColor
                        border.width: 1
                        border.color: win.borderColor

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 8

                            RowLayout {
                                Layout.fillWidth: true

                                Label {
                                    text: qsTr("Presets")
                                    font.bold: true
                                    Layout.fillWidth: true
                                }

                                Button {
                                    objectName: "savePresetButton"
                                    text: qsTr("Save current")
                                    flat: true
                                    implicitHeight: 30
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: savePresetDialog.open()
                                }
                            }

                            Label {
                                visible: backend.presets.length === 0
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                                text: qsTr("Press S to save a preset")
                                color: win.subtleTextColor
                            }

                            Flickable {
                                visible: backend.presets.length > 0
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                contentWidth: width
                                contentHeight: presetGrid.implicitHeight
                                clip: true

                                GridLayout {
                                    id: presetGrid
                                    width: parent.width
                                    columns: 2
                                    columnSpacing: 8
                                    rowSpacing: 8

                                    Repeater {
                                        model: backend.presets
                                        delegate: Rectangle {
                                            id: presetTile
                                            required property var modelData
                                            required property int index
                                            readonly property bool active: backend.activePresetId === modelData.id

                                            Layout.fillWidth: true
                                            implicitHeight: 38
                                            radius: Math.min(4, theme.radius)
                                            color: active ? theme.colors.selection : theme.background
                                            border.width: 1
                                            border.color: active ? theme.accent : win.borderColor

                                            MouseArea {
                                                anchors.fill: parent
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: backend.applyPreset(presetTile.index)
                                            }

                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 10
                                                anchors.rightMargin: 6
                                                spacing: 8

                                                Rectangle {
                                                    Layout.preferredWidth: 14
                                                    Layout.preferredHeight: 14
                                                    radius: 7
                                                    color: presetTile.modelData.color
                                                    border.width: 1
                                                    border.color: win.borderColor
                                                }

                                                Label {
                                                    text: presetTile.modelData.name
                                                    elide: Text.ElideRight
                                                    Layout.fillWidth: true
                                                    font.pixelSize: 13
                                                }

                                                Label {
                                                    text: win.formatPercent(presetTile.modelData.brightness)
                                                    font.pixelSize: 11
                                                    color: win.subtleTextColor
                                                }

                                                ToolButton {
                                                    implicitWidth: 26
                                                    implicitHeight: 26
                                                    text: "×"
                                                    focusPolicy: Qt.NoFocus
                                                    onClicked: backend.removePreset(presetTile.modelData.id)
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // Right column: RGB color controls.
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredWidth: 1
                    radius: theme.radius
                    color: win.panelColor
                    border.width: 1
                    border.color: win.borderColor

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 14
                        spacing: 12

                        RowLayout {
                            Layout.fillWidth: true

                            Label {
                                text: qsTr("Color")
                                font.bold: true
                                Layout.fillWidth: true
                            }

                            Rectangle {
                                Layout.preferredWidth: 18
                                Layout.preferredHeight: 18
                                radius: Math.min(4, theme.radius)
                                color: backend.previewColor
                                border.width: 1
                                border.color: win.borderColor
                            }

                            Label {
                                objectName: "hexDisplay"
                                text: backend.hexColor
                                font.family: "monospace"
                                font.pixelSize: 13
                                color: win.subtleTextColor
                            }
                        }

                        Label {
                            visible: !backend.supportsRgb
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            wrapMode: Text.Wrap
                            text: qsTr("This keyboard backlight has a fixed color. Use the brightness controls on the left.")
                            color: win.subtleTextColor
                        }

                        ColorPad {
                            id: colorPad
                            visible: backend.supportsRgb
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            hue: backend.hue
                            saturation: backend.saturation
                            value: backend.value
                            currentColor: backend.color
                            cornerRadius: theme.radius
                            borderColor: win.borderColor
                            onHsvPicked: function(h, s, v) { backend.setHsv(h, s, v) }
                        }

                        // Quick color swatches.
                        RowLayout {
                            visible: backend.supportsRgb
                            Layout.fillWidth: true
                            spacing: 8

                            Repeater {
                                model: win.quickSwatches
                                delegate: Item {
                                    required property var modelData
                                    Layout.fillWidth: true
                                    implicitHeight: 28

                                    Rectangle {
                                        anchors.centerIn: parent
                                        width: 24
                                        height: 24
                                        radius: 12
                                        color: modelData.hex
                                        border.width: backend.hexColor === modelData.hex ? 3 : 1
                                        border.color: backend.hexColor === modelData.hex
                                                      ? theme.accent
                                                      : win.borderColor

                                        MouseArea {
                                            anchors.fill: parent
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: backend.setHexColor(modelData.hex)
                                        }
                                    }
                                }
                            }
                        }

                        // Hex entry and fine RGB sliders.
                        RowLayout {
                            visible: backend.supportsRgb
                            Layout.fillWidth: true
                            spacing: 10

                            TextField {
                                id: hexField
                                objectName: "hexField"
                                Layout.preferredWidth: 124
                                Material.background: win.panelColor
                                placeholderText: qsTr("Hex")
                                text: backend.hexColor
                                font.family: "monospace"
                                maximumLength: 7
                                selectByMouse: true
                                onAccepted: {
                                    if (backend.setHexColor(text)) {
                                        focus = false
                                    } else {
                                        text = backend.hexColor
                                    }
                                }
                                onActiveFocusChanged: {
                                    if (!activeFocus)
                                        text = backend.hexColor
                                }
                                Connections {
                                    target: backend
                                    function onStateChanged() {
                                        if (!hexField.activeFocus)
                                            hexField.text = backend.hexColor
                                    }
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                Repeater {
                                    model: [
                                        { label: "R", channel: 0, val: backend.red, tint: "#FF5555" },
                                        { label: "G", channel: 1, val: backend.green, tint: "#50FA7B" },
                                        { label: "B", channel: 2, val: backend.blue, tint: "#6699FF" }
                                    ]
                                    delegate: RowLayout {
                                        required property var modelData
                                        Layout.fillWidth: true
                                        spacing: 6

                                        Label {
                                            Layout.preferredWidth: 14
                                            text: modelData.label
                                            font.pixelSize: 12
                                            font.bold: true
                                            color: modelData.tint
                                        }

                                        Slider {
                                            Layout.fillWidth: true
                                            implicitHeight: 24
                                            from: 0
                                            to: 255
                                            stepSize: 1
                                            value: modelData.val
                                            focusPolicy: Qt.NoFocus
                                            onMoved: {
                                                var r = modelData.channel === 0 ? Math.round(value) : backend.red
                                                var g = modelData.channel === 1 ? Math.round(value) : backend.green
                                                var b = modelData.channel === 2 ? Math.round(value) : backend.blue
                                                backend.setRgb(r, g, b)
                                            }
                                        }

                                        Label {
                                            Layout.preferredWidth: 28
                                            horizontalAlignment: Text.AlignRight
                                            text: String(modelData.val)
                                            font.family: "monospace"
                                            font.pixelSize: 11
                                            color: win.subtleTextColor
                                        }
                                    }
                                }
                            }
                        }

                        // Hardware animation modes (shown only on 3-zone Clevo models that expose kbd_backlight_mode).
                        RowLayout {
                            visible: backend.supportsModes
                            Layout.fillWidth: true
                            spacing: 8

                            Label {
                                text: qsTr("Hardware effect")
                                font.bold: true
                            }

                            ComboBox {
                                Layout.fillWidth: true
                                focusPolicy: Qt.NoFocus
                                model: [
                                    qsTr("Static"),
                                    qsTr("Breathe"),
                                    qsTr("Cycle"),
                                    qsTr("Dance"),
                                    qsTr("Flash"),
                                    qsTr("Random"),
                                    qsTr("Tempo"),
                                    qsTr("Wave")
                                ]
                                currentIndex: backend.hardwareMode
                                onActivated: function(idx) { backend.setHardwareMode(idx) }
                            }
                        }
                    }
                }
            }
        }
    }

    // Save preset dialog.
    Dialog {
        id: savePresetDialog
        objectName: "savePresetDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Save preset")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: win.borderColor
            radius: theme.radius
        }
        standardButtons: Dialog.Save | Dialog.Cancel
        onOpened: {
            presetNameField.text = ""
            presetNameField.forceActiveFocus()
        }
        onAccepted: {
            if (presetNameField.text.trim() !== "")
                backend.savePreset(presetNameField.text)
        }

        ColumnLayout {
            implicitWidth: 300
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            TextField {
                id: presetNameField
                objectName: "presetNameField"
                implicitWidth: 280
                Layout.fillWidth: true
                placeholderText: qsTr("Preset name")
                onAccepted: savePresetDialog.accept()
            }
        }
    }

    // Keyboard shortcuts overlay.
    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: win.borderColor
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Shortcuts")
                font.pixelSize: 16
                font.bold: true
                Layout.bottomMargin: 4
            }

            Repeater {
                model: [
                    { keys: "Space", action: qsTr("Toggle keyboard backlight") },
                    { keys: "← / →", action: qsTr("Decrease or increase brightness") },
                    { keys: "M", action: qsTr("Cycle lighting mode") },
                    { keys: "T", action: qsTr("Match Omarchy theme accent") },
                    { keys: "1–6", action: qsTr("Apply saved preset") },
                    { keys: "S", action: qsTr("Save current settings as preset") },
                    { keys: "R", action: qsTr("Refresh hardware state") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 72
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
