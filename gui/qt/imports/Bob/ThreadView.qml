import QtQuick
import QtQuick.Controls.Basic
import Bob.Backend

// The open chat. It follows the newest message while the answer grows, until the user scrolls up or
// opens a row; back at the end, or with "Latest", it follows again.
Item {
    id: thread

    property bool following: true

    function follow() {
        if (list.scrolling)
            return
        if (list.toEnd < 1)
            following = true
        if (following)
            list.positionViewAtEnd()
    }
    Connections {
        target: Chat
        function onRowToggled() {
            thread.following = false
        }
    }

    // almost a view up or down, so a line or two stays for the eye
    function turnPage(down) {
        moveBy((down ? 0.9 : -0.9) * list.height)
    }
    function moveBy(distance) {
        const top = list.originY - list.topMargin
        const end = list.contentY + list.toEnd
        following = false
        list.scrolledFrom = list.toEnd
        list.contentY = Math.max(top, Math.min(end, list.contentY + distance))
        Qt.callLater(list.scrolled)
    }

    // Tab can move the chat to the control it reaches (see Main)
    readonly property Item keyboard: Window.activeFocusItem
    onKeyboardChanged: if (list.activeFocus && [Qt.TabFocusReason, Qt.BacktabFocusReason].includes(keyboard.focusReason)) moveBy(0)

    // the arrows scroll the chat while something in it has the keyboard
    Keys.onUpPressed: moveBy(-40)
    Keys.onDownPressed: moveBy(40)

    // another chat opens at its end
    readonly property string sessionId: Chat.currentId
    onSessionIdChanged: {
        following = true
        Qt.callLater(follow)
    }

    ListView {
        id: list

        // the user moves the chat: with the wheel, a touchpad, by dragging it or its scroll bar
        readonly property bool scrolling: moving || bar.pressed
        property real scrolledFrom: 0
        readonly property real toEnd: originY + contentHeight - height - contentY

        function scrolled() {
            if (scrolling)
                return
            const left = toEnd
            thread.following = left < 1 || (left < scrolledFrom && left < 80)
            thread.follow()
        }

        anchors.fill: parent
        model: Chat.thread
        keyNavigationEnabled: false
        currentIndex: -1
        clip: true
        topMargin: 20
        cacheBuffer: 1600
        boundsBehavior: Flickable.StopAtBounds
        reuseItems: false
        ScrollBar.vertical: ScrollBar { id: bar }
        footer: Item { implicitHeight: 32 }

        delegate: Item {
            id: slot
            required property string key
            required property string kind
            required property var item
            required property int index

            width: list.width
            height: content.implicitHeight + content.gap

            ThreadItem {
                id: content
                x: Math.round((slot.width - width) / 2)
                width: Math.min(Theme.column, slot.width - 40)
                key: slot.key
                kind: slot.kind
                item: slot.item
                viewHeight: list.height
            }
        }

        onContentHeightChanged: Qt.callLater(thread.follow)
        onHeightChanged: Qt.callLater(thread.follow)
        onCountChanged: Qt.callLater(thread.follow)
        onScrollingChanged: {
            if (scrolling)
                scrolledFrom = toEnd
            else
                Qt.callLater(scrolled)
        }
    }

    AppButton {
        id: latest
        visible: !thread.following && !list.atYEnd
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 12
        text: qsTr("Latest")
        iconName: "down"
        small: true
        onClicked: {
            thread.following = true
            thread.follow()
        }
        background: Rectangle {
            radius: 13
            color: Theme.surface
            border.color: Theme.border
            FocusRing {
                visible: latest.visualFocus
            }
        }
    }
}
