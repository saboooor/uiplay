#include "sharedreceiver.h"
#include "uiplay.h"

#include <QJsonDocument>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>
#include <cstdlib>
#include <cstring>

// Link a deterministic sender in place of the Rust library for this test.
// No network listener or sound device is opened.
struct UiPlayReceiver {
    mutable QString name;
    mutable QString id;
};
static std::atomic_int listeners;
static std::atomic_int commands;
static QSemaphore releaseStart;

UiPlayReceiver *uiplay_receiver_new() { return new UiPlayReceiver; }
void uiplay_receiver_free(UiPlayReceiver *receiver) { delete receiver; }
void uiplay_string_free(char *value) { std::free(value); }

char *uiplay_start(const UiPlayReceiver *receiver, const char *name, const char *id)
{
    if (std::strcmp(name, "fail") == 0)
        return strdup("Address in use");
    if (std::strcmp(name, "slow") == 0 && !releaseStart.tryAcquire(1, 3000))
        return strdup("Test timed out");
    if (listeners.fetch_add(1) != 0)
        return strdup("Duplicate listener");
    receiver->name = QString::fromUtf8(name);
    receiver->id = *id ? QString::fromUtf8(id) : QStringLiteral("021234567890");
    return nullptr;
}

char *uiplay_stop(const UiPlayReceiver *receiver)
{
    if (!receiver->name.isEmpty())
        --listeners;
    return nullptr;
}

char *uiplay_snapshot(const UiPlayReceiver *receiver)
{
    const QJsonObject view{{"name", receiver->name}, {"device_id", receiver->id},
                           {"can_control", true}, {"playback", "connected"}, {"artwork_revision", 1}};
    return strdup(QJsonDocument(view).toJson().constData());
}

char *uiplay_control(const UiPlayReceiver *, uint32_t command)
{
    ++commands;
    return command == UIPLAY_NEXT ? nullptr : strdup("Unexpected command");
}

size_t uiplay_read_pcm(const UiPlayReceiver *, uint8_t *out, size_t capacity)
{
    if (capacity < 4)
        return 0;
    std::memset(out, 1, 4);
    return 4;
}

size_t uiplay_artwork(const UiPlayReceiver *, uint64_t, uint8_t *out, size_t capacity)
{
    if (capacity >= 3)
        std::memcpy(out, "art", 3);
    return 3;
}

class SharedReceiverTest final : public QObject
{
    Q_OBJECT
private slots:
    void restartDuringStartup()
    {
        QTemporaryDir config;
        SharedReceiver receiver;
        QSignalSpy updates(&receiver, &SharedReceiver::updated);
        QSignalSpy errors(&receiver, &SharedReceiver::commandFailed);
        QSignalSpy released(&receiver, &SharedReceiver::released);
        const QString path = config.filePath("receiver.ini");
        receiver.start("slow", path);
        receiver.stop();
        QVERIFY(receiver.stopping());
        receiver.start("Montréal", path);
        releaseStart.release();
        QTRY_VERIFY(!updates.isEmpty());
        QTRY_COMPARE(released.count(), 1);
        QVERIFY(!receiver.stopping());
        for (const auto &update : updates)
            QCOMPARE(update.at(0).toJsonObject().value("name").toString(), QStringLiteral("Montréal"));
        const auto art = QUrl(updates.first().at(1).toString()).toLocalFile();
        QVERIFY(QFile::exists(art));
        QCOMPARE(listeners.load(), 1);
        receiver.control("pause"); // already paused
        receiver.control("next");
        QTRY_COMPARE(commands.load(), 1);
        QVERIFY(errors.isEmpty());
        QCOMPARE(receiver.read(12), QByteArray(4, '\1') + QByteArray(8, '\0'));
        receiver.stop();
        receiver.stop();
        QVERIFY(!QFile::exists(art));
        QTRY_COMPARE(released.count(), 2);
        QTRY_COMPARE(listeners.load(), 0);
    }

    void startupFailure()
    {
        QTemporaryDir config;
        SharedReceiver receiver;
        QSignalSpy status(&receiver, &SharedReceiver::statusChanged);
        receiver.start("fail", config.filePath("receiver.ini"));
        QTRY_VERIFY(!receiver.running());
        QCOMPARE(status.last().first().toString(), QStringLiteral("Address in use"));
        QCOMPARE(listeners.load(), 0);
    }
};

QTEST_GUILESS_MAIN(SharedReceiverTest)
#include "tst_sharedreceiver.moc"
