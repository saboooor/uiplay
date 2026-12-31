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
static constexpr int endpointCount = 10;
static constexpr qint64 headerSize = 8;
static constexpr qint64 maxPayload = 1024 * 1024;

DiscordRpc::DiscordRpc(AppController *controller, QObject *parent, int retryMs)
    : QObject(parent), m_controller(controller), m_retryMs(retryMs)
{
    // Receivers deliver title, artist, album and progress as separate events.
    m_activityTimer.setSingleShot(true);
    m_activityTimer.setInterval(100);
    connect(&m_activityTimer, &QTimer::timeout, this, &DiscordRpc::updateActivity);
    m_reconnect.setSingleShot(true);
    m_socket.setReadBufferSize(headerSize + maxPayload);
    connect(&m_socket, &QLocalSocket::readyRead, this, &DiscordRpc::readFrames);
    connect(&m_reconnect, &QTimer::timeout, this, &DiscordRpc::connectDiscord);
    connect(&m_socket, &QLocalSocket::connected, this, [this] {
        m_lastActivity = QJsonValue::Null;
        sendFrame(0, QJsonObject{{QStringLiteral("v"), 1},
                                 {QStringLiteral("client_id"), QString::fromLatin1(discordApplicationId)}});
    });
    connect(&m_socket, &QLocalSocket::stateChanged, this, [this](QLocalSocket::LocalSocketState state) {
        if (state != QLocalSocket::UnconnectedState)
            return;
        // A listener can accept the socket but fail the handshake. Move on
        // just as for a missing endpoint, once per connection attempt.
        const bool tryNext = !m_ready && m_endpoint + 1 < endpointCount;
        m_ready = false;
        m_endpoint = tryNext ? m_endpoint + 1 : 0;
        m_reconnect.start(tryNext ? 0 : m_retryMs);
    });
    connect(controller, &AppController::nowPlayingChanged, this, &DiscordRpc::scheduleActivity);
    connect(controller, &AppController::progressChanged, this, &DiscordRpc::scheduleActivity);
    m_reconnect.start(0);
}

DiscordRpc::~DiscordRpc()
{
    m_socket.disconnect(this);
    // Clear any published presence before closing the IPC connection.
    if (m_ready && m_socket.state() == QLocalSocket::ConnectedState && !m_lastActivity.isNull()) {
        publishActivity(QJsonValue::Null);
        m_socket.flush();
    }
}

void DiscordRpc::connectDiscord()
{
    if (m_ready)
        return;
    if (m_socket.state() != QLocalSocket::UnconnectedState) {
        // The deadline covers both connecting and receiving a complete READY.
        // The transition to UnconnectedState schedules the next endpoint.
        m_socket.abort();
        return;
    }
    QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (runtime.isEmpty())
        runtime = QDir::tempPath();
    const QString path = runtime + QStringLiteral("/discord-ipc-%1").arg(m_endpoint);
    m_reconnect.start(m_retryMs);
    m_socket.connectToServer(path);
}

void DiscordRpc::readFrames()
{
    // Leave incomplete frames in the bounded socket buffer. A single read
    // can contain multiple replies or only part of an eight-byte IPC header.
    char header[headerSize];
    while (m_socket.peek(header, headerSize) == headerSize) {
        const quint32 opcode = qFromLittleEndian<quint32>(header);
        const quint32 length = qFromLittleEndian<quint32>(header + 4);
        if (length > maxPayload || opcode == 2) { // CLOSE or invalid frame
            m_socket.abort();
            return;
        }
        const qint64 frameSize = headerSize + length;
        if (m_socket.bytesAvailable() < frameSize)
            return;

        if (opcode == 3) { // PING: echo the original payload in a PONG.
            QByteArray pong = m_socket.read(frameSize);
            qToLittleEndian<quint32>(4, pong.data());
            m_socket.write(pong);
        } else if (opcode == 1 && !m_ready) {
            m_socket.skip(headerSize);
            const auto event = QJsonDocument::fromJson(m_socket.read(length)).object();
            if (event.value(QStringLiteral("evt")) == QStringLiteral("READY")) {
                m_ready = true;
                m_reconnect.stop();
                updateActivity();
            }
        } else {
            // SET_ACTIVITY acknowledgements need no JSON decoding.
            m_socket.skip(frameSize);
        }
    }
}

void DiscordRpc::sendFrame(quint32 opcode, const QJsonObject &object)
{
    if (m_socket.state() != QLocalSocket::ConnectedState)
        return;
    const QByteArray payload = QJsonDocument(object).toJson(QJsonDocument::Compact);
    QByteArray frame;
    frame.resize(headerSize);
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
    if (!m_ready || m_socket.state() != QLocalSocket::ConnectedState)
        return;
    const QJsonValue current = activity();
    if (current == m_lastActivity)
        return;
    m_lastActivity = current;
    publishActivity(current);
}

void DiscordRpc::publishActivity(const QJsonValue &current)
{
    const QJsonObject args{{QStringLiteral("pid"), QCoreApplication::applicationPid()},
                           {QStringLiteral("activity"), current}};
    sendFrame(1, QJsonObject{{QStringLiteral("cmd"), QStringLiteral("SET_ACTIVITY")},
                              {QStringLiteral("args"), args},
                              {QStringLiteral("nonce"), QUuid::createUuid().toString(QUuid::WithoutBraces)}});
}
