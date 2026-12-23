import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Bob.Backend

// One chat in the list. Double-click (or the pencil) renames it; the buttons float over the end of
// the row, so showing them changes neither its height nor its layout.
FocusScope {
    id: row

    required property int index
    required property string sessionId
    required property string title
    required property double updated
    required property bool busy
    required property bool waiting
    readonly property bool active: sessionId === Chat.currentId
    property bool editing: false

    signal deleteRequested(string id, string title)

    // the list gives the keyboard to its current row whenever a chat moves past it
    onEditingChanged: if (editing) ListView.view.currentIndex = index
    onIndexChanged: if (editing) Qt.callLater(follow)

    function open() {
        Chat.selectSession(sessionId)
    }
    function follow() {
        ListView.view.positionViewAtIndex(index, ListView.Contain)
    }

    implicitHeight: 34
    Accessible.role: Accessible.ListItem
    Accessible.name: title || qsTr("Untitled")
    Accessible.selected: active
    Accessible.onPressAction: open()

    HoverHandler {
        id: hover
    }
    TapHandler {
        enabled: !row.editing
        onTapped: row.open()
        onDoubleTapped: row.editing = true
    }

    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusSmall
        color: row.active ? Theme.surface : hover.hovered ? Theme.surface3 : "transparent"
        border.width: row.active ? 1 : 0
        border.color: Theme.border
        FocusRing {
            anchors.margins: 0
            visible: row.ListView.isCurrentItem && row.ListView.view.activeFocus && !row.editing
        }
    }

    RowLayout {
        visible: !row.editing
        anchors.fill: parent
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        spacing: 8
        Dot {
            visible: row.waiting
            color: Theme.warn
            pulse: true
            ToolTip.visible: dotHover.hovered
            ToolTip.text: qsTr("Waiting for your answer")
            HoverHandler {
                id: dotHover
            }
        }
        Spinner {
            visible: row.busy && !row.waiting
            size: 12
        }
        Text {
            Layout.fillWidth: true
            text: row.title || qsTr("Untitled")
            textFormat: Text.PlainText
            color: Theme.text
            font.pixelSize: 14
            elide: Text.ElideRight
            HoverHandler {
                id: titleHover
            }
            ToolTip.visible: titleHover.hovered && !!row.title
            ToolTip.text: row.title
            ToolTip.delay: 800
        }
        Text {
            // under the buttons while they show
            opacity: hover.hovered ? 0 : 1
            text: {
                Clock.now
                return Desktop.relativeTime(row.updated)
            }
            color: Theme.text3
            font.pixelSize: 12
        }
    }

    Rectangle {
        visible: hover.hovered && !row.editing
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: actions.implicitWidth + 20
        radius: Theme.radiusSmall
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: "transparent" }
            GradientStop { position: 14 / (actions.implicitWidth + 20); color: row.active ? Theme.surface : Theme.surface3 }
        }
        Row {
            id: actions
            anchors.right: parent.right
            anchors.rightMargin: 4
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            IconButton {
                box: 22
                iconName: "edit"
                iconSize: 14
                tip: qsTr("Rename")
                onClicked: row.editing = true
            }
            IconButton {
                box: 22
                iconName: "trash"
                iconSize: 14
                tip: qsTr("Delete")
                onClicked: row.deleteRequested(row.sessionId, row.title)
            }
        }
    }

    TextField {
        id: editor
        visible: row.editing
        anchors.fill: parent
        anchors.margins: 4
        text: row.title
        color: Theme.text
        font.pixelSize: 14
        leftPadding: 6
        background: Rectangle {
            radius: 4
            color: Theme.surface
            border.color: Theme.accent
        }
        onVisibleChanged: {
            if (visible) {
                text = row.title
                forceActiveFocus()
                selectAll()
            }
        }
        onAccepted: {
            row.editing = false
            if (text.trim() && text !== row.title)
                Chat.renameSession(row.sessionId, text.trim())
        }
        // another window in front only interrupts it
        onActiveFocusChanged: {
            if (!activeFocus && Window.active)
                focus = row.editing = false
        }
        // what the field does not use would go to the chat list
        Keys.priority: Keys.AfterItem
        Keys.onEscapePressed: row.editing = false
        Keys.onPressed: event => event.accepted = [Qt.Key_Return, Qt.Key_Enter, Qt.Key_Up, Qt.Key_Down].includes(event.key)
    }
}
