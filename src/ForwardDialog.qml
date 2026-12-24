import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Which of the pod's ports, and which port here leads to it.
AppDialog {
    id: dialog
    required property var app
    property string pod: ""
    property string podName: ""
    readonly property int remote: Number(remoteField.text) || 0
    readonly property int local: Number(localField.text) || 0
    readonly property bool ports: remote > 0 && remote < 65536 && local > 0 && local < 65536
    // Asked again with every key, and when the dialog opens.
    readonly property bool free: opened && ports && backend.portFree(local)

    function ask(id, name, port) {
        pod = id
        podName = name
        remoteField.text = port > 0 ? port : ""
        localField.text = port > 0 ? backend.suggestPort(port) : ""
        open()
    }
    function accept() {
        if (!free) return
        backend.forward(pod, remote, local)
        close()
    }
    onOpened: {
        const field = remoteField.text === "" ? remoteField : localField
        field.forceActiveFocus()
        field.selectAll()
    }

    component PortField: TextField {
        id: field
        property string label
        Layout.fillWidth: true
        Layout.preferredHeight: 38
        topPadding: 0
        bottomPadding: 0
        verticalAlignment: TextInput.AlignVCenter
        inputMethodHints: Qt.ImhDigitsOnly
        validator: RegularExpressionValidator { regularExpression: /[0-9]{0,5}/ }
        background: Rectangle {
            color: Qt.alpha(theme.foreground, 0.05)
            radius: theme.radius
            border.color: field.activeFocus ? theme.accent : Qt.alpha(theme.foreground, 0.2)
        }
        onAccepted: dialog.accept()
    }

    contentItem: ColumnLayout {
        LayoutMirroring.enabled: dialog.app.rightToLeft
        LayoutMirroring.childrenInherit: true
        spacing: 14

        PlainLabel { Layout.fillWidth: true; text: qsTr("Forward a port"); font.pixelSize: 20 }
        PlainLabel { Layout.preferredWidth: 380; text: dialog.podName; color: dialog.app.muted; wrapMode: Text.WrapAnywhere; maximumLineCount: 2 }
        GridLayout {
            Layout.fillWidth: true
            columns: 2
            columnSpacing: 14
            rowSpacing: 6
            PlainLabel { Layout.fillWidth: true; Layout.preferredWidth: 1; text: qsTr("Port in the pod") }
            PlainLabel { Layout.fillWidth: true; Layout.preferredWidth: 1; text: qsTr("Port on this machine") }
            PortField { id: remoteField; objectName: "remotePort"; Layout.preferredWidth: 1 }
            PortField { id: localField; objectName: "localPort"; Layout.preferredWidth: 1 }
        }
        PlainLabel {
            objectName: "forwardNote"
            Layout.preferredWidth: 380
            wrapMode: Text.Wrap
            maximumLineCount: 3
            font.pixelSize: 12
            readonly property bool taken: dialog.ports && !dialog.free && dialog.opened
            color: taken ? dialog.app.bad : dialog.app.muted
            text: taken ? qsTr("Port %1 is in use or not allowed here. Port %2 is free.").arg(dialog.local).arg(backend.suggestPort(dialog.local))
                        : qsTr("Only this machine can reach it. It goes on when Docktree closes, until you stop it.")
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Item { Layout.fillWidth: true }
            ActionButton { text: qsTr("Cancel"); onClicked: dialog.close() }
            ActionButton {
                objectName: "forwardButton"
                enabled: dialog.free
                highlighted: true
                text: qsTr("Forward")
                onClicked: dialog.accept()
            }
        }
    }
}
