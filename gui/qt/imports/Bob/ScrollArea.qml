import QtQuick
import QtQuick.Controls.Basic

// Scrolls what is taller than its place, with a bar that shows that there is more. The bar covers
// the last 10 pixels of the width.
Flickable {
    id: area

    boundsBehavior: Flickable.StopAtBounds
    interactive: contentHeight > height
    clip: interactive
    ScrollBar.vertical: ScrollBar {
        policy: ScrollBar.AlwaysOn
        visible: area.interactive
    }
}
