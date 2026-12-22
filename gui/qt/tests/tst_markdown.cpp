// Model output as Markdown in a TextEdit: what is shown, and that showing it asks nobody for
// anything.
#include "markdowntext.h"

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
