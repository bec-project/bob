import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Bob.Backend

// The chat list: chats of this bob grouped by day, with search, rename and delete.
Ground {
    id: sidebar

    signal settingsRequested()

    // over the chat, and over the button in its header that hides the list
    property bool floats: false
    property alias maximum: splitter.maximum

    width: splitter.size
    color: Theme.surface2

    // They work while the list is hidden, too. On macOS Qt reads Ctrl as ⌘; Meta, the Control key
    // there, works as well.
    readonly property bool mac: Qt.platform.os === "osx"
    Shortcut {
        id: newChat
        sequences: sidebar.mac ? ["Ctrl+Shift+O", "Meta+Shift+O"] : ["Ctrl+Shift+O"]
        onActivated: Chat.selectSession("")
    }
    Shortcut {
        id: settings
        sequences: sidebar.mac ? ["Ctrl+,", "Meta+,"] : ["Ctrl+,"]
        onActivated: sidebar.settingsRequested()
    }

    Rectangle {
        anchors.right: parent.right
        width: 1
        height: parent.height
        color: Theme.border
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.rightMargin: 1
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 12
            Layout.bottomMargin: 8
            spacing: 8
            Image {
                source: "images/bob.png"
                // the full 128 px image, scaled down smoothly: a 20 px decode is blurry on HiDPI screens
                mipmap: true
                fillMode: Image.PreserveAspectFit
                Layout.preferredWidth: 20
                Layout.preferredHeight: 20
            }
            Text {
                text: "bob"
                color: Theme.text
                font.pixelSize: 15
                font.bold: true
            }
            Item {
                Layout.fillWidth: true
            }
            AppButton {
                text: qsTr("New chat")
                iconName: "plus"
                small: true
                tip: qsTr("New chat (%1)").arg(newChat.nativeText)
                onClicked: Chat.selectSession("")
            }
            IconButton {
                visible: sidebar.floats
                box: 26
                iconName: "x"
                iconSize: 15
                tip: qsTr("Hide the chat list")
                onClicked: Prefs.sidebar = false
            }
        }
        AppTextField {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            Layout.bottomMargin: 8
            implicitHeight: 30
            placeholderText: qsTr("Search chats")
            text: Chat.sessions.query
            onTextChanged: Chat.sessions.query = text
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: Chat.sessions
            leftMargin: 6
            rightMargin: 6
            bottomMargin: 8
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            // one stop for Tab: the arrows go through the chats, Enter opens one
            activeFocusOnTab: true
            highlightMoveDuration: 0
            Keys.onReturnPressed: currentItem?.open()
            Keys.onEnterPressed: currentItem?.open()
            section.property: "group"
            section.delegate: Text {
                required property string section
                width: list.width - 12
                leftPadding: 8
                topPadding: 10
                bottomPadding: 4
                text: section.toUpperCase()
                color: Theme.text3
                font.pixelSize: 11
                font.weight: Font.DemiBold
                font.letterSpacing: 0.4
            }
            delegate: SessionRow {
                width: list.width - 12
                onDeleteRequested: (id, title) => {
                    confirm.sessionId = id
                    confirm.sessionTitle = title
                    confirm.open()
                }
            }

            Text {
                visible: list.count === 0
                anchors.top: parent.top
                anchors.topMargin: 24
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: Chat.sessions.query ? qsTr("No chat matches.") : qsTr("No chats in bob yet.")
                color: Theme.text3
                font.pixelSize: 13
            }
        }

        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: Theme.border
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 8
            Layout.topMargin: 6
            Layout.bottomMargin: 6
            spacing: 8
            Dot {
                color: Chat.stream === "open" ? Theme.ok : Chat.stream === "retrying" ? Theme.warn : Theme.error
                pulse: Chat.stream === "retrying"
            }
            Text {
                id: foot
                Layout.fillWidth: true
                text: {
                    const states = { open: qsTr("Connected"), retrying: qsTr("Reconnecting…"), connecting: qsTr("Connecting…") }
                    let line = states[Chat.stream] ?? qsTr("Offline")
                    if (Chat.connection.name)
                        line += " · " + Chat.connection.name
                    if (Chat.serverVersion)
                        line += " · OpenCode " + Chat.serverVersion
                    return line
                }
                textFormat: Text.PlainText
                color: Theme.text3
                font.pixelSize: 12
                elide: Text.ElideRight
                HoverHandler {
                    id: footHover
                }
                ToolTip.visible: footHover.hovered
                ToolTip.delay: 500
                ToolTip.text: (Chat.connection.url ?? "") + (Chat.streamDetail ? "\n" + Chat.streamDetail : "")
            }
            IconButton {
                iconName: "settings"
                tip: qsTr("Settings (%1)").arg(settings.nativeText)
                onClicked: sidebar.settingsRequested()
            }
        }
    }

    Splitter {
        id: splitter
        key: "sidebar"
        initial: 264
        minimum: 200
        side: "right"
    }

    ConfirmDialog {
        id: confirm
        property string sessionId
        property string sessionTitle
        title: qsTr("Delete this chat?")
        text: qsTr("Delete “%1”? This removes it from bob's history.").arg(sessionTitle)
        confirmText: qsTr("Delete")
        onAccepted: Chat.deleteSession(sessionId)
    }
}
