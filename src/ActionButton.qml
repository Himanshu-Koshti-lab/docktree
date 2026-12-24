import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A button in the theme's colors; `danger` for the one that removes.
Button {
    id: control
    property bool danger: false
    readonly property color fill: danger ? (theme.colors.red || "#e06c75") : theme.accent
    focusPolicy: Qt.NoFocus
    topInset: 0
    bottomInset: 0
    implicitHeight: 34
    leftPadding: 14
    rightPadding: 14
    background: Rectangle {
        radius: theme.radius
        color: control.highlighted ? (control.down ? Qt.darker(control.fill, 1.15) : control.fill)
                                   : Qt.alpha(theme.foreground, control.down ? 0.16 : control.hovered ? 0.1 : 0.05)
        border.color: control.highlighted ? "transparent" : Qt.alpha(theme.foreground, 0.2)
        opacity: control.enabled ? 1 : 0.4
    }
    contentItem: PlainLabel {
        text: control.text
        opacity: control.enabled ? 1 : 0.5
        color: !control.highlighted ? theme.foreground
            : control.fill.hslLightness > 0.55 ? "black" : "white"
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
}
