import QtQuick
import QtQuick.Controls.Basic
import Bob.Backend

// Model output as Markdown, selectable; links show where they lead and open in the browser.
TextEdit {
    id: view

    property string markdown

    readOnly: true
    selectByMouse: true
    textFormat: TextEdit.RichText
    wrapMode: TextEdit.Wrap
    color: Theme.text
    selectionColor: Theme.accentSoft
    selectedTextColor: Theme.text
    font.pixelSize: 14
    onLinkActivated: (link) => Desktop.openExternal(link)
    onHoveredLinkChanged: {
        if (hoveredLink)
            pointer.ToolTip.show(hoveredLink)
        else
            pointer.ToolTip.hide()
    }

    MarkdownFormatter {
        document: view.textDocument
        markdown: view.markdown
        linkColor: Theme.accentText
        codeBackground: Theme.surface3
        quoteColor: Theme.text2
    }

    HoverHandler {
        id: hover
        cursorShape: view.hoveredLink ? Qt.PointingHandCursor : Qt.IBeamCursor
    }
    // a link's tooltip belongs beside the pointer, not above the whole text
    Item {
        id: pointer
        x: hover.point.position.x
        y: hover.point.position.y
        ToolTip.delay: 500
    }
}
