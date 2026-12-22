import QtQuick
import QtQuick.Layouts
import Bob.Backend

// The chat: the chat list, the open chat with its composer, and the side panels. Below 900 px the
// chat list and the open side panel float over the chat instead of narrowing it, and so does a side
// panel that would leave the chat too little room beside a chat list.
FocusScope {
    id: view

    signal settingsRequested()

    readonly property bool narrow: width < 900
    readonly property int railWidth: 42
    // the chat keeps this much beside the chat list and a side panel
    readonly property int chatMinimum: 400
    readonly property int panelRoom: width - railWidth - chatMinimum - (sidebar.visible ? sidebar.width : 0)
    readonly property bool panelFloats: narrow || panelRoom < 280
    // at most this wide when it floats
    readonly property int floatingWidth: Math.min(340, width)

    // What had the keyboard is gone, hidden or disabled when the area around it has it: the composer
    // takes over.
    focus: true
    readonly property Item keyboard: activeFocus ? Window.activeFocusItem : null
    readonly property bool idle: keyboard !== null && (keyboard === view || !keyboard.visible
        || ((keyboard instanceof ListView || keyboard instanceof Loader) && !keyboard.activeFocusOnTab))
    onIdleChanged: Qt.callLater(handOver)
    function handOver() {
        if (idle)
            composer.takeKeyboard()
    }

    // the page keys scroll the chat, wherever the focus is
    Keys.onPressed: event => {
        event.accepted = event.key === Qt.Key_PageUp || event.key === Qt.Key_PageDown
        if (event.accepted)
            thread.turnPage(event.key === Qt.Key_PageDown)
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        // the chat list's place, when there is room for it
        Item {
            visible: sidebar.visible && !view.narrow
            Layout.fillHeight: true
            Layout.preferredWidth: sidebar.width
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            Header {
                Layout.fillWidth: true
            }
            // the broker ended the lease on the bob this window uses
            Banner {
                visible: Chat.lostReason !== ""
                Layout.fillWidth: true
                text: Chat.lostReason
                AppButton {
                    text: qsTr("Join again")
                    small: true
                    onClicked: Chat.joinBob()
                }
                AppButton {
                    text: qsTr("Switch bob…")
                    small: true
                    variant: "ghost"
                    onClicked: Chat.leaveBob()
                }
            }
            UsageBar {
                Layout.fillWidth: true
            }
            // the thread, and below it the plan and what waits for the user. A long one scrolls: the
            // thread keeps a part of the height, and the composer its place in the window.
            Item {
                id: room
                Layout.fillWidth: true
                Layout.fillHeight: true
                ThreadView {
                    id: thread
                    width: parent.width
                    anchors.top: parent.top
                    anchors.bottom: todos.top
                }
                Todos {
                    id: todos
                    width: parent.width
                    height: Math.min(implicitHeight, (room.height - requests.height) / 2)
                    anchors.bottom: requests.top
                }
                Requests {
                    id: requests
                    width: parent.width
                    height: Math.min(implicitHeight, room.height * 0.7)
                    anchors.bottom: parent.bottom
                }
            }
            Composer {
                id: composer
                Layout.fillWidth: true
            }
        }

        // the open side panel's place, when there is room for it
        Item {
            visible: panels.open && !view.panelFloats
            Layout.fillHeight: true
            Layout.preferredWidth: panels.width
        }

        // the panel rail
        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: view.railWidth
            color: Theme.surface2
            Rectangle {
                width: 1
                height: parent.height
                color: Theme.border
            }
            Column {
                anchors.top: parent.top
                anchors.topMargin: 10
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 4
                IconButton {
                    iconName: "file"
                    iconSize: 18
                    tip: qsTr("Workspace changes")
                    active: Prefs.panel === "core/changes"
                    onClicked: Prefs.panel = active ? "" : "core/changes"
                    Rectangle {
                        visible: Chat.changedFiles > 0
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: -2
                        width: Math.max(16, badge.implicitWidth + 8)
                        height: 16
                        radius: 8
                        color: Theme.accentFill
                        Text {
                            id: badge
                            anchors.centerIn: parent
                            text: Chat.changedFiles
                            color: "#ffffff"
                            font.pixelSize: 10
                            font.bold: true
                        }
                    }
                }
                // each plugin instance's panels
                Repeater {
                    model: PluginRegistry.panels
                    delegate: IconButton {
                        required property var modelData
                        iconName: modelData.icon
                        iconSize: 18
                        tip: modelData.title
                        active: Prefs.panel === modelData.key
                        onClicked: Prefs.panel = active ? "" : modelData.key
                    }
                }
            }
        }
    }

    Sidebar {
        id: sidebar
        visible: Prefs.sidebar
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        z: 2
        floats: view.narrow
        maximum: view.width - view.railWidth - (floats ? 0 : view.chatMinimum)
        onSettingsRequested: view.settingsRequested()
    }
    Shade {
        visible: sidebar.visible && sidebar.floats
        anchors.left: sidebar.right
        z: 2
        toRight: true
    }

    // the open side panel: left of the rail, or at the right edge of a narrow window
    Item {
        id: panels
        // the panel that is open, if any
        readonly property Item current: {
            if (changes.visible)
                return changes
            for (let i = 0; i < pluginPanels.count; ++i) {
                const panel = pluginPanels.itemAt(i)
                if (panel && panel.visible)
                    return panel
            }
            return null
        }
        readonly property bool open: current !== null
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        anchors.rightMargin: view.narrow ? 0 : view.railWidth
        width: current ? current.width : 0
        z: 2

        ChangesPanel {
            id: changes
            visible: Prefs.panel === "core/changes"
            height: parent.height
            floats: view.panelFloats
            maximum: view.panelRoom
            width: floats ? view.floatingWidth : size
        }
        // the plugins' panels
        Repeater {
            id: pluginPanels
            model: PluginRegistry.panels
            delegate: PanelFrame {
                id: panel
                required property var modelData
                visible: Prefs.panel === modelData.key
                height: panels.height
                floats: view.panelFloats
                maximum: view.panelRoom
                width: floats ? view.floatingWidth : size
                key: modelData.key
                title: modelData.title
                iconName: modelData.icon
                initial: modelData.width
                Loader {
                    anchors.fill: parent
                    active: panel.visible
                    sourceComponent: panel.modelData.component
                    onLoaded: item.context = PluginRegistry.context(panel.modelData.instance)
                }
            }
        }
    }
    Shade {
        visible: panels.open && view.panelFloats
        anchors.right: panels.left
        z: 2
        toRight: false
    }

    // the soft edge of a floating chat list or panel, over the chat
    component Shade: Rectangle {
        property bool toRight
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 12
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: toRight ? Theme.shadow : "transparent" }
            GradientStop { position: 1; color: toRight ? "transparent" : Theme.shadow }
        }
    }
}
