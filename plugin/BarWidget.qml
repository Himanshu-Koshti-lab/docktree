import QtQuick
import Quickshell.Io
import qs.Ui
import qs.Commons
import qs.Commons as Commons

// Docktree in the bar: how many containers and pods are up.
//
//   left click   - open the card
//   right click  - open Docktree
//
// `docktree watch` follows Docker's and the cluster's own events, so nothing is
// polled for the bar. What each one uses has no events; it is read only while
// the card is open.
//
// Setting (inline in this widget's shell.json layout entry):
//   remote - also follow a Docker or cluster that isn't on this machine
//            (default false: those are not contacted at all)
BarWidget {
  id: root
  moduleName: "himanshu.docktree"
  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  property var now: null       // { containers, pods } from `docktree watch`
  property var use: null       // the same with what they use, from `docktree status`
  property bool missing: false // docktree itself isn't installed
  readonly property bool remote: setting("remote", false) === true
  readonly property var scope: remote ? [] : ["--local"]
  property bool switching: false // stopped only to start again with another scope
  onRemoteChanged: {
    switching = true
    now = null
    use = null
    watcher.running = false
    revive.interval = 200
    revive.restart()
  }

  property bool popupOpen: false
  readonly property bool opened: popupOpen
  function open() { popupOpen = true }
  function close() { popupOpen = false }

  readonly property var containers: now ? now.containers : null
  readonly property var pods: now ? now.pods : null
  readonly property int troubles: count(containers) + count(pods)
  function count(side) { return side && side.problems ? side.problems.length : 0 }

  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }
  function str(key) { return strings.t(key) }
  function number(v, decimals) { return Commons.I18n.formatNumber(v, decimals || 0) }
  function bytes(v) {
    return v >= 1073741824 ? str("gib").arg(number(v / 1073741824, 1)) : str("mib").arg(number(v / 1048576))
  }
  function upText(side) { return side && side.error === "" ? number(side.up) : "–" }

  function parsed(text) {
    try {
      var value = JSON.parse(text)
      return value && value.containers && value.pods ? value : null
    } catch (e) { return null }
  }

  // Focus the window that is open, or start the app.
  function openApp() {
    popupOpen = false
    if (root.bar) root.bar.run("a=$(hyprctl clients -j | jq -r 'first(.[] | select(.class == \"docktree\") | .address) // empty'); "
      + "if [ -n \"$a\" ]; then hyprctl dispatch \"hl.dsp.focus({ window = \\\"address:$a\\\" })\" >/dev/null 2>&1 "
      + "|| hyprctl dispatch focuswindow \"address:$a\"; else setsid uwsm-app -- docktree; fi")
  }

  Process {
    id: watcher
    running: true
    command: ["docktree", "watch"].concat(root.scope)
    stdout: SplitParser {
      onRead: function(line) {
        var value = root.parsed(line)
        if (value) { root.now = value; root.missing = false }
      }
    }
    // Not found, too old, or replaced by a new build: try again in a while. A
    // program that isn't there never exits, it only stops running.
    onRunningChanged: {
      if (running) return
      if (!root.switching) root.missing = root.now === null
      revive.start()
    }
  }
  Timer { id: revive; interval: 30000; onTriggered: { interval = 30000; root.switching = false; watcher.running = true } }

  // Where the README says how to install the app. A fixed address, opened only
  // when it is asked for.
  function openGuide() {
    popupOpen = false
    if (root.bar) root.bar.run("xdg-open https://github.com/Himanshu-Koshti-lab/docktree#install")
  }

  Process {
    id: reader
    command: ["docktree", "status", "--json"].concat(root.scope)
    stdout: StdioCollector { onStreamFinished: { var value = root.parsed(text); if (value) root.use = value } }
  }
  Timer {
    interval: 5000
    repeat: true
    running: root.popupOpen
    triggeredOnStart: true
    onTriggered: reader.running = true
  }

  WidgetButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: root.vertical ? "󰡨" : "󰡨 " + root.upText(root.containers) + "  󱃾 " + root.upText(root.pods)
    active: root.troubles > 0
    // Counts only: names from outside stay out of the shell's tooltip.
    tooltipText: root.missing ? root.str("missing")
      : root.troubles > 0 ? strings.tn("tooltipTroubles", root.troubles).arg(root.number(root.troubles))
      : root.str("tooltip").arg(root.upText(root.containers)).arg(root.upText(root.pods))
    onPressed: function(mouseButton) {
      if (mouseButton === Qt.RightButton) root.openApp()
      else root.popupOpen = !root.popupOpen
    }
  }

  PopupCard {
    id: popup
    anchorItem: root
    bar: root.bar
    owner: root
    open: root.popupOpen
    contentWidth: popup.fittedContentWidth(Style.space(340))
    contentHeight: popup.fittedContentHeight(card.implicitHeight)

    Card { id: card; width: parent.width; widget: root }
  }
}
