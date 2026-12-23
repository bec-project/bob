import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Bob.Backend

// The files the open chat's prompts changed in the workspace, newest prompt first, each with Undo.
Ground {
    id: panel

    // over the chat, with a width of its own
    property bool floats: false
    // the width the user gave it, up to `maximum`
    readonly property int size: splitter.size
    property alias maximum: splitter.maximum
    readonly property var changes: Chat.changes
    // the diffs the user opened: "message/file"
    property var opened: ({})

    width: size
    color: Theme.surface

    Rectangle {
        width: 1
        height: parent.height
        color: Theme.border
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 1
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            // a layout in a layout fills the height unless told otherwise
            Layout.fillHeight: false
            Layout.preferredHeight: 52
            Layout.leftMargin: 12
            Layout.rightMargin: 8
            spacing: 8
            Icon {
                name: "file"
                size: 18
                color: Theme.text2
            }
            Text {
                Layout.fillWidth: true
                text: qsTr("Workspace changes")
                color: Theme.text
                font.weight: Font.DemiBold
            }
            IconButton {
                iconName: "x"
                iconSize: 15
                tip: qsTr("Close")
                onClicked: Prefs.panel = ""
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.border
        }

        Text {
            visible: panel.changes.length === 0
            Layout.fillWidth: true
            Layout.margins: 14
            Layout.topMargin: 18
            text: Chat.currentId === "" ? qsTr("Open a chat to see the files it changed.")
                : qsTr("This chat has not changed any file in the workspace. Changes show here as the agent edits them, when the workspace is a git repository (OpenCode snapshots it with git).")
            color: Theme.text3
            font.pixelSize: 13
            wrapMode: Text.Wrap
        }

        Text {
            visible: panel.changes.length > 0
            Layout.fillWidth: true
            leftPadding: 12
            topPadding: 8
            bottomPadding: 8
            text: qsTr("%1 %2 changed by %3 %4").arg(Chat.changedFiles).arg(Chat.changedFiles === 1 ? qsTr("file") : qsTr("files"))
                .arg(panel.changes.length).arg(panel.changes.length === 1 ? qsTr("message") : qsTr("messages"))
            color: Theme.text2
            font.pixelSize: 12
        }
        Rectangle {
            visible: panel.changes.length > 0
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.border
        }

        ListView {
            id: list
            visible: panel.changes.length > 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            // a count keeps the list's place when the changes are loaded again
            model: panel.changes.length
            keyNavigationEnabled: false
            currentIndex: -1
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: ColumnLayout {
                id: change
                required property int index
                readonly property var entry: panel.changes[index] ?? { files: [] }
                width: list.width
                spacing: 0
                opacity: entry.undone ? 0.5 : 1

                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 12
                    Layout.rightMargin: 12
                    Layout.topMargin: 10
                    Layout.bottomMargin: 6
                    spacing: 8
                    Text {
                        Layout.fillWidth: true
                        text: change.entry.prompt || qsTr("(no text)")
                        textFormat: Text.PlainText
                        color: Theme.text
                        font.pixelSize: 13
                        font.weight: Font.Medium
                        elide: Text.ElideRight
                        maximumLineCount: 1
                        HoverHandler {
                            id: promptHover
                        }
                        ToolTip.visible: promptHover.hovered && !!change.entry.prompt
                        ToolTip.text: change.entry.prompt ?? ""
                        ToolTip.delay: 800
                    }
                    Chip {
                        visible: !!change.entry.undone
                        text: qsTr("undone")
                    }
                    AppButton {
                        visible: !change.entry.undone
                        text: qsTr("Undo")
                        iconName: "undo"
                        small: true
                        enabled: !Chat.busy
                        tip: qsTr("Undo this message and everything after it, including these file changes")
                        onClicked: Chat.revert(change.entry.messageID)
                    }
                }
                Repeater {
                    model: change.entry.files.length
                    delegate: FileDiff {
                        required property int index
                        Layout.fillWidth: true
                        diff: change.entry.files[index] ?? {}
                        key: change.entry.messageID + "/" + diff.file
                    }
                }
            }
        }
        // keeps the message for an empty list at the top
        Item {
            visible: !list.visible
            Layout.fillHeight: true
        }
    }

    Splitter {
        id: splitter
        visible: !panel.floats
        key: "panel:core/changes"
        initial: 460
        minimum: 280
        side: "left"
    }

    component FileDiff: ColumnLayout {
        id: fileDiff
        property var diff
        property string key
        readonly property bool open: !!panel.opened[key]
        spacing: 0

        BaseButton {
            id: head
            Layout.fillWidth: true
            implicitHeight: 34
            horizontalPadding: 12
            enabled: !!fileDiff.diff.patch
            text: fileDiff.diff.file ?? qsTr("(unnamed)")
            onClicked: panel.opened = Object.assign({}, panel.opened, { [fileDiff.key]: !fileDiff.open })
            HoverHandler {
                cursorShape: head.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
            }
            background: Rectangle {
                color: head.hovered && head.enabled ? Theme.surface2 : "transparent"
                FocusRing {
                    visible: head.visualFocus
                    anchors.margins: 1
                }
            }
            contentItem: RowLayout {
                spacing: 8
                Icon {
                    name: "chevron"
                    size: 12
                    color: Theme.text3
                    rotation: fileDiff.open ? 90 : 0
                }
                Text {
                    Layout.fillWidth: true
                    text: head.text
                    textFormat: Text.PlainText
                    color: Theme.text
                    font.family: Theme.mono
                    font.pixelSize: 12
                    elide: Text.ElideLeft
                }
                Chip {
                    visible: !!fileDiff.diff.status && fileDiff.diff.status !== "modified"
                    text: fileDiff.diff.status ?? ""
                }
                Text {
                    text: "+" + (fileDiff.diff.additions ?? 0)
                    color: Theme.ok
                    font.pixelSize: 12
                }
                Text {
                    text: "−" + (fileDiff.diff.deletions ?? 0)
                    color: Theme.error
                    font.pixelSize: 12
                }
            }
        }
        Rectangle {
            visible: fileDiff.open
            Layout.fillWidth: true
            implicitHeight: patchText.implicitHeight + 8
            color: Theme.surface2
            SelectableText {
                id: patchText
                x: 12
                y: 4
                width: parent.width - 24
                textFormat: TextEdit.RichText
                wrapMode: TextEdit.WrapAnywhere
                font.family: Theme.mono
                font.pixelSize: 11
                text: fileDiff.open ? Desktop.patchHtml(fileDiff.diff.patch ?? "", Theme.ok, Theme.error, Theme.info) : ""
            }
        }
        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: Theme.border
        }
    }
}
