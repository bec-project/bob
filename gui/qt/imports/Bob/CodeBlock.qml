import QtQuick
import Bob.Backend

// A fenced code block from model output, with a copy button on hover.
Rectangle {
    id: block

    property string text
    property string language

    implicitHeight: code.y + code.implicitHeight + 12
    radius: Theme.radiusSmall
    color: Theme.surface2
    border.color: Theme.border

    HoverHandler {
        id: hover
    }

    SelectableText {
        id: code
        x: 14
        // below the language's name
        y: block.language !== "" ? 24 : 12
        width: parent.width - 28
        text: block.text
        wrapMode: TextEdit.WrapAtWordBoundaryOrAnywhere
        font.family: Theme.mono
    }
    Text {
        visible: block.language !== "" && !hover.hovered
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 6
        text: block.language
        textFormat: Text.PlainText
        color: Theme.text3
        font.pixelSize: 11
    }
    CopyButton {
        visible: hover.hovered
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 4
        copyText: block.text
    }
}
