// bob's desktop app: a window that starts or joins the user's bob and chats with the OpenCode
// server in its sandbox.

#include "bob.h"
#include "bobpaths.h"
#include "chat.h"
#include "plugins.h"
#include "prefs.h"

#include <QDir>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQuickStyle>
#include <QSettings>

Q_IMPORT_QML_PLUGIN(Bob_BackendPlugin)
Q_IMPORT_QML_PLUGIN(Bob_Plugins_BecPlugin)

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("bob"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("bob"));
    QGuiApplication::setOrganizationName(QStringLiteral("PSI"));
    QGuiApplication::setOrganizationDomain(QStringLiteral("psi.ch"));
    QGuiApplication::setApplicationVersion(QStringLiteral(BOB_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("ch.psi.bob"));
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/qt/qml/Bob/images/bob.png")));
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        QQuickStyle::setStyle(QStringLiteral("Basic"));

    // The lease on bob is an open connection: it ends with the app, however it exits. Joining
    // starts before the window loads; the window shows the status it finds.
    Bob bob(QDir(BobPaths::configDir()).filePath(QStringLiteral("settings.json")));
    Bob::setInstance(&bob);
    bob.joinOnLaunch();
    // a setup with a configuration folder of its own keeps its look and layout there too, apart
    // from the user's
    if (!qEnvironmentVariableIsEmpty("BOB_GUI_CONFIG_DIR")) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, BobPaths::configDir());
    }
    Prefs prefs(nullptr);
    Prefs::setInstance(&prefs);
    Chat chat(&bob, &prefs);
    Chat::setInstance(&chat);
    Plugins plugins(&bob, &chat, &prefs);
    Plugins::setInstance(&plugins);

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); },
                     Qt::QueuedConnection);
    engine.loadFromModule("Bob", "Main");
    return QGuiApplication::exec();
}
