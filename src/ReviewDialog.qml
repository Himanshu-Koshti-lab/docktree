import QtQuick
import QtQuick.Layouts

// Everything marked and what will happen to each, before anything does.
AppDialog {
    id: dialog
    required property var app
    // Emptied by unmarking the last one, there is nothing left to ask.
    readonly property int count: backend.marked.length
    onCountChanged: if (count === 0) close()

    // What removing one does; the ones that lose something for good say so in red.
    function effect(mark) {
        switch (mark.kind) {
        case "container": return mark.up ? qsTr("Stopped, then removed. Its volumes stay.") : qsTr("Removed. Its volumes stay.")
        case "pod": return mark.owner ? qsTr("Deleted. Its %1 starts a new one.").arg(mark.owner)
                                      : qsTr("Deleted for good. Nothing starts it again.")
        case "image": return qsTr("Removed. Pull or build it again to use it.")
        case "volume": return qsTr("Deleted for good, with the data in it.")
        default: return qsTr("Cleared. The next builds take longer.")
        }
    }
    function final(mark) { return mark.kind === "volume" || (mark.kind === "pod" && !mark.owner) }

    contentItem: ColumnLayout {
        LayoutMirroring.enabled: dialog.app.rightToLeft
        LayoutMirroring.childrenInherit: true
        spacing: 14

        PlainLabel {
            Layout.fillWidth: true
            text: qsTr("Remove %Ln marked?", "", dialog.count)
            font.pixelSize: 20
        }
        ListView {
            objectName: "reviewList"
            Layout.preferredWidth: Math.min(560, dialog.app.width - 100)
            Layout.preferredHeight: Math.min(contentHeight, dialog.app.height - 260)
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: backend.marked
            delegate: Item {
                id: row
                required property var modelData
                width: ListView.view.width
                height: 48
                PlainLabel {
                    anchors.left: parent.left
                    anchors.right: size.left
                    anchors.rightMargin: 10
                    y: 4
                    text: dialog.app.nodeName(row.modelData)
                }
                PlainLabel {
                    anchors.left: parent.left
                    anchors.right: size.left
                    anchors.rightMargin: 10
                    y: 25
                    text: dialog.effect(row.modelData)
                    color: dialog.final(row.modelData) ? dialog.app.bad : dialog.app.muted
                    font.pixelSize: 12
                }
                PlainLabel {
                    id: size
                    anchors.right: drop.left
                    anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    // Not by `visible`, which is false until the dialog is open.
                    width: row.modelData.reclaimable > 0 ? implicitWidth : 0
                    text: dialog.app.bytes(row.modelData.reclaimable)
                }
                ActionButton {
                    id: drop
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Keep")
                    onClicked: backend.unmark(row.modelData.id)
                }
            }
        }
        PlainLabel {
            Layout.fillWidth: true
            visible: backend.totals.markedReclaimable > 0
            text: qsTr("Frees up to %1").arg(dialog.app.bytes(backend.totals.markedReclaimable))
            color: dialog.app.warn
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            ActionButton { text: qsTr("Unmark all"); onClicked: backend.unmarkAll() }
            Item { Layout.fillWidth: true }
            ActionButton { text: qsTr("Cancel"); onClicked: dialog.close() }
            ActionButton {
                objectName: "removeButton"
                text: qsTr("Remove")
                highlighted: true
                danger: true
                onClicked: { backend.removeMarked(); dialog.close() }
            }
        }
    }
}
