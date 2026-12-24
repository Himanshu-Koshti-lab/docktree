import QtQuick

// One tile: a group's band with its name above what's inside it, or a leaf.
Rectangle {
    id: tile
    required property var modelData
    required property var app
    required property bool hovered
    readonly property bool selected: backend.selectedId === modelData.id
    readonly property color hue: modelData.marked ? app.bad : app.hue(modelData)
    readonly property bool outer: modelData.level === 0
    readonly property bool roomy: width > 44 && height > 20

    // Positions are worked out left to right; a right-to-left window mirrors them.
    x: app.rightToLeft ? parent.width - modelData.x - modelData.width : modelData.x
    y: modelData.y
    width: modelData.width
    height: modelData.height
    opacity: modelData.match ? 1 : 0.15
    clip: true
    radius: Math.min(4, theme.radius)
    color: Qt.tint(theme.background, Qt.alpha(hue, (modelData.marked ? 0.45 : 0.27) + modelData.level * 0.07 + (hovered ? 0.1 : 0)))

    // A outer-level tile carries a strip of its color.
    Rectangle {
        visible: tile.outer
        width: parent.width
        height: 3
        color: tile.hue
    }

    // The hatch says this space can be had back.
    Canvas {
        anchors.fill: parent
        visible: tile.modelData.reclaimable && !tile.modelData.opens && !tile.modelData.marked
        property color line: Qt.alpha(tile.hue, 0.28)
        onLineChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.strokeStyle = line
            ctx.beginPath()
            for (let x = -height; x < width; x += 9) {
                ctx.moveTo(x, height)
                ctx.lineTo(x + height, 0)
            }
            ctx.stroke()
        }
    }

    // A group, or a tile too low for two lines, has name and value side by side.
    readonly property bool sideBySide: modelData.opens || height < 44
    PlainLabel {
        id: name
        visible: tile.roomy
        anchors.left: parent.left
        anchors.leftMargin: 7
        y: tile.outer ? 8 : 3
        width: Math.min(implicitWidth, parent.width - 14 - (tile.sideBySide && value.visible ? value.implicitWidth + 8 : 0))
        text: (tile.modelData.state === "problem" ? "⚠ " : "") + tile.app.nodeName(tile.modelData)
        color: tile.modelData.state === "problem" ? tile.app.bad : theme.foreground
        font.pixelSize: 13
        font.weight: tile.modelData.opens ? Font.DemiBold : Font.Medium
    }
    PlainLabel {
        id: value
        visible: tile.roomy && (!tile.sideBySide || tile.width > implicitWidth + 70)
        anchors.left: tile.sideBySide ? undefined : parent.left
        anchors.right: tile.sideBySide ? parent.right : undefined
        anchors.leftMargin: 7
        anchors.rightMargin: 7
        width: Math.min(implicitWidth, tile.width - 12)
        y: tile.sideBySide ? name.y : name.y + name.height + 1
        // A forwarded pod says on which port, instead of its size where
        // there is no room for both.
        readonly property string size: tile.app.amount(tile.modelData.value)
        readonly property string ports: tile.modelData.locals.map(p => ":" + p).join(" ")
        text: ports === "" ? size : tile.width < 230 ? ports : qsTr("%1 · %2").arg(size).arg(ports)
        color: Qt.alpha(theme.foreground, 0.7)
        font.pixelSize: 12
    }

    Rectangle {
        anchors.fill: parent
        color: "transparent"
        radius: parent.radius
        border.width: tile.selected ? 2 : tile.modelData.state === "problem" && !tile.modelData.opens ? 1 : 0
        border.color: tile.selected ? theme.foreground : tile.app.bad
    }
}
