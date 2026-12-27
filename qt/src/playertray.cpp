#include "playertray.h"
#include "appcontroller.h"

#include <QApplication>
#include <QDBusConnection>
#include <QDBusServiceWatcher>
#include <QStyle>
#include <QWindow>

PlayerTray::PlayerTray(QWindow *window, AppController *controller)
    : QObject(window), m_window(window)
{
    m_icon.setIcon(QIcon::fromTheme(QStringLiteral("ca.saboor.uiplay"),
                                    QApplication::style()->standardIcon(QStyle::SP_MediaVolume)));
    m_icon.setToolTip(QApplication::applicationName());
    m_icon.setContextMenu(&m_menu);
    m_menu.addAction(tr("Show UiPlay"), this, &PlayerTray::restore);
    m_menu.addSeparator();
    auto playback = [this, controller](const QString &name, const QString &command) {
        return m_menu.addAction(name, controller, [controller, command] {
            controller->playbackControl(command);
        });
    };
    auto *previous = playback(tr("Previous"), QStringLiteral("previous"));
    auto *toggle = playback(tr("Play"), QStringLiteral("playpause"));
    auto *next = playback(tr("Next"), QStringLiteral("next"));
    const auto update = [controller, previous, toggle, next] {
        const bool active = !controller->title().isEmpty();
        for (auto *action : {previous, toggle, next})
            action->setEnabled(active);
        toggle->setText(active && controller->playing() ? tr("Pause") : tr("Play"));
    };
    connect(controller, &AppController::nowPlayingChanged, this, update);
    update();
    m_menu.addSeparator();
    m_menu.addAction(tr("Quit UiPlay"), qApp, &QApplication::quit);

    connect(&m_icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            restore();
    });
    connect(window, &QWindow::visibleChanged, this, [this](bool visible) {
        if (visible)
            m_icon.hide();
    });
    // Don't strand the player if the desktop's tray host goes away.
    auto *watcher = new QDBusServiceWatcher(QStringLiteral("org.kde.StatusNotifierWatcher"),
        QDBusConnection::sessionBus(), QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, [this] {
        if (m_icon.isVisible())
            restore();
        emit availableChanged();
    });
}

void PlayerTray::hidePlayer()
{
    if (!available())
        return;
    m_icon.show();
    m_window->hide();
}

void PlayerTray::restore()
{
    m_window->setVisible(true);
    m_window->raise();
    m_window->requestActivate();
}
