// Model output as Markdown in a TextEdit: what is shown, and that showing it asks nobody for
// anything.
#include "markdowntext.h"

#include <QAbstractTextDocumentLayout>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickTextDocument>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTest>
#include <QTextBlock>
#include <QTextDocument>

Q_IMPORT_QML_PLUGIN(Bob_BackendPlugin)

namespace {

// The addresses of the links in a document, by their text
QMap<QString, QString> links(const QTextDocument *document)
{
    QMap<QString, QString> found;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            if (it.fragment().charFormat().isAnchor())
                found.insert(it.fragment().text(), it.fragment().charFormat().anchorHref());
        }
    }
    return found;
}

// Where the blocks of a document are, by their text
QMap<QString, QRectF> blocks(const QTextDocument *document)
{
    QMap<QString, QRectF> found;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next())
        found.insert(block.text(), document->documentLayout()->blockBoundingRect(block));
    return found;
}

}  // namespace

class TestMarkdown : public QObject
{
    Q_OBJECT

private:
    // A TextEdit as MarkdownView.qml sets one up
    QQuickItem *view(const QString &markdown)
    {
        QQmlComponent component(&m_engine);
        component.setData("import QtQuick\n"
                          "import Bob.Backend\n"
                          "TextEdit {\n"
                          "    id: view\n"
                          "    property string markdown\n"
                          "    width: 400\n"
                          "    font.pixelSize: 14\n"
                          "    textFormat: TextEdit.RichText\n"
                          "    MarkdownFormatter { document: view.textDocument; markdown: view.markdown; linkColor: 'blue' }\n"
                          "}\n",
                          QUrl());
        QObject *object = component.createWithInitialProperties({{QStringLiteral("markdown"), markdown}});
        if (!object)
            qFatal("%s", qPrintable(component.errorString()));
        object->setParent(this);
        return qobject_cast<QQuickItem *>(object);
    }
    static QTextDocument *document(QQuickItem *view)
    {
        return view->property("textDocument").value<QQuickTextDocument *>()->textDocument();
    }

    QQmlEngine m_engine;

private slots:
    void showsAnImageAsALinkAndNeverLoadsIt()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QSignalSpy asked(&server, &QTcpServer::newConnection);
        const QString url = QStringLiteral("http://127.0.0.1:%1/plot.png?data=samx").arg(server.serverPort());
        QQuickItem *text = view(QStringLiteral("Before ![the scan](%1) after").arg(url));
        QCOMPARE(document(text)->toPlainText(), QString("Before the scan after"));
        QCOMPARE(links(document(text)), (QMap<QString, QString>{{"the scan", url}}));
        // more text arrives, as while an answer streams
        text->setProperty("markdown", QStringLiteral("![one](%1/1) ![two](%1/2)\n\n- ![three](%1/3)").arg(url));
        QCOMPARE(links(document(text)), (QMap<QString, QString>{{"one", url + "/1"}, {"two", url + "/2"}, {"three", url + "/3"}}));
        QVERIFY(text->height() > 0);
        QVERIFY(!asked.wait(300));
        QCOMPARE(asked.size(), 0);
    }

    void namesAnImageWithoutADescriptionByItsAddress()
    {
        QQuickItem *text = view(QStringLiteral("![ ](https://example.org/a.png)"));
        QCOMPARE(links(document(text)), (QMap<QString, QString>{{"https://example.org/a.png", "https://example.org/a.png"}}));
    }

    void showsTheSameImageTwice()
    {
        QQuickItem *text = view(QStringLiteral("![a](https://example.org/a.png)![a](https://example.org/a.png)"));
        QCOMPARE(document(text)->toPlainText(), QString("aa"));
    }

    void showsHtmlAsText()
    {
        QQuickItem *text = view(QStringLiteral("a <b>bold</b> <img src=\"https://example.org/a.png\"> claim"));
        QCOMPARE(document(text)->toPlainText(), QString("a <b>bold</b> <img src=\"https://example.org/a.png\"> claim"));
        QVERIFY(links(document(text)).isEmpty());
    }

    void keepsBlocksApart()
    {
        QQuickItem *text = view(QStringLiteral("One\n\nTwo\n\n# Heading\n\nThree\n\n- first\n- second\n  - nested\n\nFour\n\n"
                                               "| a |\n| --- |\n| b |\n\nFive\n\n| c |\n| --- |\n| d |\n\n- last"));
        QVERIFY(text->height() > 0);
        const QMap<QString, QRectF> at = blocks(document(text));
        auto gap = [&at](const char *above, const char *below) { return at[below].top() - at[above].bottom(); };
        QCOMPARE(at["One"].top(), 0.0);
        QCOMPARE(gap("One", "Two"), 8.0);
        QCOMPARE(gap("Two", "Heading"), 12.0);
        QCOMPARE(gap("Heading", "Three"), 4.0);
        QCOMPARE(gap("Three", "first"), 8.0);
        QCOMPARE(gap("first", "second"), 3.0);
        QCOMPARE(gap("second", "nested"), 3.0);
        QCOMPARE(gap("nested", "Four"), 8.0);
        // the same table alone, with the frame around its cells
        const QMap<QString, QRectF> alone = blocks(document(view(QStringLiteral("| a |\n| --- |\n| b |"))));
        const qreal frame = alone["a"].top();
        QCOMPARE(gap("Four", "a"), 8 + frame);
        QCOMPARE(gap("a", "b"), alone["b"].top() - alone["a"].bottom());
        QVERIFY(qAbs(gap("b", "Five") - 8 - frame) <= 1);
        QCOMPARE(gap("Five", "c"), 8 + frame);
        QVERIFY(qAbs(gap("d", "last") - 8 - frame) <= 1);
    }

    void separatesTwoTables()
    {
        const QMap<QString, QRectF> at = blocks(document(view(QStringLiteral("| a |\n| --- |\n| b |\n\n| c |\n| --- |\n| d |"))));
        const qreal frame = at["a"].top();
        QVERIFY(frame < 8);
        QVERIFY(qAbs(at["c"].top() - at["b"].bottom() - 8 - 2 * frame) <= 1);
    }

    void coloursLinks()
    {
        QQuickItem *text = view(QStringLiteral("see [the docs](https://example.org)"));
        const QTextBlock block = document(text)->begin();
        auto link = block.end();
        --link;
        QCOMPARE(link.fragment().text(), QString("the docs"));
        QCOMPARE(link.fragment().charFormat().foreground().color(), QColor(Qt::blue));
    }
};

QTEST_MAIN(TestMarkdown)
#include "tst_markdown.moc"
