import QtQuick
import qs.Commons
import qs.Ui

// What the card shows: both sides, or how to get the app they come from.
Column {
  id: card
  required property var widget
  spacing: Style.space(14)

  PlainText {
    width: parent.width
    visible: card.widget.missing
    text: card.widget.str("missing")
    wrapMode: Text.Wrap
  }
  Side {
    width: parent.width
    visible: !card.widget.missing
    widget: card.widget
    title: card.widget.str("containers")
    now: card.widget.containers
    use: card.widget.use ? card.widget.use.containers : null
  }
  Side {
    width: parent.width
    visible: !card.widget.missing
    widget: card.widget
    title: card.widget.str("pods")
    now: card.widget.pods
    use: card.widget.use ? card.widget.use.pods : null
  }
  Button {
    width: parent.width
    bordered: true
    text: card.widget.missing ? card.widget.str("guide") : card.widget.str("open")
    onClicked: card.widget.missing ? card.widget.openGuide() : card.widget.openApp()
  }
}
