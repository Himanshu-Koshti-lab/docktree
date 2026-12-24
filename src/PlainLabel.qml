import QtQuick
import QtQuick.Controls

// Every text in the window. Always plain, since the names in it come from
// images and clusters, and markup in one must stay text.
Label {
    textFormat: Text.PlainText
    elide: Text.ElideRight
    // Said outright, so mirroring flips it. Left to itself a Text goes by its
    // letters, and a Latin name would stay on the left in Arabic.
    horizontalAlignment: Text.AlignLeft
}
