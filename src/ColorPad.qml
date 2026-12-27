import QtQuick
import QtQuick.Layouts

ColumnLayout {
    id: root
    property real hue: 0.6
    property real saturation: 0.5
    property real value: 1.0
    property color currentColor: Qt.hsva(hue, saturation, value, 1)
    property int cornerRadius: 0
    property color borderColor: "#444444"
    signal hsvPicked(real h, real s, real v)

    spacing: 12

    // Color axes stay left-to-right on purpose so explicit x coordinates match
    // the visual saturation and hue gradients regardless of UI mirroring.
    Item {
        id: svCanvas
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 150
        LayoutMirroring.enabled: false
        LayoutMirroring.childrenInherit: true

        Rectangle {
            anchors.fill: parent
            radius: root.cornerRadius
            color: Qt.hsva(root.hue >= 1.0 ? 0.0 : root.hue, 1.0, 1.0, 1.0)
            border.width: 1
            border.color: root.borderColor
            clip: true

            // White-to-transparent horizontal saturation wash.
            Rectangle {
                anchors.fill: parent
                anchors.margins: 1
                radius: Math.max(0, root.cornerRadius - 1)
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0.0; color: "#FFFFFFFF" }
                    GradientStop { position: 1.0; color: "#00FFFFFF" }
                }
            }

            // Transparent-to-black vertical value wash.
            Rectangle {
                anchors.fill: parent
                anchors.margins: 1
                radius: Math.max(0, root.cornerRadius - 1)
                gradient: Gradient {
                    orientation: Gradient.Vertical
                    GradientStop { position: 0.0; color: "#00000000" }
                    GradientStop { position: 1.0; color: "#FF000000" }
                }
            }

            MouseArea {
                anchors.fill: parent
                preventStealing: true
                cursorShape: Qt.CrossCursor
                function pick(mx, my) {
                    var s = Math.max(0.0, Math.min(1.0, mx / Math.max(1, width)))
                    var v = 1.0 - Math.max(0.0, Math.min(1.0, my / Math.max(1, height)))
                    root.hsvPicked(root.hue, s, v)
                }
                onPressed: function(mouse) { pick(mouse.x, mouse.y) }
                onPositionChanged: function(mouse) {
                    if (pressed)
                        pick(mouse.x, mouse.y)
                }
            }
        }

        // Reticle sits outside the clipped gradient so corners never slice it.
        Rectangle {
            width: 14
            height: 14
            radius: 7
            x: Math.max(0, Math.min(svCanvas.width, root.saturation * svCanvas.width)) - width / 2
            y: Math.max(0, Math.min(svCanvas.height, (1.0 - root.value) * svCanvas.height)) - height / 2
            color: root.currentColor
            border.width: 2
            border.color: root.value > 0.55 && root.saturation < 0.35 ? "#181818" : "#FFFFFF"
        }
    }

    // Full-spectrum hue bar.
    Item {
        id: hueBar
        Layout.fillWidth: true
        Layout.preferredHeight: 22
        LayoutMirroring.enabled: false
        LayoutMirroring.childrenInherit: true

        Rectangle {
            anchors.fill: parent
            radius: Math.min(4, root.cornerRadius)
            border.width: 1
            border.color: root.borderColor
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0.000; color: "#FF0000" }
                GradientStop { position: 0.167; color: "#FFFF00" }
                GradientStop { position: 0.333; color: "#00FF00" }
                GradientStop { position: 0.500; color: "#00FFFF" }
                GradientStop { position: 0.667; color: "#0000FF" }
                GradientStop { position: 0.833; color: "#FF00FF" }
                GradientStop { position: 1.000; color: "#FF0000" }
            }

            Rectangle {
                width: 8
                height: parent.height + 4
                y: -2
                x: Math.max(0, Math.min(parent.width, root.hue * parent.width)) - width / 2
                radius: Math.min(3, root.cornerRadius)
                color: Qt.hsva(root.hue >= 1.0 ? 0.0 : root.hue, 1.0, 1.0, 1.0)
                border.width: 2
                border.color: "#FFFFFF"
            }

            MouseArea {
                anchors.fill: parent
                preventStealing: true
                cursorShape: Qt.PointingHandCursor
                function pickHue(mx) {
                    var h = Math.max(0.0, Math.min(0.9999, mx / Math.max(1, width)))
                    root.hsvPicked(h, root.saturation, root.value)
                }
                onPressed: function(mouse) { pickHue(mouse.x) }
                onPositionChanged: function(mouse) {
                    if (pressed)
                        pickHue(mouse.x)
                }
            }
        }
    }
}
