import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Bob

// Every BEC device of the server; a click reads it (bec_device_read).
Item {
    id: panel

    property var context
    property var devices: []
    property string summary
    property string summaryTone
    property string error
    property bool loading: false
    // Counts the loads: only the latest one's answers are shown
    property int loads: 0
    property string selected
    property var reading: ({})
    // Counts the readings, for the same reason
    property int reads: 0
    readonly property var shown: {
        const needle = filter.text.trim().toLowerCase()
        return needle ? devices.filter(d => d.name.toLowerCase().indexOf(needle) !== -1
                                       || (d.device_class || "").toLowerCase().indexOf(needle) !== -1)
                      : devices
    }

    function load() {
        const mine = ++loads
        loading = true
        error = ""
        bec.callResult("bec_ping", {}, (ping, failed) => {
            if (mine !== loads)
                return
            summary = failed ? qsTr("No answer from BEC") : ping.summary
            summaryTone = failed || ping.ok === false ? "error" : "ok"
            // the server may still list the devices it knew
            if (failed)
                error = failed
        })
        const all = []
        const page = offset => bec.callResult("bec_devices", { limit: 500, offset: offset }, (result, failed) => {
            if (mine !== loads)
                return
            if (failed) {
                error = failed
                loading = false
                return
            }
            const data = result.data || {}
            for (const device of data.devices || [])
                all.push(device)
            if (typeof data.next_offset === "number" && all.length < 5000) {
                page(data.next_offset)
                return
            }
            devices = all
            loading = false
        })
        page(0)
    }
    function read(device) {
        const mine = ++reads
        selected = device
        reading = { device: device, busy: true }
        bec.callResult("bec_device_read", { device: device }, (result, failed) => {
            if (mine !== reads)
                return
            reading = failed ? { device: device, busy: false, error: failed }
                             : { device: device, busy: false, card: BecCards.buildCard("bec_device_read", result) }
        })
    }

    BecServer {
        id: bec
        server: panel.context ? panel.context.server : null
        onServerChanged: panel.load()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 8
            Layout.topMargin: 6
            Layout.bottomMargin: 6
            spacing: 8
            Spinner {
                visible: panel.loading
            }
            Dot {
                visible: !panel.loading
                color: panel.summaryTone === "error" ? Theme.error : panel.summaryTone === "ok" ? Theme.ok : Theme.text3
            }
            Text {
                Layout.fillWidth: true
                text: panel.summary || qsTr("Connecting…")
                textFormat: Text.PlainText
                color: Theme.text2
                font.pixelSize: 12
                elide: Text.ElideRight
            }
            IconButton {
                iconName: "refresh"
                iconSize: 14
                tip: qsTr("Reload devices")
                enabled: !panel.loading
                onClicked: panel.load()
            }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }
        AppTextField {
            id: filter
            Layout.fillWidth: true
            Layout.margins: 10
            implicitHeight: 30
            placeholderText: panel.devices.length ? qsTr("Filter %1 devices").arg(panel.devices.length) : qsTr("Filter devices")
        }
        Text {
            visible: panel.error !== ""
            Layout.fillWidth: true
            Layout.margins: 14
            text: panel.error
            textFormat: Text.PlainText
            color: Theme.error
            font.pixelSize: 13
            wrapMode: Text.Wrap
        }
        Text {
            visible: !panel.loading && !panel.error && panel.devices.length > 0 && panel.shown.length === 0
            Layout.margins: 14
            text: qsTr("No device matches “%1”.").arg(filter.text)
            textFormat: Text.PlainText
            color: Theme.text3
            font.pixelSize: 13
        }
        Text {
            visible: !panel.loading && !panel.error && panel.devices.length === 0
            Layout.margins: 14
            text: qsTr("BEC has no devices loaded.")
            color: Theme.text3
            font.pixelSize: 13
        }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            // the count, so that the list keeps its place when it is read again
            model: panel.shown.length
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            // one stop for Tab: the arrows go through the devices, Enter reads one
            activeFocusOnTab: true
            highlightMoveDuration: 0
            Keys.onReturnPressed: currentItem?.toggle()
            Keys.onEnterPressed: currentItem?.toggle()
            delegate: ColumnLayout {
                id: row
                required property int index
                readonly property var info: panel.shown[index] ?? { name: "" }
                readonly property bool open: panel.selected !== "" && panel.selected === info.name
                function toggle() {
                    if (open)
                        panel.selected = ""
                    else
                        panel.read(info.name)
                }
                width: list.width
                spacing: 0
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: 30
                    color: row.open ? Theme.accentSoft : rowHover.hovered ? Theme.surface2 : "transparent"
                    Accessible.role: Accessible.ListItem
                    Accessible.name: row.info.name
                    Accessible.onPressAction: row.toggle()
                    FocusRing {
                        anchors.margins: 1
                        visible: row.ListView.isCurrentItem && row.ListView.view.activeFocus
                    }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 12
                        spacing: 8
                        Dot {
                            color: row.info.enabled === false ? Theme.warn : Theme.ok
                        }
                        Text {
                            Layout.fillWidth: true
                            text: row.info.name
                            textFormat: Text.PlainText
                            color: Theme.text
                            font.family: Theme.mono
                            font.pixelSize: 12
                            elide: Text.ElideRight
                        }
                        Text {
                            text: row.info.type ?? ""
                            textFormat: Text.PlainText
                            color: Theme.text3
                            font.pixelSize: 12
                        }
                    }
                    HoverHandler {
                        id: rowHover
                        cursorShape: Qt.PointingHandCursor
                    }
                    TapHandler {
                        onTapped: row.toggle()
                    }
                    ToolTip.visible: rowHover.hovered && !!row.info.device_class
                    ToolTip.text: row.info.device_class ?? ""
                    ToolTip.delay: 600
                }
                ColumnLayout {
                    visible: row.open && panel.reading.device === row.info.name
                    Layout.fillWidth: true
                    Layout.margins: 12
                    spacing: 8
                    RowLayout {
                        visible: !!panel.reading.busy
                        spacing: 8
                        Spinner {}
                        Text { text: qsTr("Reading %1…").arg(row.info.name); textFormat: Text.PlainText; color: Theme.text3; font.pixelSize: 13 }
                    }
                    Text {
                        visible: !!panel.reading.error
                        Layout.fillWidth: true
                        text: panel.reading.error ?? ""
                        textFormat: Text.PlainText
                        color: Theme.error
                        font.pixelSize: 13
                        wrapMode: Text.Wrap
                    }
                    Loader {
                        active: row.open && !!panel.reading.card
                        Layout.fillWidth: true
                        sourceComponent: BecCard {
                            card: panel.reading.card
                            compact: true
                        }
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: 6
                        AppButton {
                            text: qsTr("Read again")
                            small: true
                            enabled: !panel.reading.busy
                            onClicked: panel.read(row.info.name)
                        }
                        AppButton {
                            text: qsTr("Ask about it")
                            small: true
                            onClicked: panel.context.insertPrompt(qsTr("What is the state of %1? ").arg(row.info.name))
                        }
                        AppButton {
                            text: qsTr("Diagnose")
                            small: true
                            onClicked: panel.context.insertPrompt(qsTr("Diagnose the device %1.").arg(row.info.name))
                        }
                    }
                }
            }
        }
    }
}
