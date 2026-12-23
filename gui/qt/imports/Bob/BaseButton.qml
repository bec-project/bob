import QtQuick
import QtQuick.Controls.Basic

// What the app's buttons share: a tooltip, a name for screen readers, Enter as well as Space, and
// a click that leaves the keyboard where it is, so it does not interrupt what the user writes.
AbstractButton {
    property string tip

    hoverEnabled: true
    focusPolicy: Qt.TabFocus

    ToolTip.visible: hovered && tip !== ""
    ToolTip.text: tip
    ToolTip.delay: 500

    Accessible.name: text || tip
    Keys.onReturnPressed: click()
    Keys.onEnterPressed: click()
}
