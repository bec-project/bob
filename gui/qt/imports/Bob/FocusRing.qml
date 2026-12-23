import QtQuick

// The outline around a control's background while it has the keyboard focus.
Rectangle {
    anchors.fill: parent
    anchors.margins: -3
    radius: parent.radius + 3
    color: "transparent"
    border.width: 2
    border.color: Theme.accent
    opacity: 0.6
}
