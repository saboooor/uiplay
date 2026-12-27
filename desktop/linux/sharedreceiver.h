#pragma once

#include <QFutureWatcher>
#include <QIODevice>
#include <QJsonObject>
#include <QTemporaryFile>
#include <QThreadPool>
#include <QTimer>

#include <memory>

class QAudioSink;
struct UiPlayReceiver;

// The Rust handle outlives any in-flight command. Each start gets a new
// handle so callbacks from an older session cannot affect the new one.
class SharedReceiver final : public QIODevice
{
    Q_OBJECT
public:
    explicit SharedReceiver(QObject *parent = nullptr);
    ~SharedReceiver() override;

    void start(const QString &name, const QString &settingsPath);
    void stop(const QString &message = {});
    void control(const QString &action);
    bool running() const { return bool(m_receiver); }
    bool stopping() const { return m_shutdown.isRunning(); }
    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override;

signals:
    void updated(const QJsonObject &view, const QString &artUrl);
    void statusChanged(const QString &message);
    void commandFailed(const QString &message);
    void released();

private:
    qint64 readData(char *data, qint64 size) override;
    qint64 writeData(const char *, qint64) override { return -1; }
    void refresh();
    void updateArtwork(qint64 revision);

    QThreadPool m_lifecycle;
    QFutureWatcher<void> m_shutdown;
    std::shared_ptr<UiPlayReceiver> m_receiver;
    QTimer m_timer;
    std::unique_ptr<QAudioSink> m_sink;
    std::unique_ptr<QTemporaryFile> m_art;
    qint64 m_artRevision = 0;
    qint64 m_audioRevision = 0;
    bool m_canControl = false;
    bool m_playing = false;
    bool m_sending = false;
};
