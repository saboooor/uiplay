#include "appcontroller.h"

#include <QApplication>
#include <QLibraryInfo>
#include <QQuickStyle>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QDir>
#include <QStandardPaths>

#ifdef Q_OS_LINUX
#include <QScopeGuard>
#include <QSocketNotifier>
#include <cerrno>
#include <csignal>
#include <sys/eventfd.h>
#include <unistd.h>

static volatile std::sig_atomic_t quitEvent = -1;

static void requestQuit(int)
{
    // Only wake the event loop here. Qt and child cleanup run on the main thread.
    const int saved = errno;
    const uint64_t one = 1;
    while (::write(quitEvent, &one, sizeof(one)) < 0 && errno == EINTR) {}
    errno = saved;
}
#endif

int main(int argc, char *argv[])
{
    const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP");
    const bool isPlasma = desktop.contains(QStringLiteral("KDE"), Qt::CaseInsensitive)
                          || qEnvironmentVariableIsSet("KDE_FULL_SESSION");
    const QString kdeStyle = QLibraryInfo::path(QLibraryInfo::QmlImportsPath)
                             + QStringLiteral("/org/kde/desktop");
    if (isPlasma && QDir(kdeStyle).exists()) {
        // Platform themes are selected while QGuiApplication is constructed.
        // Plasma normally exports this itself, but launchers, IDEs, and shells
        // do not always inherit it.
        if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORMTHEME"))
            qputenv("QT_QPA_PLATFORMTHEME", QByteArrayLiteral("kde"));
        QQuickStyle::setStyle(QStringLiteral("org.kde.desktop"));
    }

    // KDE's desktop Controls style paints through the active Qt Widgets style.
    // QApplication is therefore required even though UiPlay's UI is Qt Quick.
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("UiPlay"));
    QApplication::setOrganizationName(QStringLiteral("Luminescent"));
    QApplication::setApplicationVersion(QStringLiteral(UIPLAY_VERSION));
    if (!QStandardPaths::locate(QStandardPaths::ApplicationsLocation,
            QStringLiteral("ca.saboor.uiplay.desktop")).isEmpty())
        QApplication::setDesktopFileName(QStringLiteral("ca.saboor.uiplay"));

#ifdef Q_OS_LINUX
    // SIGTERM and Ctrl+C must take the same path as closing the window so
    // the receiver and monitor do not outlive UiPlay.
    const int fd = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    const auto cleanup = qScopeGuard([fd] {
        if (fd >= 0) {
            std::signal(SIGTERM, SIG_DFL);
            std::signal(SIGINT, SIG_DFL);
            ::close(fd);
        }
    });
    QSocketNotifier quitNotifier(QSocketNotifier::Read);
    if (fd >= 0) {
        quitNotifier.setSocket(fd);
        QObject::connect(&quitNotifier, &QSocketNotifier::activated, &app, [&quitNotifier] {
            quitNotifier.setEnabled(false);
            QCoreApplication::quit();
        });
        quitNotifier.setEnabled(true);
        quitEvent = fd;
        std::signal(SIGTERM, requestQuit);
        std::signal(SIGINT, requestQuit);
    }
#endif

    AppController controller;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("appController"), &controller);
    engine.loadFromModule(QStringLiteral("UiPlay"), QStringLiteral("Main"));
    if (engine.rootObjects().isEmpty())
        return -1;

    controller.startReceiver();
    return app.exec();
}
