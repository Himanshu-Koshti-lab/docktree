import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1180
    height: 780
    minimumWidth: 820
    minimumHeight: 560
    visible: true
    title: "Docktree"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    // The theme's own muted color is often too faint for text.
    readonly property color muted: Qt.alpha(theme.foreground, 0.62)
    readonly property color bad: theme.colors.red || "#e06c75"
    readonly property color good: theme.colors.green || "#98c379"
    readonly property color warn: theme.light ? (theme.colors.orange || "#b45309") : (theme.colors.yellow || "#e5c07b")
    readonly property var palette8: [theme.colors.blue, theme.colors.green, theme.colors.magenta, theme.colors.cyan,
                                     theme.colors.yellow, theme.colors.brown, theme.colors.orange]
    readonly property bool modal: help.visible || reviewDialog.visible || stopDialog.visible || forwardDialog.visible
    readonly property bool typing: filterField.activeFocus
    readonly property bool keys: !modal && !typing

    // What S would do to the selection.
    readonly property var power: backend.selected.id !== undefined ? backend.power(backend.selectedId) : ({ names: [], stops: false })
    readonly property var powerNames: power.names
    readonly property bool powerStops: power.stops

    Binding { target: backend; property: "live"; value: win.active }

    function hue(tile) { return palette8[tile.hue % palette8.length] || theme.accent }

    function number(value, decimals) { return value.toLocaleString(Qt.locale(translator.language), "f", decimals) }
    function bytes(value) {
        const units = ["B", "KiB", "MiB", "GiB", "TiB"]
        let i = 0
        while (value >= 1024 && i < units.length - 1) { value /= 1024; ++i }
        return qsTr("%1 %2").arg(number(value, i > 2 || (i > 0 && value < 10) ? 1 : 0)).arg(units[i])
    }
    function percent(value) { return qsTr("%1%").arg(number(value, 1)) }
    function amount(value) { return backend.metric === "cpu" ? percent(value || 0) : bytes(value || 0) }

    // Names come from Docker and the cluster; only the groups Docktree makes
    // itself are worded here.
    function nodeName(node) {
        if (node.kind === "group" && node.type === "none") return qsTr("Standalone")
        if (node.kind === "shared") return qsTr("Shared layers")
        if (node.kind === "cache") return qsTr("Build cache")
        if (node.kind === "section")
            return node.name === "containers" ? qsTr("Container layers") : node.name === "images" ? qsTr("Images") : qsTr("Volumes")
        return node.name || ""
    }
    function kindName(node) {
        switch (node.kind) {
        case "group": return node.type === "namespace" ? qsTr("Namespace") : node.type === "kind" ? qsTr("kind cluster")
            : node.type === "compose" ? qsTr("Compose project") : qsTr("Containers outside any project")
        case "container": return node.keep === "kind-node" ? qsTr("kind cluster node") : qsTr("Container")
        case "pod": return qsTr("Pod")
        case "part": return qsTr("Container in a pod")
        case "image": return qsTr("Image")
        case "shared": return qsTr("Layers that several images use")
        case "volume": return qsTr("Volume")
        case "cache": return qsTr("Layers kept from builds")
        default: return qsTr("Docker storage")
        }
    }
    function reason(node) {
        if (node.kind === "cache") return qsTr("Layers kept from builds")
        if (node.kind === "image") return qsTr("Image no container uses")
        if (node.kind === "volume") return qsTr("Volume no container uses")
        return node.status || ""
    }
    function canMark(node) { return !backend.readOnly && !backend.lookOnly && (node.markable === true || node.kind === "part" || node.kind === "group" || node.kind === "section") }

    // The side panel's rows, as label and value in turn.
    function facts(node) {
        const rows = []
        function add(label, text, bad) {
            if (text === "" || text === undefined) return
            rows.push({ text: label }, { text: text, value: true, bad: bad === true })
        }
        if (node.id === undefined) {
            const t = backend.totals
            add(backend.scope === "pods" ? qsTr("Pods") : qsTr("Containers"), qsTr("%1 of %2 up").arg(number(t.up, 0)).arg(number(t.count, 0)))
            if (t.problems > 0) add(qsTr("In trouble"), number(t.problems, 0), true)
            return rows
        }
        add(qsTr("Kind"), kindName(node))
        add(qsTr("Status"), node.status, node.state === "problem")
        const pod = node.kind === "pod" || node.kind === "part"
        if (backend.metric !== "memory" && node.memory > 0) add(qsTr("Memory"), bytes(node.memory))
        if (backend.metric !== "cpu" && node.cpu > 0) add(qsTr("CPU"), percent(node.cpu))
        if (backend.metric !== "disk" && pod && node.disk > 0) add(qsTr("Disk"), bytes(node.disk))
        if (node.kind === "pod") {
            add(qsTr("Ready"), qsTr("%1 of %2").arg(number(node.ready, 0)).arg(number(node.containers, 0)))
            if (node.restarts > 0) add(qsTr("Restarts"), number(node.restarts, 0))
            add(qsTr("Started by"), node.owner)
        }
        add(qsTr("Namespace"), pod ? node.namespace : "")
        add(qsTr("Node"), node.node)
        add(qsTr("Image"), node.kind === "container" ? node.image : "")
        add(qsTr("Ports"), node.kind === "container" ? node.ports : "")
        if (node.keep === "read-only") add(qsTr("Access"), qsTr("Info only: kubectl isn't installed"))
        if (backend.lookOnly) add(qsTr("Access"), qsTr("Look only: this Docker is reached over the network"))
        if (node.kind === "image") add(qsTr("With shared layers"), bytes(node.full))
        if (node.kind === "image" || node.kind === "volume")
            add(qsTr("Used by"), node.usedBy || (node.users > 0 ? qsTr("%Ln containers", "", node.users) : qsTr("Nothing")))
        if (node.reclaimable > 0) add(qsTr("Can be freed"), bytes(node.reclaimable))
        if (node.kind === "container" && node.keep === "kind-node") add(qsTr("Remove"), qsTr("With kind delete cluster"))
        if (node.keep === "static-pod") add(qsTr("Remove"), qsTr("Not from here: its node runs it from a file"))
        return rows
    }

    function review() { if (backend.marked.length > 0 && !backend.busy) reviewDialog.open() }
    function togglePower() {
        if (powerNames.length === 0 || backend.busy) return
        if (powerStops) stopDialog.ask(backend.selectedId, powerNames, place(power.target))
        else backend.start(backend.selectedId)
    }
    function markHere() { if (backend.selectedId !== "") backend.toggleMark(backend.selectedId) }
    // The pod of the selection, which may be a container in one.
    function askForward(port) {
        const item = backend.selected
        if (!item.ports || backend.readOnly) return
        const id = item.kind === "part" ? backend.selectedId.split("/").slice(0, 2).join("/") : backend.selectedId
        if (port === undefined) {
            const waiting = item.ports.find(p => p.local === 0)
            port = waiting ? waiting.remote : 0
        }
        forwardDialog.ask(id, item.pod, port)
    }
    // Which Docker or cluster something is in, for a question about it.
    function place(item) {
        return (item.kind === "pod" ? qsTr("Cluster: %1 at %2") : qsTr("Docker: %1 at %2")).arg(item.where || "?").arg(item.address || "?")
    }
    function failureText(failure) {
        switch (failure.code) {
        case "moved": return qsTr("left alone, as Docker or the cluster is another one now. Mark it again to review it.")
        case "replaced": return qsTr("left alone, as it changed since it was marked. Mark it again to review it.")
        case "unknown": return qsTr("left alone, as Docktree couldn't tell exactly which one it is.")
        default: return failure.error
        }
    }
    function errorText() {
        const pods = backend.scope === "pods"
        switch (backend.error) {
        case "missing": return pods ? qsTr("kubectl isn't installed") : qsTr("Docker isn't installed")
        case "context": return qsTr("kubectl has no cluster to talk to")
        case "stats": return qsTr("What some of them use couldn't be read")
        default: return pods ? qsTr("The cluster doesn't answer") : qsTr("Docker doesn't answer")
        }
    }

    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    // Closing rather than quitting lets a removal under way finish first.
    Shortcut { sequence: "Q"; enabled: win.keys; onActivated: win.close() }
    Shortcut { sequence: "Tab"; enabled: win.keys; onActivated: backend.next() }
    Shortcut { sequence: "P"; enabled: win.keys; onActivated: backend.scope = backend.scope === "pods" ? "containers" : "pods" }
    Shortcut { sequence: "1"; enabled: win.keys; onActivated: backend.metric = "memory" }
    Shortcut { sequence: "2"; enabled: win.keys; onActivated: backend.metric = "cpu" }
    Shortcut { sequence: "3"; enabled: win.keys; onActivated: backend.metric = "disk" }
    Shortcut { sequence: "Left"; enabled: win.keys; onActivated: backend.move(win.rightToLeft ? 1 : -1, 0) }
    Shortcut { sequence: "Right"; enabled: win.keys; onActivated: backend.move(win.rightToLeft ? -1 : 1, 0) }
    Shortcut { sequence: "Up"; enabled: win.keys; onActivated: backend.move(0, -1) }
    Shortcut { sequence: "Down"; enabled: win.keys; onActivated: backend.move(0, 1) }
    Shortcut { sequence: "Return"; enabled: win.keys; onActivated: backend.enter(backend.selectedId) }
    Shortcut { sequence: "Backspace"; enabled: win.keys; onActivated: backend.up() }
    Shortcut { sequence: "Escape"; enabled: win.keys; onActivated: backend.filter !== "" ? filterField.clear() : backend.up() }
    Shortcut { sequence: "Space"; enabled: win.keys; onActivated: win.markHere() }
    Shortcut { sequence: "X"; enabled: win.keys; onActivated: win.markHere() }
    Shortcut { sequence: "C"; enabled: win.keys; onActivated: win.review() }
    Shortcut { sequence: "S"; enabled: win.keys; onActivated: win.togglePower() }
    Shortcut { sequence: "L"; enabled: win.keys; onActivated: backend.showLogs(backend.selectedId) }
    Shortcut { sequence: "F"; enabled: win.keys; onActivated: win.askForward() }
    Shortcut { sequence: "R"; enabled: win.keys; onActivated: backend.refresh() }
    Shortcut { sequence: "/"; enabled: win.keys; onActivated: filterField.forceActiveFocus() }

    Item {
        id: content
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            anchors.fill: parent
            spacing: 0

            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.margins: 16
                spacing: 12

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10

                    SegmentSwitch {
                        value: backend.scope
                        options: [{ value: "containers", text: qsTr("Containers") }, { value: "pods", text: qsTr("Pods") }]
                        onPicked: value => backend.scope = value
                    }
                    SegmentSwitch {
                        value: backend.metric
                        options: [{ value: "memory", text: qsTr("Memory") }, { value: "cpu", text: qsTr("CPU") },
                                  { value: "disk", text: qsTr("Disk") }]
                        onPicked: value => backend.metric = value
                    }
                    Item { Layout.fillWidth: true }
                    TextField {
                        id: filterField
                        objectName: "filter"
                        Layout.preferredWidth: 180
                        Layout.preferredHeight: 34
                        topPadding: 0
                        bottomPadding: 0
                        leftPadding: 10
                        verticalAlignment: TextInput.AlignVCenter
                        // Material floats a placeholder as a label over the
                        // border, which this low field has no room for.
                        PlainLabel {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.margins: 10
                            anchors.verticalCenter: parent.verticalCenter
                            visible: filterField.text === ""
                            text: qsTr("Filter by name")
                            color: win.muted
                        }
                        background: Rectangle {
                            color: Qt.alpha(theme.foreground, 0.05)
                            radius: theme.radius
                            border.color: filterField.activeFocus ? theme.accent : Qt.alpha(theme.foreground, 0.2)
                        }
                        onTextChanged: backend.filter = text.trim()
                        Keys.onEscapePressed: { clear(); map.forceActiveFocus() }
                        Keys.onReturnPressed: map.forceActiveFocus()
                    }
                }

                // Where in the tree the window is, and what it adds up to.
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    PlainLabel {
                        objectName: "home"
                        text: backend.scope === "pods" ? (backend.totals.context || qsTr("Pods")) : qsTr("Docker")
                        font.pixelSize: 15
                        font.weight: backend.crumbs.length === 0 ? Font.DemiBold : Font.Normal
                        color: homeHover.hovered ? theme.accent : theme.foreground
                        HoverHandler { id: homeHover }
                        TapHandler { onTapped: backend.open("") }
                    }
                    Repeater {
                        model: backend.crumbs
                        delegate: RowLayout {
                            id: crumb
                            required property var modelData
                            required property int index
                            spacing: 6
                            PlainLabel { text: "/"; color: win.muted }
                            PlainLabel {
                                Layout.maximumWidth: 260
                                text: win.nodeName(crumb.modelData)
                                font.pixelSize: 15
                                font.weight: crumb.index === backend.crumbs.length - 1 ? Font.DemiBold : Font.Normal
                                TapHandler { onTapped: backend.open(crumb.modelData.id) }
                            }
                        }
                    }
                    Item { Layout.fillWidth: true }
                    PlainLabel {
                        visible: backend.loaded && backend.totals.count > 0
                        text: qsTr("%1 · %2 of %3 up").arg(win.amount(backend.totals.value)).arg(win.number(backend.totals.up, 0)).arg(win.number(backend.totals.count, 0))
                        color: win.muted
                    }
                }

                // What went wrong: with docker or kubectl, or with the last removal.
                Rectangle {
                    objectName: "trouble"
                    Layout.fillWidth: true
                    Layout.preferredHeight: trouble.implicitHeight + 20
                    visible: backend.failures.length > 0 || (backend.error === "stats")
                    color: Qt.alpha(win.bad, 0.15)
                    radius: theme.radius
                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 10
                        PlainLabel {
                            id: trouble
                            Layout.fillWidth: true
                            text: backend.failures.length > 0
                                ? backend.failures.map(f => qsTr("%1: %2").arg(win.nodeName(f)).arg(win.failureText(f))).join("\n")
                                : win.errorText() + "\n" + backend.errorDetail
                            wrapMode: Text.Wrap
                            maximumLineCount: 6
                        }
                        ActionButton {
                            visible: backend.failures.length > 0
                            text: qsTr("Dismiss")
                            onClicked: backend.dismissFailures()
                        }
                    }
                }

                Item {
                    id: map
                    objectName: "map"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    focus: true
                    property string hoveredId: ""
                    onWidthChanged: backend.setView(width, height)
                    onHeightChanged: backend.setView(width, height)

                    Repeater {
                        model: backend.tiles
                        delegate: MapTile { app: win; hovered: map.hoveredId === modelData.id }
                    }

                    // One area over all tiles: they are made anew with every
                    // reading, which would drop a press halfway.
                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        function at(mouse) { return backend.tileAt(win.rightToLeft ? width - mouse.x : mouse.x, mouse.y) }
                        onPositionChanged: mouse => map.hoveredId = at(mouse)
                        onExited: map.hoveredId = ""
                        onPressed: map.forceActiveFocus()
                        onClicked: mouse => {
                            backend.select(at(mouse))
                            if (mouse.button === Qt.RightButton) win.markHere()
                        }
                        onDoubleClicked: mouse => { if (mouse.button === Qt.LeftButton) backend.enter(at(mouse)) }
                    }

                    ColumnLayout {
                        anchors.centerIn: parent
                        width: parent.width - 80
                        visible: backend.tiles.length === 0
                        spacing: 10
                        BusyIndicator {
                            Layout.alignment: Qt.AlignHCenter
                            visible: !backend.loaded
                            running: visible
                        }
                        PlainLabel {
                            objectName: "empty"
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            font.pixelSize: 18
                            text: !backend.loaded ? (backend.metric === "disk" && backend.scope === "containers" ? qsTr("Measuring images and volumes…") : qsTr("Reading what is running…"))
                                : backend.error !== "" ? win.errorText()
                                : backend.scope === "pods" ? qsTr("No pods are running") : qsTr("No containers are running")
                        }
                        PlainLabel {
                            Layout.fillWidth: true
                            visible: backend.loaded && backend.errorDetail !== ""
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            maximumLineCount: 5
                            color: win.muted
                            text: backend.errorDetail
                        }
                        ActionButton {
                            Layout.alignment: Qt.AlignHCenter
                            visible: backend.loaded && backend.error !== ""
                            text: qsTr("Try again")
                            onClicked: backend.refresh()
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 16
                    Repeater {
                        model: [
                            { keys: "Space", action: qsTr("mark") }, { keys: "Enter", action: qsTr("open") },
                            { keys: "⌫", action: qsTr("up") }, { keys: "C", action: qsTr("review") },
                            backend.scope === "pods" ? { keys: "F", action: qsTr("forward a port") } : { keys: "S", action: qsTr("stop or start") }, { keys: "L", action: qsTr("logs") },
                            { keys: "?", action: qsTr("all keys") }
                        // Without kubectl there is only looking around.
                        ].filter(hint => !backend.readOnly || ["Enter", "⌫", "?"].includes(hint.keys))
                            .filter(hint => !backend.lookOnly || !["Space", "C", "S"].includes(hint.keys))
                        delegate: RowLayout {
                            id: hint
                            required property var modelData
                            spacing: 6
                            Rectangle {
                                Layout.preferredWidth: cap.implicitWidth + 12
                                Layout.preferredHeight: 22
                                color: "transparent"
                                border.color: Qt.alpha(theme.foreground, 0.25)
                                radius: Math.min(4, theme.radius)
                                PlainLabel { id: cap; anchors.centerIn: parent; text: hint.modelData.keys; font.pixelSize: 12 }
                            }
                            PlainLabel { text: hint.modelData.action; color: win.muted; font.pixelSize: 12 }
                        }
                    }
                    Item { Layout.fillWidth: true }
                }
            }

            SidePanel {
                app: win
                Layout.preferredWidth: 300
                Layout.fillHeight: true
            }
        }
    }

    ForwardDialog { id: forwardDialog; objectName: "forwardDialog"; app: win }
    ReviewDialog { id: reviewDialog; objectName: "reviewDialog"; app: win }

    AppDialog {
        id: stopDialog
        objectName: "stopDialog"
        property string target: ""
        property var names: []
        property string place: ""
        function ask(id, containers, where) { target = id; names = containers; place = where; open() }
        contentItem: ColumnLayout {
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            spacing: 14
            PlainLabel {
                Layout.fillWidth: true
                text: qsTr("Stop %Ln containers?", "", stopDialog.names.length)
                font.pixelSize: 20
            }
            PlainLabel {
                Layout.preferredWidth: 400
                text: stopDialog.place
                wrapMode: Text.WrapAnywhere
                maximumLineCount: 3
            }
            PlainLabel {
                Layout.preferredWidth: 400
                text: stopDialog.names.join("\n")
                wrapMode: Text.WrapAnywhere
                maximumLineCount: 12
                color: win.muted
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Item { Layout.fillWidth: true }
                ActionButton { text: qsTr("Cancel"); onClicked: stopDialog.close() }
                ActionButton {
                    objectName: "stopButton"
                    text: qsTr("Stop")
                    highlighted: true
                    onClicked: { backend.stop(stopDialog.target); stopDialog.close() }
                }
            }
        }
    }

    AppDialog {
        id: help
        objectName: "help"
        contentItem: ColumnLayout {
            spacing: 7
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Repeater {
                model: [
                    { keys: "P", action: qsTr("Switch between containers and pods") },
                    { keys: "1  2  3", action: qsTr("Measure memory, CPU or disk") },
                    { keys: "← ↑ ↓ →", action: qsTr("Move between tiles at this level") },
                    { keys: "Tab", action: qsTr("Next largest tile") },
                    { keys: "Enter", action: qsTr("Open the group") },
                    { keys: "⌫  Esc", action: qsTr("Go back up") },
                    { keys: "Space  X", action: qsTr("Mark or unmark") },
                    { keys: "C", action: qsTr("Review and remove what is marked") },
                    { keys: "S", action: qsTr("Stop or start the containers") },
                    { keys: "L", action: qsTr("Follow the logs in a terminal") },
                    { keys: "F", action: qsTr("Forward a port to the pod") },
                    { keys: "/", action: qsTr("Filter by name") },
                    { keys: "R", action: qsTr("Read everything again") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    id: line
                    required property var modelData
                    spacing: 20
                    PlainLabel {
                        Layout.preferredWidth: 80
                        text: line.modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    PlainLabel { text: line.modelData.action }
                }
            }
        }
    }
}
