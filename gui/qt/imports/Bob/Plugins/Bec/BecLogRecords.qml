import QtQuick
import QtQuick.Layouts
import Bob

// Log records (bec_log_range), with their tracebacks. *Show code* shows the code in a panel whose
// server runs in code mode, and asks for it in the chat.
ColumnLayout {
    id: view

    property var records: []
    property var actions

    spacing: 0

    Repeater {
        model: view.records.length
        delegate: ColumnLayout {
            id: record
            required property int index
            readonly property var info: view.records[index] ?? { time: "", level: "", tone: "", service: "", message: "" }
            Layout.fillWidth: true
            Layout.bottomMargin: 6
            spacing: 2
            RowLayout {
                spacing: 6
                Text {
                    visible: record.info.id !== undefined
                    text: "#" + record.info.id
                    textFormat: Text.PlainText
                    color: Theme.text3
                    font.pixelSize: 12
                }
                Text {
                    text: record.info.time
                    textFormat: Text.PlainText
                    color: Theme.text3
                    font.pixelSize: 12
                    font.family: Theme.mono
                }
                Chip {
                    text: record.info.level
                    tone: record.info.tone === "neutral" ? "" : record.info.tone
                }
                Text {
                    Layout.fillWidth: true
                    Layout.maximumWidth: Math.ceil(implicitWidth)
                    text: record.info.service
                    textFormat: Text.PlainText
                    color: Theme.text2
                    font.pixelSize: 12
                    elide: Text.ElideRight
                }
                AppButton {
                    visible: !!record.info.traceback && record.info.id !== undefined && !!view.actions
                             && !!view.actions.showCode
                    text: qsTr("Show code")
                    small: true
                    variant: "ghost"
                    onClicked: view.actions.showCode(record.info.id)
                }
            }
            Text {
                Layout.fillWidth: true
                text: record.info.message
                textFormat: Text.PlainText
                color: record.info.tone && record.info.tone !== "neutral" ? Theme.tone(record.info.tone) : Theme.text
                font.family: Theme.mono
                font.pixelSize: 12
                wrapMode: Text.WrapAnywhere
            }
            Text {
                visible: !!record.info.traceback
                Layout.fillWidth: true
                text: record.info.traceback
                      ? record.info.traceback.exception + (record.info.traceback.origin ? qsTr(" at %1").arg(record.info.traceback.origin) : "")
                      : ""
                textFormat: Text.PlainText
                color: Theme.text2
                font.family: Theme.mono
                font.pixelSize: 11
                wrapMode: Text.WrapAnywhere
            }
        }
    }
}
