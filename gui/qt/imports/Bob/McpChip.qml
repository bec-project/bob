import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Bob.Backend

// An MCP server's name, coloured by its state; clicking one that is not connected connects it again.
BaseButton {
    id: chip

    required property var server
    readonly property string tone: server.tone.split(" ")[0]

    enabled: server.retry
    implicitHeight: 30
    implicitWidth: Math.min(220, chipRow.implicitWidth + 20)
    onClicked: Chat.reconnectMcp(server.name)

    HoverHandler {
        id: hover
    }
    ToolTip.visible: hover.hovered
    ToolTip.text: server.detail
    ToolTip.delay: 300
    Accessible.name: server.detail

    background: Rectangle {
        y: 2
        width: chip.width
        height: chip.height - 4
        radius: 13
        color: chip.hovered && chip.enabled ? Theme.surface3 : Theme.surface
        border.color: chip.tone === "error" || chip.tone === "warn" ? Theme.tone(chip.tone) : Theme.border
        FocusRing {
            visible: chip.visualFocus
        }
    }
    contentItem: Item {
        RowLayout {
            id: chipRow
            anchors.centerIn: parent
            width: Math.min(implicitWidth, chip.width - 20)
            spacing: 6
            Dot {
                color: Theme.tone(chip.tone)
                pulse: chip.server.tone.indexOf("pulse") >= 0
            }
            Text {
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: chip.server.name
                color: chip.tone === "error" || chip.tone === "warn" ? Theme.tone(chip.tone) : Theme.text2
                textFormat: Text.PlainText
                font.pixelSize: 12
            }
        }
    }
}
