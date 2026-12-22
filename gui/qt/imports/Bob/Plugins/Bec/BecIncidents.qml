import QtQuick
import QtQuick.Layouts
import Bob

// Problems in BEC's log, grouped into incidents (bec_log_analysis): what happened, its likely
// cause, what to try, where it was raised, and the records around it.
ColumnLayout {
    id: view

    property var incidents: []
    property var actions
    // the incidents whose records are open, by key: a refresh can move them
    property var opened: ({})
    readonly property var blank: ({ key: "", ref: "", title: "", tone: "", count: 0, when: "", message: "", likelyCause: "", suggestion: "",
                                    services: [], devices: [], scan: "", related: [], context: [] })

    spacing: 8

    Text {
        visible: view.incidents.length === 0
        text: qsTr("No incidents.")
        color: Theme.text3
    }
    Repeater {
        model: view.incidents.length
        delegate: Rectangle {
            id: incident
            required property int index
            readonly property var info: view.incidents[index] ?? view.blank
            readonly property bool open: !!view.opened[info.key]
            Layout.fillWidth: true
            implicitHeight: column.implicitHeight + 16
            radius: Theme.radiusSmall
            color: Theme.surface
            border.color: Theme.border
            Rectangle {
                width: 3
                height: parent.height
                radius: 1
                color: Theme.tone(incident.info.tone)
            }
            ColumnLayout {
                id: column
                x: 12
                y: 8
                width: parent.width - 22
                spacing: 4
                RowLayout {
                    spacing: 6
                    Text {
                        text: incident.info.ref
                        textFormat: Text.PlainText
                        color: Theme.text3
                        font.family: Theme.mono
                        font.pixelSize: 12
                    }
                    Text {
                        Layout.fillWidth: true
                        text: incident.info.title
                        textFormat: Text.PlainText
                        color: Theme.text
                        font.weight: Font.DemiBold
                        font.pixelSize: 13
                        elide: Text.ElideRight
                    }
                    Chip {
                        visible: incident.info.count > 1
                        text: "×" + incident.info.count
                    }
                    Text {
                        text: incident.info.when
                        textFormat: Text.PlainText
                        color: Theme.text3
                        font.pixelSize: 12
                    }
                }
                Text {
                    Layout.fillWidth: true
                    text: incident.info.message
                    textFormat: Text.PlainText
                    color: Theme.text2
                    font.family: Theme.mono
                    font.pixelSize: 12
                    wrapMode: Text.WrapAnywhere
                    maximumLineCount: 6
                    elide: Text.ElideRight
                }
                Text {
                    visible: !!incident.info.origin
                    Layout.fillWidth: true
                    text: incident.info.origin
                          ? qsTr("raised at %1").arg(incident.info.origin.where)
                            + (incident.info.origin.code ? "\n" + incident.info.origin.code : "")
                          : ""
                    textFormat: Text.PlainText
                    color: Theme.text3
                    font.family: Theme.mono
                    font.pixelSize: 12
                    wrapMode: Text.WrapAnywhere
                }
                Advice {
                    label: qsTr("Likely cause")
                    text: incident.info.likelyCause
                }
                Advice {
                    label: qsTr("Try")
                    text: incident.info.suggestion
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: 6
                    Repeater {
                        model: incident.info.services
                        delegate: Chip { required property string modelData; text: modelData }
                    }
                    Repeater {
                        model: incident.info.devices
                        delegate: Chip { required property string modelData; text: modelData; tone: "info" }
                    }
                    Chip {
                        visible: incident.info.scan !== ""
                        text: qsTr("scan %1").arg(incident.info.scan)
                    }
                    Text {
                        visible: incident.info.related.length > 0
                        text: qsTr("with %1").arg(incident.info.related.join(", "))
                        textFormat: Text.PlainText
                        color: Theme.text3
                        font.pixelSize: 12
                    }
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: 6
                    AppButton {
                        visible: !!view.actions && !!view.actions.ask
                        text: qsTr("Ask about it")
                        small: true
                        onClicked: view.actions.ask(qsTr("Explain BEC log incident %1 (%2, first record %3) and suggest a fix.")
                            .arg(incident.info.ref).arg(incident.info.title)
                            .arg(incident.info.firstId !== undefined ? incident.info.firstId : "?"))
                    }
                    AppButton {
                        visible: incident.info.tracebackRecord !== undefined && !!view.actions && !!view.actions.showCode
                        text: qsTr("Show code")
                        small: true
                        onClicked: view.actions.showCode(incident.info.tracebackRecord)
                    }
                    AppButton {
                        visible: incident.info.firstId !== undefined && !!view.actions && !!view.actions.showRecords
                        text: qsTr("Show records")
                        small: true
                        onClicked: view.actions.showRecords(incident.info.firstId)
                    }
                    AppButton {
                        visible: incident.info.context.length > 0
                        text: incident.open ? qsTr("Hide") : qsTr("Records around it")
                        iconName: "chevron"
                        small: true
                        variant: "ghost"
                        onClicked: view.opened = Object.assign({}, view.opened, { [incident.info.key]: !incident.open })
                    }
                }
                BecLogRecords {
                    visible: incident.open
                    Layout.fillWidth: true
                    records: incident.info.context
                    actions: view.actions
                }
            }
        }
    }

    component Advice: RowLayout {
        property alias label: label.text
        property alias text: body.text
        visible: text !== ""
        spacing: 6
        Text {
            id: label
            Layout.alignment: Qt.AlignTop
            color: Theme.text
            font.pixelSize: 13
            font.weight: Font.DemiBold
        }
        Text {
            id: body
            Layout.fillWidth: true
            textFormat: Text.PlainText
            color: Theme.text
            font.pixelSize: 13
            wrapMode: Text.Wrap
        }
    }
}
