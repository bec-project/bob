import QtQuick
import QtQuick.Layouts
import Bob.Backend

// OpenCode asks before a shell command, an edit or a tool marked `ask`: allow once, always, or reject.
// A new request leaves the keyboard where it is: an Enter meant for something else allows nothing.
RequestCard {
    id: card

    required property var request
    // the answer is on its way
    required property bool answering
    // the keys that allow this request once, on the oldest request only (see Requests.qml)
    property string shortcut: ""
    // how the plugin serving the tool's MCP server words the request, if one does
    readonly property var custom: {
        PluginRegistry.revision
        return PluginRegistry.enabled.length ? PluginRegistry.permissionView(request) ?? {} : {}
    }

    RowLayout {
        spacing: 8
        Icon {
            name: "shield"
            color: Theme.warn
        }
        Text {
            Layout.fillWidth: true
            text: card.custom.title ?? card.request.title
            color: Theme.text
            textFormat: Text.PlainText
            font.pixelSize: 14
            font.weight: Font.DemiBold
            wrapMode: Text.Wrap
        }
    }
    Text {
        Layout.fillWidth: true
        text: (card.request.tool ? qsTr("Tool %1").arg(card.request.tool)
                                 : qsTr("Permission %1").arg(card.request.permission))
              + (card.request.subAgent ? qsTr(" · asked by a sub-agent") : "")
        textFormat: Text.PlainText
        color: Theme.text3
        font.pixelSize: 13
        elide: Text.ElideRight
    }
    // a plugin's own view of the request
    Loader {
        active: !!card.custom.body
        visible: active
        Layout.fillWidth: true
        sourceComponent: card.custom.body ? card.custom.body.component : null
        onLoaded: {
            const properties = card.custom.body.properties || {}
            for (const key in properties)
                item[key] = properties[key]
        }
    }
    Rectangle {
        visible: !card.custom.body && (card.custom.text ?? card.request.detail) !== ""
        Layout.fillWidth: true
        implicitHeight: Math.min(200, detail.implicitHeight + 16)
        radius: Theme.radiusSmall
        color: Theme.surface2
        ScrollArea {
            anchors.fill: parent
            anchors.margins: 8
            anchors.rightMargin: 0
            contentHeight: detail.implicitHeight
            SelectableText {
                id: detail
                width: parent.width - 10
                text: card.custom.text ?? card.request.detail
                wrapMode: TextEdit.WrapAtWordBoundaryOrAnywhere
                font.family: Theme.mono
                font.pixelSize: 12
            }
        }
    }
    RowLayout {
        Layout.topMargin: 4
        spacing: 8
        AppButton {
            text: qsTr("Allow once")
            variant: "primary"
            enabled: !card.answering
            onClicked: Chat.replyPermission(card.request.id, "once")
        }
        AppButton {
            visible: card.request.always.length > 0
            text: qsTr("Always allow")
            enabled: !card.answering
            onClicked: Chat.replyPermission(card.request.id, "always")
        }
        AppButton {
            text: qsTr("Reject")
            variant: "danger"
            enabled: !card.answering
            onClicked: Chat.replyPermission(card.request.id, "reject")
        }
        Text {
            visible: card.shortcut !== ""
            Layout.fillWidth: true
            text: qsTr("%1 allows it once").arg(card.shortcut)
            color: Theme.text3
            font.pixelSize: 12
            elide: Text.ElideRight
        }
    }
    Text {
        visible: card.request.always.length > 0
        Layout.fillWidth: true
        text: card.request.always.includes("*")
            ? qsTr("“Always allow” covers every later %1 request, in all chats, until bob stops.").arg(card.request.permission)
            : qsTr("“Always allow” covers later %1 requests for %2, in all chats, until bob stops.").arg(card.request.permission)
                .arg(card.request.always.join(", "))
        textFormat: Text.PlainText
        color: Theme.text3
        font.pixelSize: 12
        wrapMode: Text.Wrap
    }
}
