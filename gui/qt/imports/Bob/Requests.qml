import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Bob.Backend

// The open chat's permission requests and questions, above the composer.
Item {
    id: requests

    visible: permissions.count + questions.count > 0
    implicitHeight: visible ? column.implicitHeight : 0

    // Ctrl+Enter (⌘↵ or ⌃↵ on macOS) allows the oldest request once, wherever the focus is: a
    // shortcut comes before the composer, whose Enter would otherwise send the draft
    Shortcut {
        id: allow
        sequences: Qt.platform.os === "osx" ? ["Ctrl+Return", "Ctrl+Enter", "Meta+Return", "Meta+Enter"]
                                            : ["Ctrl+Return", "Ctrl+Enter"]
        enabled: permissions.count > 0
        onActivated: Chat.replyPermission(permissions.itemAt(0).request.id, "once")
    }

    Flickable {
        anchors.fill: parent
        contentHeight: column.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height
        clip: interactive
        ScrollBar.vertical: ScrollBar {
            // shows that there is more
            policy: ScrollBar.AlwaysOn
            visible: parent.interactive
        }

        ColumnLayout {
            id: column
            x: Math.round((parent.width - width) / 2)
            width: Math.min(Theme.column, parent.width - 40)
            spacing: 10

            Repeater {
                id: permissions
                model: Chat.permissions
                delegate: PermissionCard {
                    required property int index
                    Layout.fillWidth: true
                    shortcut: index === 0 ? allow.nativeText : ""
                }
            }
            Repeater {
                id: questions
                model: Chat.questions
                delegate: QuestionCard {
                    Layout.fillWidth: true
                }
            }
        }
    }
}
