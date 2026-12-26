#include "discordrpc.h"
#include "appcontroller.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>
#include <QtEndian>

static constexpr auto discordApplicationId = "1397877327622311997";

DiscordRpc::DiscordRpc(AppController *controller, QObject *parent)
    : QObject(parent), m_controller(controller)
{
    // Receivers deliver title, artist, album and progress as separate events.
    m_activityTimer.setSingleShot(true);
    m_activityTimer.setInterval(100);
    connect(&m_activityTimer, &QTimer::timeout, this, &DiscordRpc::updateActivity);
    m_reconnect.setInterval(10000);
    connect(&m_reconnect, &QTimer::timeout, this, &DiscordRpc::connectDiscord);
    connect(&m_socket, &QLocalSocket::connected, this, [this] {
        sendFrame(0, QJsonObject{{QStringLiteral("v"), 1},
                                 {QStringLiteral("client_id"), QString::fromLatin1(discordApplicationId)}});
        m_lastActivity = QJsonValue::Null;
        scheduleActivity();
        m_reconnect.stop();
    });
    connect(&m_socket, &QLocalSocket::disconnected, &m_reconnect, qOverload<>(&QTimer::start));
    connect(&m_socket, &QLocalSocket::errorOccurred, this, [this] {
        if (m_socket.state() == QLocalSocket::UnconnectedState && ++m_endpoint < 10)
            connectDiscord();
        else
            m_reconnect.start();
    });
    connect(controller, &AppController::nowPlayingChanged, this, &DiscordRpc::scheduleActivity);
    connect(controller, &AppController::progressChanged, this, &DiscordRpc::scheduleActivity);
    QTimer::singleShot(0, this, &DiscordRpc::connectDiscord);
}

void DiscordRpc::connectDiscord()
{
    if (m_socket.state() != QLocalSocket::UnconnectedState)
        return;
    if (m_endpoint >= 10)
        m_endpoint = 0;
    QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (runtime.isEmpty())
        runtime = QDir::tempPath();
    const QString path = runtime + QStringLiteral("/discord-ipc-%1").arg(m_endpoint);
    m_socket.connectToServer(path);
}

void DiscordRpc::sendFrame(quint32 opcode, const QJsonObject &object)
{
    if (m_socket.state() != QLocalSocket::ConnectedState)
        return;
    const QByteArray payload = QJsonDocument(object).toJson(QJsonDocument::Compact);
    QByteArray frame;
    frame.resize(8);
    qToLittleEndian(opcode, frame.data());
    qToLittleEndian(quint32(payload.size()), frame.data() + 4);
    frame += payload;
    m_socket.write(frame);
}

void DiscordRpc::scheduleActivity()
{
    if (m_socket.state() == QLocalSocket::ConnectedState && !m_activityTimer.isActive())
        m_activityTimer.start();
}

QJsonValue DiscordRpc::activity() const
{
    const QString title = m_controller->title();
    if (title.isEmpty())
        return QJsonValue::Null;

    QJsonObject result{{QStringLiteral("type"), 2}, {QStringLiteral("details"), title}};
    if (!m_controller->artist().isEmpty())
        result[QStringLiteral("state")] = m_controller->artist();
    QJsonObject assets{{QStringLiteral("small_image"), QStringLiteral("icon")},
                       {QStringLiteral("small_text"), QStringLiteral("UiPlay")}};
    if (!m_controller->album().isEmpty())
        assets[QStringLiteral("large_text")] = m_controller->album();
    if (!m_controller->remoteAlbumArt().isEmpty())
        assets[QStringLiteral("large_image")] = m_controller->remoteAlbumArt();
    result[QStringLiteral("assets")] = assets;

    if (m_controller->playing() && m_controller->lengthSeconds() > 0) {
        qint64 start = QDateTime::currentSecsSinceEpoch() - m_controller->progressSeconds();
        // The receiver and wall clock can round to opposite sides of a second.
        const auto previous = m_lastActivity.toObject();
        const qint64 lastStart = previous.value(QStringLiteral("timestamps")).toObject()
                                     .value(QStringLiteral("start")).toInteger();
        if (previous.value(QStringLiteral("details")) == title && qAbs(start - lastStart) <= 1)
            start = lastStart;
        result[QStringLiteral("timestamps")] = QJsonObject{
            {QStringLiteral("start"), start},
            {QStringLiteral("end"), start + m_controller->lengthSeconds()}};
    }
    return result;
}

void DiscordRpc::updateActivity()
{
    if (m_socket.state() != QLocalSocket::ConnectedState)
        return;
    const QJsonValue current = activity();
    if (current == m_lastActivity)
        return;
    m_lastActivity = current;
    const QJsonObject args{{QStringLiteral("pid"), QCoreApplication::applicationPid()},
                           {QStringLiteral("activity"), current}};
    sendFrame(1, QJsonObject{{QStringLiteral("cmd"), QStringLiteral("SET_ACTIVITY")},
                              {QStringLiteral("args"), args},
                              {QStringLiteral("nonce"), QUuid::createUuid().toString(QUuid::WithoutBraces)}});
}
