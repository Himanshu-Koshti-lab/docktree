import QtQuick
import qs.Commons
import qs.Commons as Commons

// Docker's or the cluster's half of the card: how many are up, which are in
// trouble, and what uses the most memory.
Column {
  id: root
  required property var widget
  required property string title
  required property var now     // counts and troubles, kept current by events
  required property var use     // what they use, read while the card is open
  readonly property bool down: !!now && now.error !== ""
  spacing: Style.space(5)

  Item {
    width: parent.width
    height: heading.height
    PlainText {
      id: heading
      anchors.left: parent.left
      anchors.right: figure.left
      anchors.rightMargin: Style.space(8)
      text: root.title
      font.pixelSize: Style.font.subtitle
      font.bold: true
    }
    PlainText {
      id: figure
      anchors.right: parent.right
      anchors.baseline: heading.baseline
      dim: true
      text: !root.now || root.down ? ""
        : root.use && root.use.memory > 0 ? root.widget.str("upUsing").arg(root.widget.number(root.now.up)).arg(root.widget.number(root.now.total)).arg(root.widget.bytes(root.use.memory))
        : root.widget.str("up").arg(root.widget.number(root.now.up)).arg(root.widget.number(root.now.total))
    }
  }

  PlainText {
    width: parent.width
    visible: !root.now || root.down
    dim: true
    text: !root.now ? root.widget.str("reading") : root.widget.str("error-" + root.now.error)
  }

  Repeater {
    model: root.now ? (root.now.problems || []).slice(0, 4) : []
    delegate: PlainText {
      required property var modelData
      width: root.width
      color: Commons.Color.urgent
      text: root.widget.str("problem").arg(modelData.name).arg(modelData.status)
    }
  }

  Repeater {
    model: root.use && !root.down ? root.use.top || [] : []
    delegate: Item {
      id: row
      required property var modelData
      width: root.width
      height: name.height + Style.space(6)
      PlainText {
        id: name
        anchors.left: parent.left
        anchors.right: amount.left
        anchors.rightMargin: Style.space(8)
        text: row.modelData.name
      }
      PlainText {
        id: amount
        anchors.right: parent.right
        dim: true
        text: root.widget.bytes(row.modelData.memory)
      }
      Rectangle {
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        height: Style.space(2)
        width: parent.width * Math.min(1, row.modelData.memory / Math.max(1, root.use.top[0].memory))
        color: Util.alpha(Commons.Color.accent, 0.7)
      }
    }
  }
}
