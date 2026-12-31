#pragma once

#include <QJsonValue>
#include <QLocalSocket>
#include <QObject>
#include <QTimer>

class AppController;

class DiscordRpc final : public QObject
{
    Q_OBJECT
public:
    explicit DiscordRpc(AppController *controller, QObject *parent = nullptr, int retryMs = 10000);
    ~DiscordRpc() override;

private:
    void connectDiscord();
    void readFrames();
    void sendFrame(quint32 opcode, const QJsonObject &object);
    void scheduleActivity();
    void updateActivity();
    void publishActivity(const QJsonValue &current);
    QJsonValue activity() const;
    AppController *m_controller;
    const int m_retryMs;
    QLocalSocket m_socket;
    bool m_ready = false;
    QTimer m_reconnect;
    QTimer m_activityTimer;
    QJsonValue m_lastActivity;
    int m_endpoint = 0;
};
