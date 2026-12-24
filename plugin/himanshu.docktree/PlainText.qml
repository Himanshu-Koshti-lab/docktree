import QtQuick
import qs.Commons
import qs.Commons as Commons

// Every text in the card: always plain, since names come from outside.
Text {
  property bool dim: false
  textFormat: Text.PlainText
  color: dim ? Util.alpha(Commons.Color.popups.text, 0.65) : Commons.Color.popups.text
  font.family: Style.font.family
  font.pixelSize: Style.font.bodySmall
  elide: Text.ElideRight
}
