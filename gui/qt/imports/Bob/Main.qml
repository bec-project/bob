import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Bob.Backend

// The app's one window: the connect screen until a bob is connected, then the chat.
ApplicationWindow {
    id: window

    width: 1280
    height: 840
    minimumWidth: 720
    minimumHeight: 480
    visible: true
    title: "bob"
    color: Theme.bg
    font.pixelSize: Theme.fontSize
    onActiveFocusItemChanged: {
        // a closing dialog gives the keyboard to the window when the one that had it is gone
        if (activeFocusItem === contentItem)
            content.focus = true
        else if ([Qt.TabFocusReason, Qt.BacktabFocusReason].includes(activeFocusItem?.focusReason))
            reveal(activeFocusItem)
    }

    // What was typed to connect by hand outlives the connect screen until it worked.
    property string typedConnection
    property string typedPassword
    Connections {
        target: Chat
        function onPhaseChanged() {
            if (Chat.phase === "ready")
                window.typedConnection = window.typedPassword = ""
        }
    }

    // Scrolls every area around a control until the control is in view.
    function reveal(control) {
        for (let area = control.parent; area; area = area.parent) {
            if (!(area instanceof Flickable) || control.height + 16 > area.height)
                continue
            const above = control.mapToItem(area, 0, 0).y - 8
            const below = above + control.height + 16 - area.height
            const start = area.originY - area.topMargin
            const end = area.originY + area.contentHeight + area.bottomMargin - area.height
            if (above < 0 || below > 0)
                area.contentY = Math.max(start, Math.min(end, area.contentY + (above < 0 ? above : below)))
        }
    }

    palette {
        window: Theme.bg
        windowText: Theme.text
        base: Theme.surface
        alternateBase: Theme.surface2
        text: Theme.text
        button: Theme.surface
        buttonText: Theme.text
        brightText: "#ffffff"
        highlight: Theme.accentFill
        highlightedText: "#ffffff"
        placeholderText: Theme.text3
        toolTipBase: Theme.surface
        toolTipText: Theme.text
        light: Theme.surface2
        midlight: Theme.surface3
        // the scroll bars, and one while it is dragged
        mid: Theme.text3
        dark: Theme.text2
        shadow: Theme.shadow
        link: Theme.accentText
    }

    Loader {
        id: content
        anchors.fill: parent
        focus: true
        // Every tooltip in the app is this shared one. It shows names, paths and errors as they are,
        // never as markup.
        Component.onCompleted: {
            const tip = ToolTip.toolTip
            const text = tip.contentItem as Text
            text.textFormat = Text.PlainText
            tip.palette.dark = Qt.binding(() => Theme.borderStrong)
        }
        sourceComponent: {
            switch (Chat.phase) {
            case "ready": return chat
            case "starting": return joining
            case "connecting": return connecting
            default: return connect
            }
        }
    }

    Component {
        id: chat
        ChatView {
            onSettingsRequested: settings.open()
        }
    }
    Component {
        id: connect
        ConnectScreen {
            connectionText: window.typedConnection
            password: window.typedPassword
            onConnectionTextChanged: window.typedConnection = connectionText
            onPasswordChanged: window.typedPassword = password
        }
    }
    Component {
        id: joining
        Working {
            text: Bob.state === "joining"
                ? qsTr("Joining your bob, or starting it with %1…").arg(Desktop.fileName(Bob.status.config))
                : qsTr("Joining your bob…")
            AppButton {
                text: qsTr("Cancel")
                small: true
                variant: "ghost"
                onClicked: Chat.leaveBob()
            }
        }
    }
    Component {
        id: connecting
        Working {
            text: qsTr("Connecting…")
            AppButton {
                text: qsTr("Cancel")
                small: true
                variant: "ghost"
                onClicked: Chat.disconnect()
            }
        }
    }

    SettingsDialog {
        id: settings
        objectName: "settings"
    }
    RestartDialog {}
}
