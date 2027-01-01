#include "appcontroller.h"
#include "metadatareader.h"
#include "mprisservice.h"
#include "discordrpc.h"
#include "audioanalyzer.h"

#include <QBuffer>
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QImage>
#include <QImageReader>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QNetworkProxy>
#include <QPalette>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrlQuery>

#include <limits>
#include <sys/stat.h>
#include <utility>

static constexpr qsizetype maxLogCharacters = 100'000;

static bool validProvider(const QString &provider)
{
    return provider == QStringLiteral("shairport") || provider == QStringLiteral("uxplay");
}

AppController::AppController(QObject *parent, QNetworkAccessManager *artNetwork)
    : QObject(parent), m_artNetwork(artNetwork ? artNetwork : new QNetworkAccessManager(this))
{
    m_accentColor = QGuiApplication::palette().highlight().color();
    m_dacpNetwork.setProxy(QNetworkProxy::NoProxy);
    QDir().mkpath(configPath());
    QJsonObject object;
    const QString error = readSettings(object);
    if (!error.isEmpty()) {
        // Never turn a previously disabled integration on because a file was damaged.
        appendLog(error);
    } else {
        const auto enabled = [&object](const QString &key) {
            // Preserve the existing behavior of older settings with no switches.
            const QJsonValue value = object.value(key);
            return value.isUndefined() || value.toBool();
        };
        m_options = {enabled(QStringLiteral("VisualizerEnabled")),
                     enabled(QStringLiteral("DiscordEnabled")),
                     enabled(QStringLiteral("ArtworkUploadsEnabled"))};
        const QString name = object.value(QStringLiteral("Name")).toString().trimmed();
        const QString provider = object.value(QStringLiteral("Provider")).toString();
        if (!name.isEmpty())
            m_receiverName = name;
        if (validProvider(provider))
            m_provider = provider;
    }

    connect(&m_receiver, &QProcess::readyReadStandardOutput, this, &AppController::readStandardOutput);
    connect(&m_receiver, &QProcess::readyReadStandardError, this, &AppController::readStandardError);
    connect(&m_receiver, &QProcess::finished, this, &AppController::receiverFinished);
    m_progressStatusTimer.setInterval(5000);
    m_progressStatusTimer.setSingleShot(true);
    connect(&m_progressStatusTimer, &QTimer::timeout, this, [this] { setPlaying(false); });
    m_shairportTick.setSingleShot(true);
    m_shairportTick.setTimerType(Qt::PreciseTimer);
    connect(&m_shairportTick, &QTimer::timeout, this, [this] { syncShairportClock(m_playing); });
    m_mpris = new MprisService(this, this);
    if (m_options.discord)
        m_discord = new DiscordRpc(this, this);
    m_audioAnalyzer = new AudioAnalyzer(this);
    connect(m_audioAnalyzer, &AudioAnalyzer::levelsChanged,
            this, &AppController::visualizerLevelsChanged);
    const auto updateCapture = [this] {
        m_audioAnalyzer->setActive(m_options.visualizer && running() && !m_title.isEmpty() && m_playing);
    };
    connect(this, &AppController::nowPlayingChanged, this, updateCapture);
    connect(this, &AppController::runningChanged, this, updateCapture);
    connect(this, &AppController::settingsChanged, this, updateCapture);
}

AppController::~AppController()
{
    stopReceiver();
    clearUploadedArt();
}

bool AppController::running() const
{
    return m_receiver.state() != QProcess::NotRunning;
}

QVariantList AppController::visualizerLevels() const
{
    return m_audioAnalyzer ? m_audioAnalyzer->levels() : QVariantList(12, 0.0);
}

void AppController::setReceiverName(const QString &value)
{
    if (m_receiverName == value)
        return;
    m_receiverName = value;
    emit settingsChanged();
}

void AppController::setProvider(const QString &value)
{
    if (m_provider == value)
        return;
    m_provider = value;
    emit settingsChanged();
}

QString AppController::readSettings(QJsonObject &settings) const
{
    QFile file(configPath(QStringLiteral("settings.json")));
    const QFileInfo info(file);
    const QFileInfo directory(configPath());
    if (!info.exists() && !info.isSymLink() && directory.isDir()
        && directory.isExecutable() && directory.isReadable())
        return {};
    if (!info.isFile() || !file.open(QIODevice::ReadOnly))
        return tr("Cannot read %1. Check the file and its permissions.").arg(file.fileName());
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (file.error() != QFile::NoError || !document.isObject())
        return tr("Cannot load %1. Repair the settings file before saving.").arg(file.fileName());
    settings = document.object();
    return {};
}

void AppController::saveSettings()
{
    writeSettings(m_receiverName.trimmed(), m_provider, m_options);
}

QString AppController::writeSettings(const QString &name, const QString &provider, Options options)
{
    QJsonObject settings;
    QString error;
    if (name.isEmpty())
        error = tr("Enter an AirPlay receiver name.");
    else if (!validProvider(provider))
        error = tr("Select a supported receiver provider.");
    else
        error = readSettings(settings);

    if (error.isEmpty()) {
        settings.insert(QStringLiteral("Name"), name);
        settings.insert(QStringLiteral("Provider"), provider);
        settings.insert(QStringLiteral("VisualizerEnabled"), options.visualizer);
        settings.insert(QStringLiteral("DiscordEnabled"), options.discord);
        settings.insert(QStringLiteral("ArtworkUploadsEnabled"), options.artworkUploads);
        QSaveFile file(configPath(QStringLiteral("settings.json")));
        const QByteArray data = QJsonDocument(settings).toJson();
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
            error = tr("Failed to save settings: %1").arg(file.errorString());
    }
    if (!error.isEmpty())
        appendLog(error);
    return error;
}

QString AppController::applySettings(const QString &name, const QString &provider)
{
    return commitSettings(name.trimmed(), provider, m_options, true);
}

QString AppController::applyPreferences(const QString &name, const QString &provider,
                                        bool visualizer, bool discord, bool artworkUploads)
{
    const QString trimmedName = name.trimmed();
    const bool restart = !running() || trimmedName != m_receiverName || provider != m_provider;
    return commitSettings(trimmedName, provider, {visualizer, discord, artworkUploads}, restart);
}

QString AppController::commitSettings(const QString &name, const QString &provider, Options options, bool restart)
{
    const QString error = writeSettings(name, provider, options);
    if (!error.isEmpty())
        return error;

    m_receiverName = name;
    m_provider = provider;
    m_options = options;
    if (!options.discord)
        delete std::exchange(m_discord, nullptr);
    if (!options.artworkUploads) {
        const bool hadRemoteArt = !m_remoteAlbumArt.isEmpty();
        m_authToken.clear();
        clearUploadedArt();
        if (hadRemoteArt)
            emit nowPlayingChanged();
    }
    if (restart)
        stopReceiver();
    if (options.discord && !m_discord)
        m_discord = new DiscordRpc(this, this);
    emit settingsChanged();
    if (restart)
        startReceiver();
    return {};
}

QString AppController::configPath(const QString &file) const
{
    const QString directory = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
                              + QStringLiteral("/uiplay");
    return file.isEmpty() ? directory : directory + QLatin1Char('/') + file;
}

bool AppController::executableAvailable(const QString &name) const
{
    return !QStandardPaths::findExecutable(name).isEmpty();
}

static QString hostReceiver(const QString &preferred)
{
    // One portal round trip. "which" can return a nonzero exit code when
    // only one program is installed, but still prints the path it found.
    QStringList arguments{QStringLiteral("--host"), QStringLiteral("which"),
                          QStringLiteral("shairport-sync"), QStringLiteral("uxplay")};
    if (preferred == QStringLiteral("uxplay"))
        arguments.swapItemsAt(2, 3);
    QProcess probe;
    probe.start(QStringLiteral("flatpak-spawn"), arguments);
    if (!probe.waitForFinished(3000) || probe.exitStatus() != QProcess::NormalExit)
        return {};
    for (const auto &line : probe.readAllStandardOutput().split('\n')) {
        const QFileInfo path(QFile::decodeName(line));
        if (!path.isAbsolute())
            continue;
        if (path.fileName() == QStringLiteral("shairport-sync"))
            return QStringLiteral("shairport");
        if (path.fileName() == QStringLiteral("uxplay"))
            return QStringLiteral("uxplay");
    }
    return {};
}

void AppController::startReceiver()
{
    if (running())
        return;

    QString selected = m_provider;
    const bool flatpak = qEnvironmentVariableIsSet("FLATPAK_ID");
    if (flatpak)
        selected = hostReceiver(m_provider);
    else if (selected == QStringLiteral("shairport") && !executableAvailable(QStringLiteral("shairport-sync")))
        selected = executableAvailable(QStringLiteral("uxplay")) ? QStringLiteral("uxplay") : QString();
    else if (selected == QStringLiteral("uxplay") && !executableAvailable(QStringLiteral("uxplay")))
        selected = executableAvailable(QStringLiteral("shairport-sync")) ? QStringLiteral("shairport") : QString();
    if (selected.isEmpty()) {
        appendLog(QStringLiteral("Neither Shairport Sync nor UxPlay is installed."));
        return;
    }
    if (selected != m_provider)
        appendLog(QStringLiteral("Selected provider is unavailable; using %1.").arg(selected));

    // Flatpak launches the receiver on the host, which must be able to see
    // these paths. Each process gets its own private directory beside settings.
    auto session = std::make_unique<QTemporaryDir>(configPath(QStringLiteral("receiver-XXXXXX")));
    if (!session->isValid()) {
        appendLog(tr("Failed to create receiver directory: %1").arg(session->errorString()));
        return;
    }
    if (selected == QStringLiteral("shairport")) {
        const QString pipe = session->filePath(QStringLiteral("shairport-metadata"));
        if (::mkfifo(QFile::encodeName(pipe).constData(), 0600) != 0) {
            appendLog(tr("Failed to create Shairport metadata pipe."));
            return;
        }
        const QString config = session->filePath(QStringLiteral("shairport-sync.conf"));
        const QByteArray contents = "general = {\n  dbus_service_bus = \"session\";\n"
                                    "  mpris_service_bus = \"session\";\n};\n";
        QFile file(config);
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)
            || file.write(contents) != contents.size() || !file.flush()) {
            appendLog(tr("Failed to create Shairport configuration: %1").arg(file.errorString()));
            return;
        }
        file.close();

        m_metadataReader = new MetadataReader(pipe, this);
        // The QThread object lives on the UI thread. Use it as the context so
        // destroying this reader also drops its queued events on restart.
        connect(m_metadataReader, &MetadataReader::item, m_metadataReader,
                [this](const QString &kind, const QString &code, const QByteArray &data) {
                    handleMetadata(kind, code, data);
                });
        connect(m_metadataReader, &MetadataReader::error, m_metadataReader,
                [this](const QString &message) { appendLog(message); });
        m_metadataReader->start();
        m_receiver.setProgram(QStringLiteral("shairport-sync"));
        m_receiver.setArguments({QStringLiteral("-c"), config, QStringLiteral("-a"), m_receiverName,
                                 QStringLiteral("-M"), QStringLiteral("--metadata-pipename=%1").arg(pipe),
                                 QStringLiteral("-g")});
    } else {
        m_receiver.setProgram(QStringLiteral("stdbuf"));
        m_receiver.setArguments({QStringLiteral("-oL"), QStringLiteral("uxplay"), QStringLiteral("-n"),
                                 m_receiverName, QStringLiteral("-ca"), session->filePath(QStringLiteral("albumart.png")),
                                 QStringLiteral("-dacp"), session->filePath(QStringLiteral("uxplay.dacp")),
                                 QStringLiteral("-async")});
        sanitizeAppImageEnvironment();
    }

    if (flatpak) {
        QStringList hostArguments{QStringLiteral("--host"), QStringLiteral("--watch-bus"),
                                  m_receiver.program()};
        hostArguments.append(m_receiver.arguments());
        m_receiver.setProgram(QStringLiteral("flatpak-spawn"));
        m_receiver.setArguments(hostArguments);
    }

    m_sessionDir = std::move(session);
    appendLog(QStringLiteral("Starting %1 receiver…").arg(selected));
    ++m_receiverSession;
    m_requestedPlaying.reset();
    m_receiver.start();
    if (!m_receiver.waitForStarted(3000)) {
        appendLog(QStringLiteral("Failed to start receiver: %1").arg(m_receiver.errorString()));
        resetSession();
    }
    emit runningChanged();
}

void AppController::stopReceiver()
{
    if (!running())
        return;
    m_receiver.terminate();
    if (!m_receiver.waitForFinished(2000)) {
        m_receiver.kill();
        m_receiver.waitForFinished(1000);
    }
}

void AppController::restartReceiver()
{
    applySettings(m_receiverName, m_provider);
}

void AppController::readStandardOutput()
{
    consumeOutput(QProcess::StandardOutput, m_receiver.readAllStandardOutput());
}

void AppController::readStandardError()
{
    consumeOutput(QProcess::StandardError, m_receiver.readAllStandardError());
}

void AppController::consumeOutput(QProcess::ProcessChannel channel, QByteArray bytes, bool final)
{
    const bool isError = channel == QProcess::StandardError;
    auto &buffer = isError ? m_stderrBuffer : m_stdoutBuffer;
    if (final)
        bytes += '\n';
    // Scan only the new bytes. A partial line can end inside a UTF-8 character.
    bytes.replace('\r', '\n');
    qsizetype offset = 0;
    while (offset < bytes.size()) {
        const qsizetype newline = bytes.indexOf('\n', offset);
        const qsizetype end = newline < 0 ? bytes.size() : newline;
        const QByteArrayView part(bytes.constData() + offset, end - offset);
        constexpr qsizetype maxLineBytes = 4 * maxLogCharacters;
        if (!buffer.discarding && buffer.pending.size() + part.size() > maxLineBytes) {
            // Discard through the delimiter so a suffix cannot become a new event.
            buffer.pending.clear();
            buffer.discarding = true;
            appendLog(tr("Skipped oversized receiver line."));
        }
        if (newline < 0) {
            if (!buffer.discarding)
                buffer.pending.append(part);
            return;
        }
        if (!buffer.discarding) {
            QByteArrayView lineBytes = part;
            if (!buffer.pending.isEmpty()) {
                buffer.pending.append(part);
                lineBytes = buffer.pending;
            }
            const QString line = QString::fromUtf8(lineBytes).trimmed();
            if (!line.isEmpty()) {
                appendLog(isError ? QStringLiteral("[STDERR] ") + line : line);
                if (!isError && !final)
                    parseReceiverLine(line);
            }
        }
        buffer = {};
        offset = newline + 1;
    }
}

void AppController::receiverFinished(int exitCode, QProcess::ExitStatus status)
{
    consumeOutput(QProcess::StandardOutput, m_receiver.readAllStandardOutput(), true);
    consumeOutput(QProcess::StandardError, m_receiver.readAllStandardError(), true);
    resetSession();
    appendLog(QStringLiteral("Receiver stopped (exit %1%2).").arg(exitCode).arg(
        status == QProcess::CrashExit ? QStringLiteral(", crashed") : QString()));
    emit runningChanged();
}

void AppController::appendLog(const QString &line)
{
    if (line.isEmpty())
        return;
    m_logs += line + QLatin1Char('\n');
    if (m_logs.size() > maxLogCharacters) {
        qsizetype start = m_logs.size() - maxLogCharacters;
        if (m_logs[start].isLowSurrogate())
            ++start;
        m_logs.remove(0, start);
    }
    emit logsChanged();
}

static void markDisconnected(QVariant &entry)
{
    auto device = entry.toMap();
    device[QStringLiteral("connected")] = false;
    device.remove(QStringLiteral("socket"));
    device.remove(QStringLiteral("format"));
    entry = device;
}

void AppController::parseReceiverLine(const QString &line)
{
    auto capture = [&line](const char *pattern) {
        // Only the fixed expressions below are cached, never receiver input.
        static thread_local QHash<QString, QRegularExpression> expressions;
        const QString key = QString::fromLatin1(pattern);
        auto it = expressions.constFind(key);
        if (it == expressions.cend())
            it = expressions.insert(key, QRegularExpression(key));
        return it->match(line);
    };
    auto readField = [&line](const QString &key, QString &field) {
        if (!line.startsWith(key))
            return false;
        // Trimming UxPlay output turns an explicit empty field into just its key.
        if (line.size() == key.size())
            field.clear();
        else if (line[key.size()].isSpace())
            field = line.sliced(key.size() + 1);
        else
            return false;
        return true;
    };

    // A new socket may be a probe. Only a connection request binds it to a
    // sender, and the device list can be edited independently of that binding.
    QRegularExpressionMatch match;
    if ((match = capture("^Accepted .* client on socket (.+)$")).hasMatch()) {
        m_pendingSocket = match.captured(1);
        return;
    }
    if ((match = capture("^Connection closed for socket (.+)$")).hasMatch()) {
        const QString socket = match.captured(1);
        if (socket == m_pendingSocket)
            m_pendingSocket.clear();
        if (socket == m_senderSocket) {
            m_uxplayDisconnected = true;
            clearSender();
        }
        detachSocket(socket);
        return;
    }
    if ((match = capture("^connection request from (.*) with deviceID = (.+)$")).hasMatch()) {
        m_uxplayDisconnected = false;
        setCurrentDeviceId(match.captured(2));
        if (!m_pendingSocket.isEmpty()) {
            if (m_senderSocket != m_pendingSocket)
                detachSocket(m_pendingSocket);
            m_senderSocket = std::exchange(m_pendingSocket, {});
        }
        updateUxPlayDevice(match.captured(1));
        return;
    }
    // Before the first connection, metadata may arrive early. After an
    // explicit disconnect, delayed updates belong to the retired stream.
    if (m_uxplayDisconnected)
        return;

    QString title;
    if (readField(QStringLiteral("Title:"), title)) {
        if (title == m_title)
            return;
        // Progress can arrive before the first title. Only retire a clock that
        // belonged to a named track, and keep the receiver's play/pause state.
        const bool replacing = !m_title.isEmpty();
        if (replacing)
            resetProgress();
        m_title = std::move(title);
        if (!m_title.isEmpty())
            ++m_trackSerial;
        // Publish the new track before progress so MPRIS won't report a seek.
        emit nowPlayingChanged();
        if (replacing)
            emit progressChanged();
        else
            syncShairportClock(m_playing);
    } else if (readField(QStringLiteral("Artist:"), m_artist)
               || readField(QStringLiteral("Album:"), m_album)
               || readField(QStringLiteral("Genre:"), m_genre))
        emit nowPlayingChanged();
    else if ((match = capture("audio progress \\(min:sec\\):\\s*(\\d+:\\d+);\\s*remaining:\\s*(\\d+:\\d+);\\s*track length\\s*(\\d+:\\d+)")).hasMatch()) {
        const int position = parseTime(match.captured(1));
        const int remaining = parseTime(match.captured(2));
        const int length = parseTime(match.captured(3));
        if (match.capturedEnd() != line.size() || position < 0 || remaining < 0 || length < 0
            || (length > 0 && (position > length || remaining > length)))
            return;

        // UxPlay can keep reporting the same position while paused.
        const bool moved = position != m_progressSeconds;
        const bool first = !m_lengthSeconds && length > 0;
        setProgress(position, length);
        if (moved || (first && m_playing)) {
            setPlaying(true);
            m_progressStatusTimer.start();
        }
    } else if (line == QStringLiteral("Playback started") || line == QStringLiteral("Playback resumed")) {
        setPlaying(true);
    } else if (line == QStringLiteral("Playback paused")) {
        setPlaying(false);
    } else if (line == QStringLiteral("Playback ended")) {
        clearPlayback();
    } else if ((match = capture("Client identified as User-Agent: (.*)")).hasMatch()) {
        if (auto *entry = currentDevice()) {
            auto device = entry->toMap();
            device[QStringLiteral("userAgent")] = match.captured(1);
            device[QStringLiteral("connected")] = true;
            *entry = device;
            emit devicesChanged();
        }
    } else if ((match = capture("start audio connection, format (.*)")).hasMatch()) {
        if (auto *entry = currentDevice()) {
            auto device = entry->toMap();
            device[QStringLiteral("format")] = match.captured(1);
            *entry = device;
            emit devicesChanged();
        }
    } else if (line.contains(QStringLiteral("coverart size"))) {
        if (capture("coverart size\\s+0+\\b").hasMatch()) {
            clearAlbumArt();
        } else {
            QFile file(m_sessionDir->filePath(QStringLiteral("albumart.png")));
            if (file.open(QIODevice::ReadOnly))
                setAlbumArt(file.readAll(), false);
        }
    }
}

void AppController::handleMetadata(const QString &kind, const QString &code, const QByteArray &data)
{
    // Cover images can be several megabytes. Handle the bytes before decoding text.
    if (kind == QStringLiteral("ssnc") && code == QStringLiteral("PICT")) {
        appendLog(QStringLiteral("coverart size %1").arg(data.size()));
        setAlbumArt(data, true);
        return;
    }
    const QString value = QString::fromUtf8(data);
    QString line;
    if (kind == QStringLiteral("core") && code == QStringLiteral("minm")) line = QStringLiteral("Title: %1").arg(value);
    else if (kind == QStringLiteral("core") && code == QStringLiteral("asar")) line = QStringLiteral("Artist: %1").arg(value);
    else if (kind == QStringLiteral("core") && code == QStringLiteral("asal")) line = QStringLiteral("Album: %1").arg(value);
    else if (kind == QStringLiteral("core") && code == QStringLiteral("asgn")) line = QStringLiteral("Genre: %1").arg(value);
    else if (kind == QStringLiteral("ssnc") && code == QStringLiteral("conn")) {
        // Retire an interrupted stream, but preserve any Active-Remote
        // supplied by GET /info before the first SETUP.
        if (!m_clientIp.isEmpty() || !m_currentDeviceId.isEmpty() || !m_shairportDevice.isEmpty())
            disconnectShairportSender();
        m_clientIp = value;
    } else if (kind == QStringLiteral("ssnc") && code == QStringLiteral("cdid")) {
        if (!m_currentDeviceId.isEmpty() && value != m_currentDeviceId)
            disconnectShairportSender();
        setCurrentDeviceId(value);
        updateShairportDevice();
    } else if (kind == QStringLiteral("ssnc") && code == QStringLiteral("clip")) m_clientIp = value;
    else if (kind == QStringLiteral("ssnc") && code == QStringLiteral("dapo")) m_dacpPort = value.toUShort();
    else if (kind == QStringLiteral("ssnc") && code == QStringLiteral("acre")) m_activeRemote = value;
    else if (kind == QStringLiteral("ssnc") && code == QStringLiteral("snam")) {
        m_shairportDevice[QStringLiteral("name")] = value;
        updateShairportDevice();
    } else if (kind == QStringLiteral("ssnc") && code == QStringLiteral("snua")) {
        appendLog(QStringLiteral("Client identified as User-Agent: %1").arg(value));
        m_shairportDevice[QStringLiteral("userAgent")] = value;
        updateShairportDevice();
    } else if (kind == QStringLiteral("ssnc") && code == QStringLiteral("pbeg")) line = QStringLiteral("Playback started");
    else if (kind == QStringLiteral("ssnc") && code == QStringLiteral("prsm")) line = QStringLiteral("Playback resumed");
    else if (kind == QStringLiteral("ssnc") && code == QStringLiteral("paus")) line = QStringLiteral("Playback paused");
    else if (kind == QStringLiteral("ssnc") && code == QStringLiteral("pend")) {
        appendLog(QStringLiteral("Playback ended"));
        disconnectShairportSender();
        return;
    } else if (kind == QStringLiteral("core") && code == QStringLiteral("asfm")) {
        appendLog(QStringLiteral("start audio connection, format %1").arg(value));
        m_shairportDevice[QStringLiteral("format")] = value;
        updateShairportDevice();
    } else if (kind == QStringLiteral("ssnc") && code == QStringLiteral("prgr")) {
        const QStringList frames = value.split(QLatin1Char('/'));
        if (frames.size() != 3)
            return;
        bool validStart, validCurrent, validEnd;
        const quint32 start = frames[0].toUInt(&validStart);
        const quint32 current = frames[1].toUInt(&validCurrent);
        const quint32 end = frames[2].toUInt(&validEnd);
        // RTP timestamps wrap, so subtract in unsigned 32-bit arithmetic.
        const quint32 position = current - start, length = end - start;
        if (!validStart || !validCurrent || !validEnd || position > length)
            return;

        // Shairport reports playback state separately. Its progress updates
        // can be sparse, including while playback continues normally.
        appendLog(QStringLiteral("audio progress (min:sec): %1; remaining: %2; track length %3")
                      .arg(formatTime(position / 44100), formatTime((length - position) / 44100),
                           formatTime(length / 44100)));
        m_shairportClock = ShairportClock{qint64(position) * 1000 / 44100, {}};
        setProgress(position / 44100, length / 44100);
        syncShairportClock(m_playing);
        return;
    }
    if (!line.isEmpty()) {
        appendLog(line);
        parseReceiverLine(line);
    }
}

void AppController::setCurrentDeviceId(const QString &id)
{
    if (id == m_currentDeviceId)
        return;
    // A device ID can arrive after its first metadata. Only discard a known
    // previous sender's track when switching devices.
    if (!m_currentDeviceId.isEmpty())
        clearSender();
    m_currentDeviceId = id;
}

void AppController::detachSocket(const QString &socket)
{
    for (QVariant &entry : m_devices) {
        if (entry.toMap().value(QStringLiteral("socket")).toString() == socket) {
            markDisconnected(entry);
            emit devicesChanged();
            break;
        }
    }
}

QVariant *AppController::currentDevice()
{
    for (QVariant &entry : m_devices) {
        if (entry.toMap().value(QStringLiteral("deviceId")).toString() == m_currentDeviceId)
            return &entry;
    }
    return nullptr;
}

QVariantList AppController::devices() const
{
    // Display an unidentified sender only during its session. Its name
    // must never become a persistent key or an upload ID.
    QVariantList devices = m_devices;
    if (m_currentDeviceId.isEmpty() && !m_shairportDevice.value(QStringLiteral("name")).toString().isEmpty())
        devices.append(m_shairportDevice);
    return devices;
}

void AppController::updateShairportDevice()
{
    // Merge fields regardless of order. AirPlay 2 can omit the user agent.
    m_shairportDevice[QStringLiteral("deviceId")] = m_currentDeviceId;
    m_shairportDevice[QStringLiteral("connected")] = true;
    if (!m_currentDeviceId.isEmpty()) {
        if (auto *entry = currentDevice())
            *entry = m_shairportDevice;
        else
            m_devices.append(m_shairportDevice);
    }
    emit devicesChanged();
}

void AppController::disconnectShairportSender()
{
    if (auto *entry = currentDevice()) {
        markDisconnected(*entry);
        emit devicesChanged();
    }
    clearSender();
}

void AppController::updateUxPlayDevice(const QString &name)
{
    auto *entry = currentDevice();
    QVariantMap device = entry ? entry->toMap()
                               : QVariantMap{{QStringLiteral("deviceId"), m_currentDeviceId},
                                             {QStringLiteral("connected"), false}};
    device[QStringLiteral("name")] = name;
    if (!m_senderSocket.isEmpty())
        device[QStringLiteral("socket")] = m_senderSocket;
    if (entry)
        *entry = device;
    else
        m_devices.append(device);
    emit devicesChanged();
}

void AppController::forgetDevice(const QString &deviceId)
{
    for (qsizetype index = m_devices.size() - 1; index >= 0; --index)
        if (m_devices[index].toMap().value(QStringLiteral("deviceId")).toString() == deviceId)
            m_devices.removeAt(index);
    emit devicesChanged();
}

static QColor artworkAccent(const QImage &artwork)
{
    QHash<quint16, QPair<int, QColor>> colors;
    for (int y = 0; y < artwork.height(); ++y) {
        for (int x = 0; x < artwork.width(); ++x) {
            const QColor color = artwork.pixelColor(x, y);
            if (color.alpha() < 128)
                continue;
            const int lightness = color.lightness();
            if (lightness < 22 || lightness > 238)
                continue;
            const quint16 key = quint16((color.red() >> 3) << 10)
                                | quint16((color.green() >> 3) << 5)
                                | quint16(color.blue() >> 3);
            auto &bucket = colors[key];
            ++bucket.first;
            bucket.second = color;
        }
    }
    double bestScore = -1.0;
    QColor dominant;
    for (auto iterator = colors.cbegin(); iterator != colors.cend(); ++iterator) {
        const QColor color = iterator.value().second;
        const double saturation = color.hsvSaturationF();
        const double score = iterator.value().first * (0.35 + saturation * 0.65);
        if (score > bestScore) {
            bestScore = score;
            dominant = color;
        }
    }
    if (!dominant.isValid())
        return QGuiApplication::palette().highlight().color();

    // Keep accents legible against both light and dark Plasma themes.
    if (dominant.lightness() < 70)
        return dominant.lighter(150);
    if (dominant.lightness() > 205)
        return dominant.darker(125);
    return dominant;
}

void AppController::setAlbumArt(const QByteArray &data, bool saveToDisk)
{
    if (data.isEmpty()) {
        clearAlbumArt();
        return;
    }
    const QByteArray hash = QCryptographicHash::hash(data, QCryptographicHash::Sha256);
    if (hash == m_lastArtHash) {
        if (!m_artReply && m_remoteAlbumArt.isEmpty())
            uploadAlbumArt(data);
        return;
    }
    // Ask the decoder for only the pixels used by the accent color calculation.
    QBuffer buffer;
    buffer.setData(data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setScaledSize(QSize(64, 64));
    const QImage artwork = reader.read();
    if (artwork.isNull()) {
        appendLog(tr("Invalid album art: %1").arg(reader.errorString()));
        clearAlbumArt();
        return;
    }
    const QString path = m_sessionDir->filePath(QStringLiteral("albumart.png"));
    if (saveToDisk) {
        QSaveFile art(path);
        if (!art.open(QIODevice::WriteOnly) || art.write(data) != data.size() || !art.commit()) {
            appendLog(tr("Failed to save album art: %1").arg(art.errorString()));
            clearAlbumArt();
            return;
        }
    }
    const QColor accent = artworkAccent(artwork);
    if (accent != m_accentColor) {
        m_accentColor = accent;
        emit accentColorChanged();
    }
    m_lastArtHash = hash;
    m_remoteAlbumArt.clear();
    m_albumArt = QUrl::fromLocalFile(path).toString() + QStringLiteral("?v=%1").arg(++m_artRevision);
    emit nowPlayingChanged();
    uploadAlbumArt(data);
}

void AppController::resetSession()
{
    // Stop the reader before removing its FIFO and queued metadata.
    delete std::exchange(m_metadataReader, nullptr);
    m_sessionDir.reset();
    m_stdoutBuffer = {};
    m_stderrBuffer = {};
    for (auto &entry : m_devices)
        markDisconnected(entry);
    if (!m_devices.isEmpty())
        emit devicesChanged();
    m_pendingSocket.clear();
    m_uxplayDisconnected = false;
    clearSender();
}

void AppController::clearSender()
{
    for (QNetworkReply *reply : m_dacpNetwork.findChildren<QNetworkReply *>()) {
        // An old control failure must not trigger a fallback for a new sender.
        disconnect(reply, nullptr, this, nullptr);
        reply->abort();
        reply->deleteLater();
    }
    m_authToken.clear();
    const bool temporaryDevice = m_currentDeviceId.isEmpty() && !m_shairportDevice.isEmpty();
    m_shairportDevice.clear();
    m_currentDeviceId.clear();
    if (temporaryDevice)
        emit devicesChanged();
    m_senderSocket.clear();
    m_clientIp.clear();
    m_dacpPort = 0;
    m_activeRemote.clear();
    clearPlayback();
}

void AppController::clearUploadedArt()
{
    m_pendingArt.clear();
    m_remoteAlbumArt.clear();
    if (auto reply = std::exchange(m_artReply, nullptr))
        reply->abort();
}

void AppController::clearAlbumArt()
{
    clearUploadedArt();
    m_lastArtHash.clear();
    m_albumArt.clear();
    const QColor highlight = QGuiApplication::palette().highlight().color();
    if (highlight != m_accentColor) {
        m_accentColor = highlight;
        emit accentColorChanged();
    }
    emit nowPlayingChanged();
}

void AppController::clearPlayback()
{
    // The receiver process can serve many streams. Late control replies and
    // the old inactivity timer must not change the next stream's state.
    ++m_receiverSession;
    m_requestedPlaying.reset();
    resetProgress();
    m_title.clear(); m_artist.clear(); m_album.clear(); m_genre.clear();
    // An empty title means stopped. The next title can arrive without a start event.
    m_playing = true;
    clearAlbumArt();
    emit progressChanged();
}

void AppController::setPlaying(bool playing)
{
    m_progressStatusTimer.stop();
    if (m_playing == playing)
        return;
    syncShairportClock(playing);
    m_playing = playing;
    emit nowPlayingChanged();
}

void AppController::resetProgress()
{
    m_progressStatusTimer.stop();
    m_shairportTick.stop();
    m_shairportClock.reset();
    m_progressSeconds = 0;
    m_lengthSeconds = 0;
}

void AppController::syncShairportClock(bool playing)
{
    if (!m_shairportClock)
        return;

    // The receiver supplies an RTP timestamp, not necessarily a tick each
    // second. Measure from that anchor so a late UI callback never adds drift.
    auto &clock = *m_shairportClock;
    const qint64 end = qint64(m_lengthSeconds) * 1000;
    const qint64 elapsed = clock.timer.isValid() ? clock.timer.elapsed() : 0;
    const qint64 position = qMin(end, clock.positionMs + elapsed);
    if (playing && !m_title.isEmpty() && position < end) {
        if (!clock.timer.isValid())
            clock.timer.start();
        m_shairportTick.start(int(1000 - position % 1000));
    } else {
        m_shairportTick.stop();
        clock.positionMs = position;
        clock.timer.invalidate();
    }
    setProgress(int(position / 1000), m_lengthSeconds);
}

void AppController::setProgress(int position, int length)
{
    if (m_progressSeconds == position && m_lengthSeconds == length)
        return;
    m_progressSeconds = position;
    m_lengthSeconds = length;
    emit progressChanged();
}

int AppController::parseTime(const QString &value)
{
    const QStringList parts = value.split(QLatin1Char(':'));
    if (parts.size() != 2 || parts[1].size() > 2)
        return -1;
    bool validMinutes, validSeconds;
    const int minutes = parts[0].toInt(&validMinutes);
    const int seconds = parts[1].toInt(&validSeconds);
    if (!validMinutes || !validSeconds || minutes < 0 || seconds < 0 || seconds >= 60
        || minutes > (std::numeric_limits<int>::max() - seconds) / 60)
        return -1;
    return minutes * 60 + seconds;
}

QString AppController::formatTime(int seconds)
{
    return QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

QString AppController::progressText() const { return formatTime(m_progressSeconds); }
QString AppController::lengthText() const { return formatTime(m_lengthSeconds); }

void AppController::playbackControl(const QString &control)
{
    if (!running() || m_title.isEmpty())
        return;
    const QString method = control == QStringLiteral("previous") ? QStringLiteral("Previous")
                           : control == QStringLiteral("next") ? QStringLiteral("Next")
                                                               : QStringLiteral("PlayPause");
    const QString dacpCommand = control == QStringLiteral("previous") ? QStringLiteral("previtem")
                                : control == QStringLiteral("next") ? QStringLiteral("nextitem")
                                                                    : QStringLiteral("playpause");
    PlaybackRequest request{dacpCommand, method, m_currentDeviceId, m_receiverSession, m_playing};
    if (dacpCommand == QStringLiteral("playpause")) {
        // Both transports use PlayPause. Keep the latest requested state
        // while a toggle is outstanding so two Pause calls cannot resume audio.
        const bool pending = m_requestedPlaying.has_value() && m_toggleDevice == m_currentDeviceId;
        const bool current = pending ? *m_requestedPlaying : m_playing;
        if ((control == QStringLiteral("play") && current)
            || (control == QStringLiteral("pause") && !current))
            return;
        m_requestedPlaying = !current;
        if (pending)
            return;
        m_toggleDevice = m_currentDeviceId;
        request.toggleId = ++m_toggleId;
    }
    sendDacpControl(request);
}

bool AppController::shouldContinue(const PlaybackRequest &request)
{
    if (!running() || request.session != m_receiverSession
        || (request.toggleId && request.toggleId != m_toggleId))
        return false;
    if (request.device != m_currentDeviceId) {
        if (request.toggleId)
            m_requestedPlaying.reset();
        return false;
    }
    if (request.toggleId && request.playing != m_playing) {
        // Receiver feedback arrived before the acknowledgement.
        finishToggle(request);
        return false;
    }
    return true;
}

void AppController::finishToggle(const PlaybackRequest &request)
{
    if (!request.toggleId)
        return;
    // Only undo an applied toggle. A failed request leaves the original state intact.
    const bool undo = request.playing != m_playing && m_requestedPlaying == request.playing;
    m_requestedPlaying.reset();
    if (undo)
        playbackControl(QStringLiteral("playpause"));
}

void AppController::sendDbusControl(const PlaybackRequest &request, bool legacy)
{
    const auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        appendLog(tr("Playback control failed: %1").arg(bus.lastError().message()));
        finishToggle(request);
        return;
    }

    const auto message = legacy
        ? QDBusMessage::createMethodCall(QStringLiteral("org.gnome.ShairportSync"),
            QStringLiteral("/org/gnome/ShairportSync"), QStringLiteral("org.gnome.ShairportSync.RemoteControl"),
            request.method)
        : QDBusMessage::createMethodCall(QStringLiteral("org.mpris.MediaPlayer2.ShairportSync"),
            QStringLiteral("/org/mpris/MediaPlayer2"), QStringLiteral("org.mpris.MediaPlayer2.Player"),
            request.method);
    auto *call = new QDBusPendingCallWatcher(bus.asyncCall(message, 2000), this);
    connect(call, &QDBusPendingCallWatcher::finished, this, [this, request, legacy, call] {
        call->deleteLater();
        if (shouldContinue(request))
            handleDbusReply(request, legacy, call->reply());
    });
}

void AppController::handleDbusReply(const PlaybackRequest &request, bool legacy, const QDBusMessage &reply)
{
    if (!legacy && reply.type() != QDBusMessage::ReplyMessage) {
        sendDbusControl(request, true);
        return;
    }
    const auto &method = request.method;
    if (reply.type() != QDBusMessage::ReplyMessage)
        appendLog(tr("Playback control failed: %1").arg(reply.errorMessage()));
    else if (method == QStringLiteral("PlayPause")) {
        setPlaying(!m_playing);
    }
    finishToggle(request);
}

void AppController::sendDacpControl(const PlaybackRequest &request)
{
    if (!m_clientIp.isEmpty() && m_dacpPort && !m_activeRemote.isEmpty()) {
        sendDacpRequest(request, m_clientIp, m_dacpPort, m_activeRemote);
        return;
    }

    QFile credentials(m_sessionDir->filePath(QStringLiteral("uxplay.dacp")));
    if (!credentials.open(QIODevice::ReadOnly)) {
        sendDbusControl(request);
        return;
    }
    QString remote = m_activeRemote;
    QString dacpId;
    const QStringList lines = QString::fromUtf8(credentials.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        const qsizetype separator = std::max(line.indexOf(QLatin1Char(':')), line.indexOf(QLatin1Char('=')));
        if (separator > 0) {
            const QString key = line.first(separator).trimmed().toLower();
            const QString value = line.sliced(separator + 1).trimmed();
            if (key == QStringLiteral("dacp-id")) dacpId = value;
            else if (key == QStringLiteral("active-remote")) remote = value;
        }
    }
    if (dacpId.isEmpty() && lines.size() >= 2) {
        dacpId = lines[0].trimmed();
        remote = lines[1].trimmed();
    }
    if (dacpId.isEmpty() || remote.isEmpty()) {
        sendDbusControl(request);
        return;
    }

    QString program = QStringLiteral("avahi-browse");
    QStringList arguments{QStringLiteral("--resolve"), QStringLiteral("--cache"),
        QStringLiteral("--parsable"), QStringLiteral("--no-db-lookup"), QStringLiteral("_dacp._tcp")};
    if (qEnvironmentVariableIsSet("FLATPAK_ID")) {
        arguments.prepend(program);
        arguments.prepend(QStringLiteral("--host"));
        program = QStringLiteral("flatpak-spawn");
    }

    auto *resolver = new QProcess(this);
    connect(resolver, &QProcess::errorOccurred, this, [this, resolver, request](QProcess::ProcessError error) {
        // Other failures (including a timeout) also emit finished.
        if (error == QProcess::FailedToStart) {
            resolver->deleteLater();
            if (shouldContinue(request))
                sendDbusControl(request);
        }
    });
    connect(resolver, &QProcess::finished, this,
            [this, resolver, request, dacpId, remote](int code, QProcess::ExitStatus status) {
        resolver->deleteLater();
        if (!shouldContinue(request))
            return;
        if (status == QProcess::NormalExit && code == 0) {
            const QString service = QStringLiteral("iTunes_Ctrl_%1").arg(dacpId);
            const auto lines = QString::fromUtf8(resolver->readAllStandardOutput()).split(QLatin1Char('\n'));
            for (const QString &line : lines) {
                const auto fields = line.split(QLatin1Char(';'));
                if (fields.size() <= 8 || fields[0] != QStringLiteral("=") || fields[3] != service)
                    continue;
                const quint16 port = fields[8].toUShort();
                if (!fields[7].isEmpty() && port) {
                    sendDacpRequest(request, fields[7], port, remote);
                    return;
                }
            }
        }
        sendDbusControl(request);
    });
    connect(&m_receiver, &QProcess::finished, resolver, &QProcess::kill);
    QTimer::singleShot(3000, resolver, &QProcess::kill);
    resolver->start(program, arguments);
}

void AppController::sendDacpRequest(const PlaybackRequest &control, const QString &host, quint16 port,
                                    const QString &remote)
{
    QUrl url;
    url.setScheme(QStringLiteral("http"));
    url.setHost(host);
    url.setPort(port);
    url.setPath(QStringLiteral("/ctrl-int/1/") + control.command);
    QNetworkRequest request(url);
    request.setTransferTimeout(5000);
    request.setRawHeader("Active-Remote", remote.toUtf8());
    request.setRawHeader("Connection", "close");
    QNetworkReply *reply = m_dacpNetwork.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, control] {
        reply->deleteLater();
        if (!shouldContinue(control))
            return;
        const auto &command = control.command;
        if (reply->error() != QNetworkReply::NoError) {
            appendLog(QStringLiteral("DACP playback control failed: %1").arg(reply->errorString()));
            sendDbusControl(control);
            return;
        } else if (command == QStringLiteral("playpause")) {
            setPlaying(!m_playing);
        }
        finishToggle(control);
    });
}

QString AppController::appSecret() const
{
    const QString environment = qEnvironmentVariable("UIPLAY_APP_SECRET");
    if (!environment.isEmpty())
        return environment;
    const QStringList candidates{
        QCoreApplication::applicationDirPath() + QStringLiteral("/../../qt/.env"),
        QDir::currentPath() + QStringLiteral("/../../qt/.env")};
    for (const QString &path : candidates) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        for (const QByteArray &line : file.readAll().split('\n'))
            if (line.startsWith("APP_SECRET="))
                return QString::fromUtf8(line.sliced(sizeof("APP_SECRET=") - 1)).trimmed();
    }
    return {};
}

void AppController::uploadAlbumArt(const QByteArray &data)
{
    if (!m_options.artworkUploads || m_currentDeviceId.isEmpty())
        return;

    // The CDN stores one file per device. Serialize writes to that file and
    // retain only the newest cover while authentication or an upload runs.
    m_pendingArt = data;
    if (m_artReply)
        return;

    const bool authenticate = m_authToken.isEmpty();
    QUrl url(authenticate ? QStringLiteral("https://uiplay.luminescent.dev/auth")
                          : QStringLiteral("https://uiplay.luminescent.dev/upload"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("device_id"), m_currentDeviceId);
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setTransferTimeout(15000);
    if (authenticate) {
        const QString secret = appSecret();
        if (secret.isEmpty()) {
            m_pendingArt.clear();
            appendLog(QStringLiteral("Album-art upload disabled: set UIPLAY_APP_SECRET."));
            return;
        }
        request.setRawHeader("X-App-Secret", secret.toUtf8());
    } else {
        request.setRawHeader("Authorization", QByteArrayLiteral("Bearer ") + m_authToken.toUtf8());
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("image/png"));
    }

    QNetworkReply *reply = m_artNetwork->post(request, authenticate ? QByteArray{} : data);
    m_artReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, authenticate, hash = m_lastArtHash] {
        reply->deleteLater();
        if (reply != m_artReply)
            return;
        m_artReply = nullptr;
        const QByteArray latest = std::exchange(m_pendingArt, {});
        if (reply->error() == QNetworkReply::AuthenticationRequiredError)
            m_authToken.clear();
        if (!authenticate && hash != m_lastArtHash) {
            uploadAlbumArt(latest);
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            appendLog((authenticate ? QStringLiteral("Album-art authentication failed: %1")
                                    : QStringLiteral("Album-art upload failed: %1")).arg(reply->errorString()));
            return;
        }
        const QString result = QString::fromUtf8(reply->readAll()).trimmed();
        if (result.isEmpty()) {
            appendLog(QStringLiteral("Empty response from album-art service."));
        } else if (authenticate) {
            m_authToken = result;
            uploadAlbumArt(latest);
        } else {
            m_remoteAlbumArt = result;
            appendLog(QStringLiteral("Uploaded album art to CDN."));
            emit nowPlayingChanged();
        }
    });
}

void AppController::sanitizeAppImageEnvironment()
{
    const QString appDir = qEnvironmentVariable("APPDIR");
    if (appDir.isEmpty())
        return;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    const QStringList pathVariables{QStringLiteral("PATH"), QStringLiteral("LD_LIBRARY_PATH"),
        QStringLiteral("GST_PLUGIN_PATH"), QStringLiteral("GST_PLUGIN_PATH_1_0"),
        QStringLiteral("GST_PLUGIN_SYSTEM_PATH"), QStringLiteral("GST_PLUGIN_SYSTEM_PATH_1_0")};
    for (const QString &name : pathVariables) {
        QStringList clean;
        for (const QString &path : environment.value(name).split(QLatin1Char(':'), Qt::SkipEmptyParts))
            if (!QDir::cleanPath(path).startsWith(QDir::cleanPath(appDir)))
                clean.append(path);
        if (clean.isEmpty()) environment.remove(name); else environment.insert(name, clean.join(QLatin1Char(':')));
    }
    for (const QString &name : {QStringLiteral("GST_PLUGIN_SCANNER"), QStringLiteral("GST_PLUGIN_SCANNER_1_0")})
        if (environment.value(name).startsWith(appDir))
            environment.remove(name);
    m_receiver.setProcessEnvironment(environment);
}
