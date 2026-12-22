#include "markdowntext.h"

#include <QFontDatabase>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextTable>

namespace {

const qreal blockGap = 8;

bool inList(const QTextBlock &block)
{
    // a further paragraph of an item is only indented
    return block.textList() || block.blockFormat().indent() > 0;
}

void setGap(const QTextBlock &block, qreal gap)
{
    QTextBlockFormat format = block.blockFormat();
    format.setTopMargin(gap);
    format.setBottomMargin(0);
    QTextCursor(block).setBlockFormat(format);
}

// The space above a block. Qt's importer takes it from the font's size in points, which a font
// set in pixels does not have.
qreal gapAbove(const QTextBlock &block)
{
    const QTextBlock above = block.previous();
    if (!above.isValid())
        return 0;
    if (block.blockFormat().headingLevel() > 0)
        return 12;
    if (above.blockFormat().headingLevel() > 0)
        return 4;
    return inList(block) && inList(above) ? 3 : blockGap;
}

// The space above each table, and none inside its cells. The document knows its tables only once
// the edit that brought them has ended.
void spaceTables(QTextDocument *document)
{
    QTextCursor cursor(document);
    cursor.beginEditBlock();
    for (QTextFrame *frame : document->rootFrame()->childFrames()) {
        auto *table = qobject_cast<QTextTable *>(frame);
        if (!table)
            continue;
        // a table that starts the text has an empty block before it, and every table one after it
        QTextTableFormat format = table->format();
        format.setTopMargin(table->firstPosition() > 1 ? blockGap : 0);
        table->setFormat(format);
        const QTextBlock end = document->findBlock(table->lastPosition() + 1);
        for (QTextBlock block = document->findBlock(table->firstPosition()); block.isValid() && block != end; block = block.next())
            setGap(block, 0);
        if (end.length() == 1)
            setGap(end, 0);
    }
    cursor.endEditBlock();
}

// Turns every image into a link to it. The model chose the address, and loading it would send a
// request there from the user's machine, past the network limits of bob's sandbox.
void linkImages(QTextDocument *document)
{
    struct Image
    {
        int position;
        QTextImageFormat format;
    };
    QList<Image> images;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (!fragment.charFormat().isImageFormat())
                continue;
            // the same image twice in a row is one fragment
            for (int i = 0; i < fragment.length(); ++i)
                images << Image{fragment.position() + i, fragment.charFormat().toImageFormat()};
        }
    }
    QTextCursor cursor(document);
    for (auto image = images.crbegin(); image != images.crend(); ++image) {
        const QString text = image->format.stringProperty(QTextFormat::ImageAltText);
        QTextCharFormat link;
        link.setAnchor(true);
        link.setAnchorHref(image->format.name());
        cursor.setPosition(image->position);
        cursor.deleteChar();
        cursor.insertText(text.trimmed().isEmpty() ? image->format.name() : text, link);
    }
}

}  // namespace

void MarkdownFormatter::componentComplete()
{
    m_complete = true;
    render();
}

void MarkdownFormatter::setDocument(QQuickTextDocument *document)
{
    if (document == m_document)
        return;
    m_document = document;
    emit documentChanged();
    render();
}

void MarkdownFormatter::setMarkdown(const QString &markdown)
{
    if (markdown == m_markdown)
        return;
    m_markdown = markdown;
    emit markdownChanged();
    render();
}

void MarkdownFormatter::setLinkColor(const QColor &color)
{
    if (color == m_linkColor)
        return;
    m_linkColor = color;
    emit styleChanged();
    render();
}

void MarkdownFormatter::setCodeBackground(const QColor &color)
{
    if (color == m_codeBackground)
        return;
    m_codeBackground = color;
    emit styleChanged();
    render();
}

void MarkdownFormatter::setQuoteColor(const QColor &color)
{
    if (color == m_quoteColor)
        return;
    m_quoteColor = color;
    emit styleChanged();
    render();
}

void MarkdownFormatter::render()
{
    if (!m_complete || !m_document || !m_document->textDocument())
        return;
    QTextDocument *document = m_document->textDocument();
    // One edit from the text to the finished document: it is laid out when the edit ends, and the
    // layout is what loads images.
    QTextCursor cursor(document);
    cursor.beginEditBlock();
    document->setMarkdown(m_markdown, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub
                                                                      | QTextDocument::MarkdownNoHTML));
    linkImages(document);
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        setGap(block, gapAbove(block));
        const bool quote = block.blockFormat().hasProperty(QTextFormat::BlockQuoteLevel);
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (!fragment.isValid())
                continue;
            QTextCharFormat format = fragment.charFormat();
            bool changed = false;
            if (format.isAnchor() && m_linkColor.isValid()) {
                format.setForeground(m_linkColor);
                format.setFontUnderline(true);
                changed = true;
            }
            if (format.fontFixedPitch()) {
                format.setFontFamilies(mono.families());
                if (m_codeBackground.isValid())
                    format.setBackground(m_codeBackground);
                changed = true;
            }
            if (quote && m_quoteColor.isValid()) {
                format.setForeground(m_quoteColor);
                changed = true;
            }
            if (changed) {
                QTextCursor range(document);
                range.setPosition(fragment.position());
                range.setPosition(fragment.position() + fragment.length(), QTextCursor::KeepAnchor);
                range.setCharFormat(format);
            }
        }
    }
    cursor.endEditBlock();
    spaceTables(document);
}
