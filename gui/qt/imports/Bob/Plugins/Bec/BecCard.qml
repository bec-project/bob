import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Bob
import Bob.Backend

// One BEC report card (beccards.h); sections without content are left out. `actions` gives buttons
// on findings, incidents and log records ({ask, showCode, showRecords}); without it they stay out.
// The lists count their items instead of taking them as the model, so that a panel's refresh
// changes what the rows show and leaves the rows, and where a table is scrolled to, alone.
ColumnLayout {
    id: view

    property var card: ({ badges: [], stats: [], findings: [], links: [], lines: [] })
    property bool compact: false
    property var actions

    function toneColor(tone) {
        return tone === "accent" ? Theme.accentText : tone && tone !== "neutral" ? Theme.tone(tone) : Theme.text
    }

    spacing: 10

    Flow {
        visible: !view.compact || view.card.badges.length > 0
        Layout.fillWidth: true
        spacing: 8
        Text {
            visible: !view.compact
            text: view.card.title ?? ""
            textFormat: Text.PlainText
            color: Theme.text
            font.weight: Font.DemiBold
        }
        Repeater {
            model: view.card.badges.length
            delegate: Chip {
                required property int index
                readonly property var badge: view.card.badges[index] ?? { text: "", tone: "" }
                text: badge.text
                tone: badge.tone === "neutral" ? "" : badge.tone
            }
        }
    }
    Text {
        visible: !view.compact && !!view.card.summary
        Layout.fillWidth: true
        text: view.card.summary ?? ""
        textFormat: Text.PlainText
        color: Theme.text2
        wrapMode: Text.Wrap
    }

    // a reading against its limits
    Rectangle {
        visible: !!view.card.gauge
        Layout.fillWidth: true
        implicitHeight: gauge.implicitHeight + 20
        radius: Theme.radiusSmall
        color: Theme.surface2
        ColumnLayout {
            id: gauge
            x: 12
            y: 10
            width: parent.width - 24
            spacing: 4
            readonly property var info: view.card.gauge ?? {}
            RowLayout {
                spacing: 10
                Text {
                    text: gauge.info.value ?? ""
                    textFormat: Text.PlainText
                    color: Theme.text
                    font.pixelSize: 20
                    font.weight: Font.DemiBold
                }
                Text {
                    Layout.fillWidth: true
                    text: gauge.info.label ?? ""
                    textFormat: Text.PlainText
                    color: Theme.text3
                    elide: Text.ElideRight
                }
                Text {
                    text: gauge.info.age ?? ""
                    textFormat: Text.PlainText
                    color: Theme.text3
                    font.pixelSize: 12
                }
            }
            Item {
                visible: (gauge.info.fraction ?? -1) >= 0
                Layout.fillWidth: true
                Layout.topMargin: 6
                implicitHeight: 14
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width
                    height: 6
                    radius: 3
                    color: Theme.surface3
                }
                Rectangle {
                    x: Math.max(0, parent.width * (gauge.info.fraction ?? 0) - 2)
                    width: 4
                    height: 14
                    radius: 2
                    color: gauge.info.tone === "warn" ? Theme.warn : Theme.accent
                }
            }
            RowLayout {
                visible: (gauge.info.fraction ?? -1) >= 0
                Layout.fillWidth: true
                Text { text: gauge.info.low ?? ""; textFormat: Text.PlainText; color: Theme.text3; font.pixelSize: 11 }
                Item { Layout.fillWidth: true }
                Text { text: qsTr("limits"); color: Theme.text3; font.pixelSize: 11 }
                Item { Layout.fillWidth: true }
                Text { text: gauge.info.high ?? ""; textFormat: Text.PlainText; color: Theme.text3; font.pixelSize: 11 }
            }
        }
    }

    Flow {
        visible: view.card.stats.length > 0
        Layout.fillWidth: true
        spacing: 8
        Repeater {
            model: view.card.stats.length
            delegate: Rectangle {
                required property int index
                readonly property var stat: view.card.stats[index] ?? { label: "", value: "" }
                implicitWidth: Math.max(72, statColumn.implicitWidth + 20)
                implicitHeight: statColumn.implicitHeight + 12
                radius: Theme.radiusSmall
                color: Theme.surface2
                Column {
                    id: statColumn
                    x: 10
                    y: 6
                    Text {
                        text: stat.value
                        textFormat: Text.PlainText
                        color: view.toneColor(stat.tone)
                        font.pixelSize: 15
                        font.weight: Font.DemiBold
                    }
                    Text {
                        text: stat.label
                        textFormat: Text.PlainText
                        color: Theme.text3
                        font.pixelSize: 11
                    }
                }
            }
        }
    }

    Repeater {
        model: view.card.findings.length
        delegate: Rectangle {
            id: finding
            required property int index
            readonly property var info: view.card.findings[index] ?? { tone: "", text: "", next: "" }
            Layout.fillWidth: true
            implicitHeight: findingColumn.implicitHeight + 14
            radius: 4
            color: Theme.surface2
            Rectangle {
                width: 3
                height: parent.height
                color: Theme.tone(finding.info.tone)
            }
            ColumnLayout {
                id: findingColumn
                x: 12
                y: 7
                width: parent.width - 22
                spacing: 2
                Text {
                    Layout.fillWidth: true
                    text: finding.info.text
                    textFormat: Text.PlainText
                    color: Theme.text
                    font.pixelSize: 13
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    visible: finding.info.next !== ""
                    spacing: 6
                    // both beside the button's own line
                    Text {
                        Layout.alignment: Qt.AlignTop
                        topPadding: ask.visible ? 6 : 0
                        text: qsTr("Next:")
                        color: Theme.text3
                        font.pixelSize: 12
                    }
                    Text {
                        Layout.alignment: Qt.AlignTop
                        Layout.fillWidth: true
                        Layout.maximumWidth: Math.ceil(implicitWidth)
                        topPadding: ask.visible ? 6 : 0
                        text: finding.info.next
                        textFormat: Text.PlainText
                        color: Theme.text3
                        font.family: Theme.mono
                        font.pixelSize: 12
                        wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                    }
                    AppButton {
                        id: ask
                        visible: !!view.actions && !!view.actions.ask
                        Layout.alignment: Qt.AlignTop
                        text: qsTr("Ask")
                        small: true
                        variant: "ghost"
                        onClicked: view.actions.ask(qsTr("Run %1 and tell me what it shows.").arg(finding.info.next))
                    }
                }
            }
        }
    }

    BecIncidents {
        visible: !!view.card.incidents
        Layout.fillWidth: true
        incidents: view.card.incidents ?? []
        actions: view.actions
    }
    BecLogRecords {
        visible: !!view.card.records
        Layout.fillWidth: true
        records: view.card.records ?? []
        actions: view.actions
    }
    BecTraceback {
        visible: !!view.card.frames
        Layout.fillWidth: true
        frames: view.card.frames ?? []
        exceptions: view.card.exceptions ?? []
    }

    // a table: its cells wrap to fit the card; one that is too wide even so scrolls sideways
    Rectangle {
        visible: !!view.card.table && view.card.table.rows.length > 0
        Layout.fillWidth: true
        implicitHeight: Math.min(340, table.implicitHeight) + (note.visible ? note.implicitHeight : 0) + 2
        radius: Theme.radiusSmall
        color: "transparent"
        border.color: Theme.border
        clip: true
        Flickable {
            id: tableView
            x: 1
            y: 1
            width: parent.width - 2
            height: Math.min(340, table.implicitHeight)
            contentWidth: table.Layout.minimumWidth > width ? table.implicitWidth : width
            contentHeight: table.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.horizontal: ScrollBar {}
            ScrollBar.vertical: ScrollBar {}
            GridLayout {
                id: table
                readonly property var content: view.card.table ?? { columns: [], rows: [] }
                width: tableView.contentWidth
                columns: Math.max(1, content.columns.length)
                columnSpacing: 0
                rowSpacing: 0
                Repeater {
                    model: table.content.columns
                    delegate: Rectangle {
                        required property string modelData
                        Layout.fillWidth: true
                        Layout.minimumWidth: implicitWidth
                        implicitWidth: headText.implicitWidth + 20
                        implicitHeight: headText.implicitHeight + 12
                        color: Theme.surface2
                        Text {
                            id: headText
                            x: 10
                            anchors.verticalCenter: parent.verticalCenter
                            text: modelData
                            textFormat: Text.PlainText
                            color: Theme.text3
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                        }
                    }
                }
                Repeater {
                    // the cells in reading order
                    model: table.content.rows.length * table.content.columns.length
                    delegate: Rectangle {
                        required property int index
                        readonly property var cell: (table.content.rows[Math.floor(index / table.columns)] ?? [])[index % table.columns]
                                                    ?? { text: "", tone: "" }
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.minimumWidth: Math.min(130, implicitWidth)
                        implicitWidth: Math.min(420, cellText.implicitWidth + 20)
                        implicitHeight: cellText.implicitHeight + 10
                        color: "transparent"
                        Rectangle {
                            width: parent.width
                            height: 1
                            color: Theme.border
                        }
                        Text {
                            id: cellText
                            x: 10
                            y: 5
                            width: parent.width - 20
                            text: cell.text
                            textFormat: Text.PlainText
                            color: view.toneColor(cell.tone)
                            font.pixelSize: 12
                            wrapMode: Text.Wrap
                        }
                    }
                }
            }
        }
        Text {
            id: note
            visible: !!view.card.table && !!view.card.table.note
            anchors.bottom: parent.bottom
            width: parent.width
            leftPadding: 10
            topPadding: 5
            bottomPadding: 5
            text: view.card.table ? view.card.table.note : ""
            textFormat: Text.PlainText
            color: Theme.text3
            font.pixelSize: 12
        }
    }

    // log lines (bec_logs)
    Rectangle {
        visible: view.card.lines.length > 0
        Layout.fillWidth: true
        implicitHeight: Math.min(300, lines.implicitHeight + 2)
        radius: Theme.radiusSmall
        color: "transparent"
        border.color: Theme.border
        clip: true
        Flickable {
            anchors.fill: parent
            anchors.margins: 1
            contentHeight: lines.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            interactive: contentHeight > height
            Column {
                id: lines
                width: parent.width
                Repeater {
                    model: view.card.lines.length
                    delegate: Column {
                        required property int index
                        readonly property var line: view.card.lines[index] ?? { text: "", tone: "", meta: "" }
                        width: lines.width
                        topPadding: 4
                        bottomPadding: 4
                        leftPadding: 10
                        rightPadding: 10
                        Text {
                            width: parent.width - 20
                            text: line.text
                            textFormat: Text.PlainText
                            color: view.toneColor(line.tone)
                            font.family: Theme.mono
                            font.pixelSize: 12
                            wrapMode: Text.WrapAnywhere
                        }
                        Text {
                            width: parent.width - 20
                            text: line.meta
                            textFormat: Text.PlainText
                            color: Theme.text3
                            font.family: Theme.mono
                            font.pixelSize: 11
                            wrapMode: Text.Wrap
                        }
                    }
                }
            }
        }
    }

    // code, with a copy button
    ColumnLayout {
        visible: !!view.card.code
        Layout.fillWidth: true
        spacing: 4
        readonly property var code: view.card.code ?? { label: "", text: "" }
        Text {
            Layout.fillWidth: true
            text: parent.code.label
            textFormat: Text.PlainText
            color: Theme.text3
            font.pixelSize: 11
            wrapMode: Text.WrapAnywhere
        }
        Item {
            Layout.fillWidth: true
            implicitHeight: codeLines.visible ? codeLines.implicitHeight : codeBox.implicitHeight
            BecCodeLines {
                id: codeLines
                visible: /^\s*>?\s*\d+\|/.test(parent.parent.code.text)
                width: parent.width
                code: parent.parent.code.text
            }
            CodeBlock {
                id: codeBox
                visible: !codeLines.visible
                width: parent.width
                text: parent.parent.code.text
            }
        }
    }

    Repeater {
        model: view.card.links
        delegate: BaseButton {
            id: link
            required property var modelData
            Layout.fillWidth: true
            horizontalPadding: 10
            verticalPadding: 8
            enabled: !!modelData.url
            text: modelData.title
            tip: modelData.url
            onClicked: Desktop.openExternal(modelData.url)
            HoverHandler {
                cursorShape: link.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
            }
            background: Rectangle {
                radius: Theme.radiusSmall
                color: "transparent"
                border.color: link.hovered && link.enabled ? Theme.accent : Theme.border
                FocusRing {
                    visible: link.visualFocus
                }
            }
            contentItem: ColumnLayout {
                spacing: 2
                Text {
                    Layout.fillWidth: true
                    text: link.text
                    textFormat: Text.PlainText
                    color: Theme.accentText
                    font.weight: Font.Medium
                    wrapMode: Text.Wrap
                }
                Text {
                    visible: !!link.modelData.subtitle
                    Layout.fillWidth: true
                    text: link.modelData.subtitle
                    textFormat: Text.PlainText
                    color: Theme.text3
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                }
                Text {
                    visible: !!link.modelData.snippet
                    Layout.fillWidth: true
                    text: link.modelData.snippet
                    textFormat: Text.PlainText
                    color: Theme.text3
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                }
            }
        }
    }
}
