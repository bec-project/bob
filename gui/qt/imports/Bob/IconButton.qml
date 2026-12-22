import QtQuick

// A square button with an icon only; `tip` says what it does.
BaseButton {
    id: control

    property string iconName
    property int iconSize: 16
    property bool active: false
    property int box: 30

    implicitWidth: box
    implicitHeight: box
    opacity: enabled ? 1 : 0.4

    contentItem: Item {
        Icon {
            anchors.centerIn: parent
            name: control.iconName
            size: control.iconSize
            color: control.active ? Theme.accentText
                : control.hovered && control.enabled ? Theme.text : Theme.text2
        }
    }
    background: Rectangle {
        radius: Theme.radiusSmall
        color: control.active ? Theme.accentSoft
            : control.hovered && control.enabled ? Theme.surface3 : "transparent"
        FocusRing {
            visible: control.visualFocus
        }
    }
}
