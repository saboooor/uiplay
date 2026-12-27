#include "sharedreceiver.h"
#include "uiplay.h"

#include <QAudioDevice>
#include <QAudioSink>
#include <QJsonDocument>
#include <QMediaDevices>
#include <QSettings>
#include <QUrl>
#include <QtConcurrentRun>

#include <algorithm>
#include <cstring>

namespace {
constexpr qint64 maxAudioBytes = 4096 * 4;

QString takeString(char *value)
{
    const auto result = QString::fromUtf8(value);
    uiplay_string_free(value);
    return result;
}

QJsonObject snapshot(const UiPlayReceiver *receiver)
{
    char *json = uiplay_snapshot(receiver);
    const auto view = QJsonDocument::fromJson(QByteArray(json)).object();
    uiplay_string_free(json);
    return view;
}
}

SharedReceiver::SharedReceiver(QObject *parent) : QIODevice(parent)
{
    // Queue a restart behind the old listener's shutdown, even during startup.
    m_lifecycle.setMaxThreadCount(1);
    connect(&m_shutdown, &QFutureWatcher<void>::finished, this, &SharedReceiver::released);
    open(QIODevice::ReadOnly | QIODevice::Unbuffered);
    m_timer.setInterval(100);
    connect(&m_timer, &QTimer::timeout, this, &SharedReceiver::refresh);
}

SharedReceiver::~SharedReceiver()
{
    stop();
}

void SharedReceiver::start(const QString &name, const QString &settingsPath)
{
    if (running())
        return;
    m_receiver.reset(uiplay_receiver_new(), uiplay_receiver_free);
    const auto receiver = m_receiver;
    emit statusChanged(tr("Starting the built-in receiver…"));
    QtConcurrent::run(&m_lifecycle, [receiver, name, settingsPath] {
        QSettings settings(settingsPath, QSettings::IniFormat);
        const auto id = settings.value(QStringLiteral("deviceId")).toByteArray();
        const auto error = takeString(uiplay_start(receiver.get(), name.toUtf8(), id));
        if (error.isEmpty()) {
            const auto assigned = snapshot(receiver.get()).value("device_id").toString();
            if (!assigned.isEmpty())
                settings.setValue(QStringLiteral("deviceId"), assigned);
        }
        return error;
    }).then(this, [this, receiver](const QString &error) {
        if (receiver != m_receiver)
            return;
        if (!error.isEmpty()) {
            stop(error);
            return;
        }
        m_timer.start();
        refresh();
    });
}

void SharedReceiver::stop(const QString &message)
{
    if (!running())
        return;
    m_timer.stop();
    if (m_sink)
        m_sink->reset();
    m_sink.reset();
    m_art.reset();
    m_artRevision = m_audioRevision = 0;
    m_canControl = m_playing = m_sending = false;
    m_shutdown.setFuture(QtConcurrent::run(&m_lifecycle, [receiver = std::move(m_receiver)] {
        uiplay_string_free(uiplay_stop(receiver.get()));
    }));
    emit statusChanged(message);
}

void SharedReceiver::control(const QString &action)
{
    if (!m_canControl || m_sending)
        return;
    UiPlayCommand command;
    if (action == "previous")
        command = UIPLAY_PREVIOUS;
    else if (action == "next")
        command = UIPLAY_NEXT;
    else if (action == "playpause" || (action == "play" && !m_playing)
             || (action == "pause" && m_playing))
        command = UIPLAY_TOGGLE;
    else
        return;
    const auto receiver = m_receiver;
    m_sending = true;
    QtConcurrent::run([receiver, command] {
        return takeString(uiplay_control(receiver.get(), command));
    }).then(this, [this, receiver](const QString &error) {
        if (receiver != m_receiver)
            return;
        m_sending = false;
        if (!error.isEmpty())
            emit commandFailed(error);
    });
}

void SharedReceiver::refresh()
{
    const auto view = snapshot(m_receiver.get());
    if (view.isEmpty() || view.value("playback") == "stopped") {
        stop(tr("The built-in receiver stopped unexpectedly."));
        return;
    }
    m_playing = view.value("playback") == "playing";
    m_canControl = view.value("can_control").toBool();
    const auto revision = view.value("audio_revision").toInteger();
    if (m_sink && (revision != m_audioRevision || !m_playing)) {
        m_sink->reset();
        m_sink.reset();
    }
    m_audioRevision = revision;
    if (m_playing && !m_sink) {
        QAudioFormat format;
        format.setSampleRate(44100);
        format.setChannelCount(2);
        format.setSampleFormat(QAudioFormat::Int16);
        const auto device = QMediaDevices::defaultAudioOutput();
        if (!device.isFormatSupported(format)) {
            stop(tr("Select an audio output that supports 44.1 kHz stereo and start again."));
            return;
        }
        m_sink = std::make_unique<QAudioSink>(device, format);
        m_sink->setBufferSize(format.bytesForDuration(60000));
        m_sink->start(this);
    }
    if (m_sink && m_sink->state() == QAudio::StoppedState) {
        stop(tr("Audio output stopped. Check the output device and start again."));
        return;
    }
    const auto artwork = view.value("artwork_revision").toInteger();
    if (m_artRevision != artwork)
        updateArtwork(artwork);
    emit updated(view, m_art ? QUrl::fromLocalFile(m_art->fileName()).toString() : QString());
}

void SharedReceiver::updateArtwork(qint64 revision)
{
    m_art.reset();
    m_artRevision = revision;
    const auto size = uiplay_artwork(m_receiver.get(), revision, nullptr, 0);
    if (!size)
        return;
    QByteArray bytes(qsizetype(size), '\0');
    if (uiplay_artwork(m_receiver.get(), revision, reinterpret_cast<uint8_t *>(bytes.data()), size) != size)
        return;
    // MPRIS needs a URL. Give each image a private, short-lived local file.
    auto file = std::make_unique<QTemporaryFile>();
    if (file->open() && file->write(bytes) == bytes.size() && file->flush()) {
        file->close();
        m_art = std::move(file);
    }
}

qint64 SharedReceiver::bytesAvailable() const
{
    return maxAudioBytes + QIODevice::bytesAvailable();
}

qint64 SharedReceiver::readData(char *data, qint64 size)
{
    // The audio backend must never wait for the sender. Silence on underrun.
    const qint64 count = std::min(maxAudioBytes, size - size % 4);
    if (count <= 0)
        return 0;
    std::memset(data, 0, size_t(count));
    uiplay_read_pcm(m_receiver.get(), reinterpret_cast<uint8_t *>(data), size_t(count));
    return count;
}
