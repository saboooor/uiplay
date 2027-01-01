#pragma once

#include <QMenu>
#include <QSystemTrayIcon>

class AppController;
class QWindow;

class PlayerTray final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)

public:
    PlayerTray(QWindow *window, AppController *controller);
    bool available() const { return QSystemTrayIcon::isSystemTrayAvailable(); }
    Q_INVOKABLE void hidePlayer();

signals:
    void availableChanged();

private:
    void restore();
    QWindow *m_window;
    QMenu m_menu;
    QSystemTrayIcon m_icon;
};
