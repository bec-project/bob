import QtQuick
import QtQuick.Layouts

// A clickable heading with a chevron that turns when open.
BaseButton {
    id: disclosure

    property bool open: false
    property color color: Theme.text2
    property string iconName
    default property alias extra: extraRow.data

    implicitHeight: Math.max(20, implicitContentHeight)
    font.pixelSize: 13
    font.weight: Font.Medium

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }
    background: Rectangle {
        radius: 4
        color: "transparent"
        FocusRing {
            visible: disclosure.visualFocus
        }
    }
    contentItem: RowLayout {
        spacing: 8
        Icon {
            name: "chevron"
            size: 13
            color: disclosure.color
            rotation: disclosure.open ? 90 : 0
            Behavior on rotation { NumberAnimation { duration: 150 } }
        }
        Icon {
            visible: disclosure.iconName !== ""
            name: disclosure.iconName
            size: 14
            color: disclosure.color
        }
        Text {
            Layout.fillWidth: true
            Layout.maximumWidth: Math.ceil(implicitWidth)
            text: disclosure.text
            textFormat: Text.PlainText
            color: disclosure.color
            font: disclosure.font
            elide: Text.ElideRight
        }
        RowLayout {
            id: extraRow
            spacing: 8
        }
        Item {
            Layout.fillWidth: true
        }
    }
}
