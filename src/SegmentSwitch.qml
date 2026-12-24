import QtQuick
import QtQuick.Layouts

// A row of choices with one picked.
Rectangle {
    id: control
    required property var options // [{ value, text }]
    required property string value
    signal picked(string value)

    implicitWidth: row.implicitWidth + 6
    implicitHeight: 34
    color: "transparent"
    border.color: theme.colors.selection || Qt.alpha(theme.foreground, 0.25)
    radius: theme.radius

    RowLayout {
        id: row
        anchors.centerIn: parent
        spacing: 0
        Repeater {
            model: control.options
            delegate: Rectangle {
                id: segment
                required property var modelData
                readonly property bool current: modelData.value === control.value
                objectName: "pick-" + modelData.value
                Layout.preferredWidth: caption.implicitWidth + 24
                Layout.preferredHeight: 28
                radius: Math.min(4, theme.radius)
                color: current ? theme.accent : hover.hovered ? Qt.alpha(theme.foreground, 0.08) : "transparent"
                PlainLabel {
                    id: caption
                    anchors.centerIn: parent
                    text: segment.modelData.text
                    color: segment.current ? theme.accentForeground : theme.foreground
                }
                HoverHandler { id: hover }
                TapHandler { onTapped: control.picked(segment.modelData.value) }
            }
        }
    }
}
