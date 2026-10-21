import QtQuick
import QtQuick.Layouts
import Bob.Backend

// A new chat: what bob can do, and a few prompts to start with.
Item {
    // the plugins' prompts when any plugin offers some
    readonly property var suggestions: PluginRegistry.suggestions.length ? PluginRegistry.suggestions
        : [qsTr("What can you do?"), qsTr("Which tools do you have, and what is each one for?")]

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(620, parent.width)
        spacing: 14
        Text {
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("What can I help with?")
            color: Theme.text
            font.pixelSize: 20
            font.weight: Font.DemiBold
        }
        Text {
            Layout.alignment: Qt.AlignHCenter
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("The assistant runs in bob's sandbox and works with the tools of its MCP servers.")
            color: Theme.text3
            wrapMode: Text.Wrap
        }
        GridLayout {
            Layout.fillWidth: true
            // as many columns of at least 220 px as fit
            columns: Math.max(1, Math.floor((width + columnSpacing) / (220 + columnSpacing)))
            columnSpacing: 8
            rowSpacing: 8
            Repeater {
                model: suggestions
                delegate: BaseButton {
                    id: suggestion
                    required property string modelData
                    Layout.fillWidth: true
                    padding: 10
                    leftPadding: 12
                    text: modelData
                    onClicked: Chat.send(modelData)
                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }
                    background: Rectangle {
                        radius: Theme.radius
                        color: Theme.surface
                        border.color: suggestion.hovered ? Theme.accent : Theme.border
                        FocusRing {
                            visible: suggestion.visualFocus
                        }
                    }
                    contentItem: Text {
                        text: suggestion.text
                        textFormat: Text.PlainText
                        color: suggestion.hovered ? Theme.text : Theme.text2
                        wrapMode: Text.Wrap
                    }
                }
            }
        }
    }
}
