#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <QVariantList>

#include <memory>
#include <optional>

class QDBusMessage;
class QJsonObject;
class QTemporaryDir;
class MetadataReader;
class MprisService;
class DiscordRpc;
class AudioAnalyzer;

class AppController final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString receiverName READ receiverName WRITE setReceiverName NOTIFY settingsChanged)
    Q_PROPERTY(QString provider READ provider WRITE setProvider NOTIFY settingsChanged)
    Q_PROPERTY(bool visualizerEnabled READ visualizerEnabled NOTIFY settingsChanged)
    Q_PROPERTY(bool discordEnabled READ discordEnabled NOTIFY settingsChanged)
    Q_PROPERTY(bool artworkUploadsEnabled READ artworkUploadsEnabled NOTIFY settingsChanged)
    Q_PROPERTY(QString title READ title NOTIFY nowPlayingChanged)
    Q_PROPERTY(QString artist READ artist NOTIFY nowPlayingChanged)
    Q_PROPERTY(QString album READ album NOTIFY nowPlayingChanged)
    Q_PROPERTY(QString genre READ genre NOTIFY nowPlayingChanged)
    Q_PROPERTY(QString albumArt READ albumArt NOTIFY nowPlayingChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY nowPlayingChanged)
    Q_PROPERTY(QVariantList visualizerLevels READ visualizerLevels NOTIFY visualizerLevelsChanged)
    Q_PROPERTY(QColor accentColor READ accentColor NOTIFY accentColorChanged)
    Q_PROPERTY(int progressSeconds READ progressSeconds NOTIFY progressChanged)
    Q_PROPERTY(int lengthSeconds READ lengthSeconds NOTIFY progressChanged)
    Q_PROPERTY(QString progressText READ progressText NOTIFY progressChanged)
    Q_PROPERTY(QString lengthText READ lengthText NOTIFY progressChanged)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(QString logs READ logs NOTIFY logsChanged)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)

public:
    explicit AppController(QObject *parent = nullptr, QNetworkAccessManager *artNetwork = nullptr);
    ~AppController() override;

    QString receiverName() const { return m_receiverName; }
    QString provider() const { return m_provider; }
    bool visualizerEnabled() const { return m_options.visualizer; }
    bool discordEnabled() const { return m_options.discord; }
    bool artworkUploadsEnabled() const { return m_options.artworkUploads; }
    QString title() const { return m_title; }
    quint64 trackSerial() const { return m_trackSerial; }
    QString artist() const { return m_artist; }
    QString album() const { return m_album; }
    QString genre() const { return m_genre; }
    QString albumArt() const { return m_albumArt; }
    QString remoteAlbumArt() const { return m_remoteAlbumArt; }
    int progressSeconds() const { return m_progressSeconds; }
    int lengthSeconds() const { return m_lengthSeconds; }
    QString progressText() const;
    QString lengthText() const;
    QVariantList devices() const;
    QString logs() const { return m_logs; }
    bool running() const;
    bool playing() const { return m_playing; }
    QVariantList visualizerLevels() const;
    QColor accentColor() const { return m_accentColor; }

    void setReceiverName(const QString &value);
    void setProvider(const QString &value);

    Q_INVOKABLE void saveSettings();
    Q_INVOKABLE QString applySettings(const QString &name, const QString &provider);
    Q_INVOKABLE QString applyPreferences(const QString &name, const QString &provider,
                                         bool visualizer, bool discord, bool artworkUploads);
    Q_INVOKABLE void startReceiver();
    Q_INVOKABLE void restartReceiver();
    Q_INVOKABLE void stopReceiver();
    Q_INVOKABLE void playbackControl(const QString &control);
    Q_INVOKABLE void forgetDevice(const QString &deviceId);

signals:
    void raiseRequested();
    void settingsChanged();
    void nowPlayingChanged();
    void progressChanged();
    void devicesChanged();
    void logsChanged();
    void runningChanged();
    void visualizerLevelsChanged();
    void accentColorChanged();

private slots:
    void readStandardOutput();
    void readStandardError();
    void receiverFinished(int exitCode, QProcess::ExitStatus status);
    void handleMetadata(const QString &kind, const QString &code, const QByteArray &data);

private:
    void consumeOutput(QProcess::ProcessChannel channel, QByteArray bytes, bool final = false);
    void appendLog(const QString &line);
    void parseReceiverLine(const QString &line);
    void setCurrentDeviceId(const QString &id);
    void detachSocket(const QString &socket);
    void clearSender();
    void updateShairportDevice();
    void disconnectShairportSender();
    QVariant *currentDevice();
    void updateUxPlayDevice(const QString &name);
    void clearPlayback();
    void clearUploadedArt();
    void clearAlbumArt();
    void setAlbumArt(const QByteArray &data, bool saveToDisk);
    void uploadAlbumArt(const QByteArray &data);
    QString appSecret() const;
    void sendAlbumArt(const QByteArray &data, bool allowRefresh);
    struct PlaybackRequest {
        QString command;
        QString method;
        QString device;
        quint64 session;
        bool playing;
        quint64 toggleId = 0;
    };
    bool shouldContinue(const PlaybackRequest &request);
    void finishToggle(const PlaybackRequest &request);
    void sendDacpControl(const PlaybackRequest &request);
    void sendDacpRequest(const PlaybackRequest &control, const QString &host, quint16 port,
                         const QString &remote);
    void sendDbusControl(const PlaybackRequest &request, bool legacy = false);
    void handleDbusReply(const PlaybackRequest &request, bool legacy, const QDBusMessage &reply);
    void sanitizeAppImageEnvironment();
    void resetSession();
    bool executableAvailable(const QString &name) const;
    struct Options {
        bool visualizer;
        bool discord;
        bool artworkUploads;
    };
    QString readSettings(QJsonObject &settings) const;
    QString writeSettings(const QString &name, const QString &provider, Options options);
    QString commitSettings(const QString &name, const QString &provider, Options options, bool restart);
    QString configPath(const QString &file = {}) const;
    void setPlaying(bool playing);
    void setProgress(int position, int length);
    void resetProgress();
    void syncShairportClock(bool playing);
    static int parseTime(const QString &value);
    static QString formatTime(int seconds);

    std::unique_ptr<QTemporaryDir> m_sessionDir;
    QProcess m_receiver;
    MetadataReader *m_metadataReader = nullptr;
    QString m_receiverName = QStringLiteral("UiPlay");
    QString m_provider = QStringLiteral("shairport");
    Options m_options{};
    QString m_title;
    quint64 m_trackSerial = 0;
    QString m_artist;
    QString m_album;
    QString m_genre;
    QString m_albumArt;
    struct ShairportClock {
        qint64 positionMs;
        QElapsedTimer timer;
    };
    std::optional<ShairportClock> m_shairportClock;
    QTimer m_shairportTick;
    int m_progressSeconds = 0;
    int m_lengthSeconds = 0;
    QVariantList m_devices;
    QVariantMap m_shairportDevice;
    QString m_logs;
    QString m_pendingSocket;
    QString m_senderSocket;
    bool m_uxplayDisconnected = false;
    QString m_currentDeviceId;
    QString m_clientIp;
    quint16 m_dacpPort = 0;
    QString m_activeRemote;
    quint64 m_receiverSession = 0;
    quint64 m_toggleId = 0;
    QString m_toggleDevice;
    std::optional<bool> m_requestedPlaying;
    struct LineBuffer {
        QByteArray pending;
        bool discarding = false;
    };
    LineBuffer m_stdoutBuffer;
    LineBuffer m_stderrBuffer;
    quint64 m_artRevision = 0;
    QString m_remoteAlbumArt;
    QColor m_accentColor;
    bool m_playing = true;
    QByteArray m_lastArtHash;
    QByteArray m_pendingArt;
    QPointer<QNetworkReply> m_artReply;
    QString m_authToken;
    QNetworkAccessManager *m_artNetwork;
    QNetworkAccessManager m_dacpNetwork;
    QTimer m_progressStatusTimer;
    MprisService *m_mpris = nullptr;
    DiscordRpc *m_discord = nullptr;
    AudioAnalyzer *m_audioAnalyzer = nullptr;
};
