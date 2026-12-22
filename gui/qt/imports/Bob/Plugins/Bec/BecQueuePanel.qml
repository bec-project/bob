import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Bob

// The scan queue and the recent scans, refreshed every 5 s. Queue controls appear only when the
// server offers bec_queue_control (a DEV-mode server); every press asks first, and an abort or a
// halt goes only to the scan it named.
Item {
    id: panel

    property var context
    readonly property var controls: [
        { action: "resume", label: qsTr("Resume"), confirm: qsTr("Resume the scan queue?") },
        { action: "abort", label: qsTr("Abort"), stops: true,
          confirm: qsTr("Abort %1, whoever started it? BEC cleans up after it. It cannot be resumed. If other scans wait, the queue stays paused until someone resumes it.") },
        { action: "halt", label: qsTr("Halt"), stops: true,
          confirm: qsTr("Halt %1, whoever started it? It stops at once and nothing is cleaned up, so use it only when an abort does not help. It cannot be resumed. If other scans wait, the queue stays paused until someone resumes it.") }
    ]
    property var queue
    property var history
    property string error
    property var tools
    readonly property bool control: !!tools && !!tools.bec_queue_control
    // {id, name} of what an abort or a halt would stop; {} while the panel does not know of any
    property var stoppable: ({})
    property bool sending: false
    property string notice
    property bool loading: false
    // whether the load takes longer than a refresh should
    property bool slow: false
    // Counts the loads: only the latest one's answers are shown
    property int loads: 0

    function load() {
        const mine = ++loads
        const done = failed => {
            loading = false
            error = failed
        }
        loading = true
        bec.tools((available, failed) => {
            if (mine !== loads)
                return
            if (failed) {
                stoppable = {}
                done(failed)
                return
            }
            tools = available
            bec.callResult("bec_queue", { history: 3 }, (result, failed) => {
                if (mine !== loads)
                    return
                stoppable = failed ? {} : BecCards.stoppable(result)
                if (failed) {
                    done(failed)
                    return
                }
                queue = BecCards.buildCard("bec_queue", result)
                bec.callResult("bec_scan_history", { limit: 10 }, (result, failed) => {
                    if (mine !== loads)
                        return
                    if (!failed)
                        history = BecCards.buildCard("bec_scan_history", result)
                    done(failed)
                })
            })
        })
    }
    function run(action, scan) {
        // with the time, as it stays until the next control
        const say = text => notice = new Date().toLocaleTimeString(Qt.locale(), Locale.ShortFormat) + " · " + text
        sending = true
        say(qsTr("Sending “%1” to the queue…").arg(action))
        bec.controlQueue(action, scan, text => {
            sending = false
            say(text)
            load()
        })
    }

    onLoadingChanged: slow = false
    Timer {
        interval: 1000
        running: panel.loading
        onTriggered: panel.slow = true
    }
    BecServer {
        id: bec
        server: panel.context ? panel.context.server : null
        onServerChanged: {
            panel.tools = undefined
            panel.stoppable = {}
            panel.load()
        }
    }
    Timer {
        interval: 5000
        repeat: true
        triggeredOnStart: true
        running: panel.visible && panel.Window.visibility !== Window.Minimized
        onTriggered: if (!panel.loading) panel.load()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 8
            Layout.leftMargin: 12
            spacing: 6
            Repeater {
                model: panel.control ? panel.controls : []
                delegate: AppButton {
                    required property var modelData
                    text: modelData.label
                    small: true
                    variant: modelData.stops ? "danger" : "default"
                    enabled: !panel.sending && (!modelData.stops || !!panel.stoppable.id)
                    onClicked: {
                        confirm.action = modelData.action
                        confirm.scan = modelData.stops ? panel.stoppable : {}
                        confirm.text = modelData.stops ? modelData.confirm.arg(panel.stoppable.name) : modelData.confirm
                        confirm.confirmText = modelData.label
                        confirm.open()
                    }
                }
            }
            Text {
                Layout.fillWidth: true
                text: panel.tools && !panel.control ? qsTr("Read-only: this server offers no queue control.") : ""
                color: Theme.text3
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }
            Spinner { visible: panel.slow }
            IconButton {
                iconName: "refresh"
                iconSize: 14
                tip: qsTr("Refresh")
                enabled: !panel.slow
                onClicked: panel.load()
            }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }

        Flickable {
            id: flick
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentHeight: body.implicitHeight + 24
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            ColumnLayout {
                id: body
                x: 12
                y: 12
                width: flick.width - 24
                spacing: 10
                Text {
                    visible: panel.notice !== ""
                    Layout.fillWidth: true
                    text: panel.notice
                    textFormat: Text.PlainText
                    color: Theme.text2
                    wrapMode: Text.Wrap
                }
                Text {
                    visible: panel.error !== ""
                    Layout.fillWidth: true
                    text: panel.error
                    textFormat: Text.PlainText
                    color: Theme.error
                    wrapMode: Text.Wrap
                }
                Text {
                    visible: !!panel.queue
                    text: qsTr("Queue")
                    color: Theme.text
                    font.weight: Font.DemiBold
                }
                Text {
                    visible: !!panel.queue
                    Layout.fillWidth: true
                    text: panel.queue ? panel.queue.summary : ""
                    textFormat: Text.PlainText
                    color: Theme.text2
                    font.pixelSize: 13
                    wrapMode: Text.Wrap
                }
                Loader {
                    active: !!panel.queue
                    Layout.fillWidth: true
                    sourceComponent: BecCard {
                        card: panel.queue
                        compact: true
                        actions: ({ ask: text => panel.context.insertPrompt(text) })
                    }
                }
                Text {
                    visible: !!panel.history
                    Layout.topMargin: 6
                    text: qsTr("Recent scans")
                    color: Theme.text
                    font.weight: Font.DemiBold
                }
                Loader {
                    active: !!panel.history
                    Layout.fillWidth: true
                    sourceComponent: panel.history && panel.history.table && panel.history.table.rows.length ? historyCard : historyEmpty
                }
            }
        }
    }

    Component {
        id: historyCard
        BecCard {
            // the last ten are all it asks for, so that there are more needs no badge
            card: Object.assign({}, panel.history, { badges: [] })
            compact: true
        }
    }
    Component {
        id: historyEmpty
        Text {
            text: panel.history ? panel.history.summary : ""
            textFormat: Text.PlainText
            color: Theme.text3
            wrapMode: Text.Wrap
        }
    }
    ConfirmDialog {
        id: confirm
        property string action
        property var scan
        title: qsTr("BEC queue")
        onAccepted: panel.run(action, scan)
    }
}
