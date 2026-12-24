import QtQuick
import QtQuick.Layouts

// What is selected, what deserves a look, and what is marked.
Rectangle {
    id: panel
    required property var app
    readonly property var item: backend.selected
    readonly property bool any: item.id !== undefined
    readonly property bool disk: backend.metric === "disk"
    color: Qt.tint(theme.background, Qt.alpha(theme.foreground, 0.05))

    component Heading: PlainLabel {
        color: panel.app.muted
        font.pixelSize: 12
        font.letterSpacing: 0.5
        font.capitalization: Font.AllUppercase
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 20
        spacing: 10

        Heading { Layout.fillWidth: true; text: panel.any ? qsTr("Selection") : qsTr("Everything") }
        PlainLabel {
            objectName: "selectedName"
            Layout.fillWidth: true
            text: panel.any ? panel.app.nodeName(panel.item)
                : backend.scope === "pods" ? (backend.totals.context || qsTr("Pods")) : qsTr("Docker")
            font.pixelSize: 19
            wrapMode: Text.WrapAnywhere
            maximumLineCount: 2
        }
        PlainLabel {
            Layout.fillWidth: true
            text: panel.app.amount(panel.any ? panel.item.value : backend.totals.value)
            font.pixelSize: 36
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 5
            color: Qt.alpha(theme.foreground, 0.12)
            Rectangle {
                anchors.left: parent.left
                height: parent.height
                width: parent.width * Math.min(1, panel.any ? panel.item.share : 1)
                color: theme.accent
            }
        }

        GridLayout {
            Layout.fillWidth: true
            Layout.topMargin: 4
            columns: 2
            columnSpacing: 14
            rowSpacing: 5
            Repeater {
                model: panel.app.facts(panel.item)
                delegate: PlainLabel {
                    required property var modelData
                    Layout.fillWidth: modelData.value === true
                    Layout.maximumWidth: modelData.value === true ? 1000 : 120
                    Layout.alignment: Qt.AlignTop
                    text: modelData.text
                    color: modelData.bad ? panel.app.bad : modelData.value === true ? theme.foreground : panel.app.muted
                    font.pixelSize: 13
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                }
            }
        }

        Flow {
            Layout.fillWidth: true
            Layout.topMargin: 4
            spacing: 8
            visible: panel.any
            ActionButton {
                objectName: "markButton"
                visible: panel.app.canMark(panel.item)
                enabled: !backend.busy
                text: panel.item.marked ? qsTr("Unmark") : qsTr("Mark")
                onClicked: backend.toggleMark(backend.selectedId)
            }
            ActionButton {
                visible: panel.app.powerNames.length > 0
                enabled: !backend.busy
                text: panel.app.powerStops ? qsTr("Stop") : qsTr("Start")
                onClicked: panel.app.togglePower()
            }
            ActionButton {
                visible: !backend.readOnly && ["container", "pod", "part"].includes(panel.item.kind || "")
                text: qsTr("Logs")
                onClicked: backend.showLogs(backend.selectedId)
            }
        }

        // The selected pod's ports, or, with nothing selected, all forwards.
        Heading {
            Layout.fillWidth: true
            Layout.topMargin: 6
            visible: ports.count > 0
            text: panel.any ? qsTr("Ports") : qsTr("Forwarded ports")
        }
        PortRows {
            id: ports
            objectName: "ports"
            Layout.fillWidth: true
            visible: count > 0
            app: panel.app
            named: !panel.any
            model: panel.any ? panel.item.ports || [] : backend.scope === "pods" ? backend.forwards : []
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.topMargin: 6
            Layout.preferredHeight: 1
            color: Qt.alpha(theme.foreground, 0.12)
        }

        RowLayout {
            Layout.fillWidth: true
            Heading { Layout.fillWidth: true; text: qsTr("Worth a look") }
            PlainLabel {
                visible: panel.disk && backend.totals.reclaimable > 0
                text: panel.app.amount(backend.totals.reclaimable)
                color: panel.app.warn
            }
        }
        ListView {
            id: attention
            objectName: "attention"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: backend.attention
            delegate: Rectangle {
                id: row
                required property var modelData
                width: ListView.view.width
                height: 46
                radius: Math.min(4, theme.radius)
                color: modelData.id === backend.selectedId ? Qt.alpha(theme.foreground, 0.1)
                    : rowHover.hovered ? Qt.alpha(theme.foreground, 0.05) : "transparent"
                Rectangle {
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    width: 3
                    height: 32
                    color: row.modelData.state === "problem" ? panel.app.bad
                        : row.modelData.state === "stopped" ? panel.app.muted : panel.app.warn
                }
                PlainLabel {
                    id: amount
                    anchors.right: parent.right
                    anchors.rightMargin: 6
                    y: 5
                    width: panel.disk && backend.scope === "containers" ? implicitWidth : 0
                    text: panel.app.amount(row.modelData.reclaimable)
                    font.pixelSize: 13
                }
                PlainLabel {
                    anchors.left: parent.left
                    anchors.right: amount.left
                    anchors.leftMargin: 11
                    anchors.rightMargin: 8
                    y: 5
                    text: panel.app.nodeName(row.modelData)
                    font.pixelSize: 13
                }
                PlainLabel {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.leftMargin: 11
                    anchors.rightMargin: 6
                    y: 24
                    text: panel.app.reason(row.modelData)
                    color: panel.app.muted
                    font.pixelSize: 12
                }
                HoverHandler { id: rowHover }
                TapHandler { onTapped: backend.select(row.modelData.id) }
            }
            PlainLabel {
                width: parent.width
                visible: attention.count === 0 && backend.loaded && backend.error === ""
                text: panel.disk && backend.scope === "containers" ? qsTr("Nothing to clean up") : qsTr("Everything is running")
                color: panel.app.muted
            }
        }

        ActionButton {
            objectName: "reviewButton"
            Layout.fillWidth: true
            visible: backend.marked.length > 0
            highlighted: true
            text: backend.busy ? qsTr("Working…") : qsTr("Review %Ln marked", "", backend.marked.length)
            onClicked: panel.app.review()
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: backend.totals.memoryTotal > 0 && backend.metric === "memory"
            spacing: 6
            PlainLabel {
                Layout.fillWidth: true
                text: qsTr("%1 of %2 memory").arg(panel.app.bytes(backend.totals.value)).arg(panel.app.bytes(backend.totals.memoryTotal))
                color: panel.app.muted
                font.pixelSize: 12
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 5
                color: Qt.alpha(theme.foreground, 0.12)
                Rectangle {
                    anchors.left: parent.left
                    height: parent.height
                    width: parent.width * Math.min(1, backend.totals.value / Math.max(1, backend.totals.memoryTotal))
                    color: Qt.alpha(theme.foreground, 0.5)
                }
            }
        }
    }
}
