import QtQuick
import QtQuick.Layouts

// A pod's ports with where each one is forwarded, or, with `named`, every
// forward with the pod it goes to.
ListView {
    id: rows
    required property var app
    property bool named: false
    implicitHeight: Math.min(contentHeight, 4 * 40)
    clip: true
    boundsBehavior: Flickable.StopAtBounds

    // A guess from the port's name; an unnamed one is most often a web page.
    function web(name) { return !name || /http|web|ui|console|dashboard/i.test(name) }
    function scheme(name) { return /https/i.test(name || "") ? "https" : "http" }

    delegate: Item {
        id: row
        required property var modelData
        readonly property bool on: modelData.local > 0
        objectName: "port-" + modelData.remote
        width: ListView.view.width
        height: 40

        Rectangle {
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            width: 3
            height: 30
            color: !row.on ? Qt.alpha(theme.foreground, 0.2) : row.modelData.state === "active" ? rows.app.good : rows.app.warn
        }
        Column {
            anchors.left: parent.left
            anchors.leftMargin: 11
            anchors.right: buttons.left
            anchors.rightMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            PlainLabel {
                width: parent.width
                text: row.on ? qsTr("localhost:%1").arg(row.modelData.local) : row.modelData.name || qsTr("Port")
                font.pixelSize: 13
                font.weight: row.on ? Font.DemiBold : Font.Normal
            }
            PlainLabel {
                width: parent.width
                color: rows.app.muted
                font.pixelSize: 12
                text: {
                    const port = row.modelData
                    const to = rows.named ? qsTr("%1 · %2").arg(port.remote).arg(port.pod)
                        : row.on && port.name ? qsTr("%1 %2").arg(port.name).arg(port.remote) : String(port.remote)
                    return port.state === "lost" ? qsTr("Waiting for the pod…")
                        : port.state === "starting" ? qsTr("Connecting…")
                        : row.on && !port.own ? qsTr("%1 · from outside").arg(to) : to
                }
            }
        }
        TapHandler { enabled: rows.named; onTapped: backend.select(row.modelData.podId) }
        RowLayout {
            id: buttons
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            spacing: 4
            ActionButton {
                visible: !row.on && !backend.readOnly
                implicitHeight: 28
                text: qsTr("Forward")
                onClicked: rows.app.askForward(row.modelData.remote)
            }
            ActionButton {
                visible: row.on && row.modelData.state === "active" && rows.web(row.modelData.name)
                implicitHeight: 28
                leftPadding: 10
                rightPadding: 10
                text: qsTr("Open")
                onClicked: Qt.openUrlExternally(rows.scheme(row.modelData.name) + "://localhost:" + row.modelData.local)
            }
            ActionButton {
                objectName: "stopForward"
                // One started elsewhere is not ours to end.
                visible: row.on && row.modelData.own === true
                implicitHeight: 28
                leftPadding: 10
                rightPadding: 10
                text: qsTr("Stop")
                onClicked: backend.stopForward(row.modelData.id)
            }
        }
    }
}
