import QtQuick
import QtQuick.Layouts

Rectangle {
    id: deck
    property color ledColor: "#FFFFFF"
    property real brightnessFraction: 0.5
    property var zoneColors: []
    property int selectedZone: 0
    property bool multiZone: false
    property int cornerRadius: 0
    property color surfaceColor: "#14141c"
    property color frameBorderColor: "#353543"

    readonly property real glowStrength: Math.max(0.0, Math.min(1.0, brightnessFraction))

    // Returns the LED color for a key at normalized horizontal position [0..1].
    function colorAt(xFrac) {
        if (!multiZone || !zoneColors || zoneColors.length < 2)
            return ledColor
        var idx = Math.min(zoneColors.length - 1, Math.max(0, Math.floor(xFrac * zoneColors.length)))
        return zoneColors[idx]
    }

    color: surfaceColor
    radius: cornerRadius
    border.width: 1
    border.color: frameBorderColor
    clip: true

    // Keyboard layouts are physical left-to-right hardware.
    LayoutMirroring.enabled: false
    LayoutMirroring.childrenInherit: true

    // Soft underglow diffused behind the keycap bed.
    Rectangle {
        anchors.fill: parent
        anchors.margins: 6
        radius: Math.max(0, deck.cornerRadius - 2)
        color: deck.ledColor
        opacity: deck.glowStrength * 0.22
        Behavior on opacity { NumberAnimation { duration: 90 } }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 5

        Repeater {
            model: [
                // Function row
                [1.1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1.2],
                // Number row
                [1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1.8],
                // Top alpha row
                [1.4, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1.4],
                // Home row
                [1.7, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2.1],
                // Bottom alpha row
                [2.2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2.6],
                // Spacebar row
                [1.3, 1.2, 1.2, 5.8, 1.2, 1.2, 1, 1, 1]
            ]

            delegate: RowLayout {
                id: keyRow
                required property var modelData
                required property int index
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 4

                Repeater {
                    model: keyRow.modelData
                    delegate: Rectangle {
                        required property real modelData
                        required property int index
                        readonly property real xFrac: (index + 0.5) / Math.max(1, keyRow.modelData.length)
                        readonly property color keyGlow: deck.colorAt(xFrac)

                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredWidth: modelData * 18
                        radius: Math.min(3, Math.max(1, deck.cornerRadius / 2))
                        color: Qt.rgba(0.11, 0.11, 0.14, 0.94)
                        border.width: 1
                        border.color: deck.glowStrength > 0.01
                            ? Qt.rgba(keyGlow.r, keyGlow.g, keyGlow.b, 0.22 + deck.glowStrength * 0.78)
                            : Qt.rgba(1, 1, 1, 0.08)

                        // Keycap legend bar glowing with the chosen LED color.
                        Rectangle {
                            anchors.centerIn: parent
                            width: Math.min(parent.width * 0.42, 16)
                            height: 2
                            radius: 1
                            color: deck.glowStrength > 0.01
                                ? Qt.rgba(keyGlow.r, keyGlow.g, keyGlow.b, 0.25 + deck.glowStrength * 0.75)
                                : Qt.rgba(1, 1, 1, 0.12)
                        }
                    }
                }
            }
        }
    }
}
