import QtQuick

// A small rounded label; `tone` colours it (ok, info, warn, error).
Rectangle {
    id: chip

    property string text
    property string tone

    implicitWidth: Math.min(220, label.implicitWidth + 16)
    implicitHeight: 22
    radius: 11
    color: Theme.toneSoft(tone)

    Text {
        id: label
        anchors.centerIn: parent
        width: Math.min(implicitWidth, chip.width - 16)
        text: chip.text
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: chip.tone ? Theme.tone(chip.tone) : Theme.text2
        font.pixelSize: 12
    }
}
