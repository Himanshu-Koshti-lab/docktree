import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// The frame every dialog shares.
Popup {
    anchors.centerIn: Overlay.overlay
    modal: true
    focus: true
    padding: 24
    Material.roundedScale: theme.radius
    // Material dims a dark window with white.
    Overlay.modal: Rectangle { color: Qt.alpha("black", theme.light ? 0.3 : 0.55) }
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection || Qt.alpha(theme.foreground, 0.25)
        radius: theme.radius
    }
}
