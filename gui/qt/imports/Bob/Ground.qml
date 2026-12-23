import QtQuick

// What the chat list and the side panels lie on: the mouse does not reach the chat below a floating one.
Rectangle {
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        hoverEnabled: true
        onWheel: wheel => wheel.accepted = true
    }
}
