#include "appcontroller.h"
#include "discordrpc.h"

#include <QDBusAbstractAdaptor>
#include <QDBusObjectPath>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrlQuery>
#include <QTest>
#include <QtEndian>

#include <cstring>

// Complete or cancel requests explicitly. No HTTP requests leave this test.
class ArtReply final : public QNetworkReply
{
public:
    ArtReply(const QNetworkRequest &req, QObject *parent) : QNetworkReply(parent)
    {
        setRequest(req);
        setUrl(req.url());
        open(QIODevice::ReadOnly);
    }

    void complete(const QByteArray &value)
    {
        response = value;
        setFinished(true);
        emit finished();
    }

    void abort() override
    {
        setError(OperationCanceledError, "Cancelled");
        complete({});
    }

protected:
    qint64 readData(char *data, qint64 length) override
    {
        if (response.isEmpty())
            return -1;
        const auto count = qMin<qint64>(response.size(), length);
        std::memcpy(data, response.constData(), count);
        response.remove(0, count);
        return count;
    }

private:
    QByteArray response;
};

class ArtNetwork final : public QNetworkAccessManager
{
public:
    QList<QPointer<ArtReply>> requests;
    QByteArray uploaded;

protected:
    QNetworkReply *createRequest(Operation, const QNetworkRequest &req, QIODevice *body) override
    {
        auto *reply = new ArtReply(req, this);
        requests.append(reply);
        uploaded = body ? body->readAll() : QByteArray{};
        return reply;
    }
};

class AppControllerTest final : public QObject
{
    Q_OBJECT

    QTemporaryDir home;
    const QString settings = home.filePath("uiplay/settings.json");

    static bool writeFile(const QString &path, const QByteArray &content)
    {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(content) == content.size();
    }

    QByteArray readSettings()
    {
        QFile file(settings);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    }

    bool script(const QString &name, const QByteArray &body)
    {
        const auto path = home.filePath(name);
        return writeFile(path, "#!/bin/sh\n" + body)
               && QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }

    static void metadata(AppController &app, const QString &code, const QByteArray &data,
                         const QString &kind = QStringLiteral("ssnc"))
    {
        QVERIFY(QMetaObject::invokeMethod(&app, "handleMetadata", Q_ARG(QString, kind),
                                          Q_ARG(QString, code), Q_ARG(QByteArray, data)));
    }

    // Exercise the exported properties and signals without a live session bus.
    static QDBusAbstractAdaptor *mprisPlayer(AppController &app)
    {
        for (auto *adaptor : app.findChildren<QDBusAbstractAdaptor *>()) {
            if (adaptor->metaObject()->indexOfProperty("PlaybackStatus") >= 0)
                return adaptor;
        }
        return nullptr;
    }

    static QByteArray discordFrame(quint32 opcode, const QByteArray &payload)
    {
        QByteArray header(8, '\0');
        qToLittleEndian(opcode, header.data());
        qToLittleEndian(quint32(payload.size()), header.data() + 4);
        return header + payload;
    }

    static void readFrame(QLocalSocket *socket, quint32 opcode, QJsonObject &frame)
    {
        QTRY_VERIFY(socket->bytesAvailable() >= 8);
        const QByteArray header = socket->read(8);
        QCOMPARE(qFromLittleEndian<quint32>(header.data()), opcode);
        const auto length = qFromLittleEndian<quint32>(header.data() + 4);
        QTRY_VERIFY(socket->bytesAvailable() >= length);
        frame = QJsonDocument::fromJson(socket->read(length)).object();
        QVERIFY(!frame.isEmpty());
    }

public:
    static void initMain()
    {
        // The application may acquire the session bus before initTestCase runs.
        qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/dev/null");
    }

private slots:
    void initTestCase()
    {
        QVERIFY(home.isValid());
        const auto root = QFile::encodeName(home.path());
        for (const char *key : {"HOME", "PATH", "XDG_CONFIG_HOME", "XDG_RUNTIME_DIR"})
            qputenv(key, root);
        qunsetenv("FLATPAK_ID");
        qunsetenv("APPDIR");
        QVERIFY(QDir().mkdir(home.filePath("uiplay")));
    }

    void cleanup()
    {
        for (const char *name : {"uxplay", "stdbuf", "parec", "shairport-sync"})
            QFile::remove(home.filePath(name));
    }

    void legacySettings()
    {
        QVERIFY(writeFile(settings, R"({"Name":" Living room ","Provider":"uxplay","Other":{"a":41}})"));
        AppController app;
        QCOMPARE(app.receiverName(), "Living room");
        QCOMPARE(app.provider(), "uxplay");
        app.saveSettings();
        const auto saved = QJsonDocument::fromJson(readSettings()).object();
        QCOMPARE(saved.value("Other").toObject().value("a").toInt(), 41);
        QVERIFY(saved.value("VisualizerEnabled").toBool());
        QVERIFY(saved.value("DiscordEnabled").toBool());
        QVERIFY(saved.value("ArtworkUploadsEnabled").toBool());
    }

    void damagedSettings()
    {
        const QByteArray truncated = R"({"DiscordEnabled":false,)";
        QVERIFY(writeFile(settings, truncated));
        AppController app;
        QVERIFY(!app.applySettings("New name", "uxplay").isEmpty());
        QCOMPARE(readSettings(), truncated);
        QCOMPARE(app.receiverName(), "UiPlay");
        QVERIFY(!app.discordEnabled());
        QVERIFY(!app.visualizerEnabled());
        QVERIFY(!app.artworkUploadsEnabled());
    }

    void invalidSwitches()
    {
        QVERIFY(writeFile(settings,
            R"({"VisualizerEnabled":"no","DiscordEnabled":1,"ArtworkUploadsEnabled":null})"));
        AppController app;
        QVERIFY(!app.visualizerEnabled());
        QVERIFY(!app.discordEnabled());
        QVERIFY(!app.artworkUploadsEnabled());
    }

    void failedSaveDoesNotApply()
    {
        QVERIFY(writeFile(settings, R"({"Name":"Old name","Provider":"uxplay","DiscordEnabled":false})"));
        AppController app;
        QSignalSpy changes(&app, &AppController::settingsChanged);
        QVERIFY(!app.applyPreferences("  ", "uxplay", false, true, false).isEmpty());
        QVERIFY(!app.applyPreferences("Test", "bogus", false, true, false).isEmpty());
        QVERIFY(QFile::remove(settings));
        QVERIFY(QDir().mkdir(settings));
        QVERIFY(!app.applyPreferences("Test", "shairport", false, true, false).isEmpty());
        QVERIFY(QDir().rmdir(settings));
        QCOMPARE(app.receiverName(), "Old name");
        QCOMPARE(app.provider(), "uxplay");
        QVERIFY(!app.discordEnabled());
        QVERIFY(app.visualizerEnabled());
        QVERIFY(app.artworkUploadsEnabled());
        QVERIFY(changes.isEmpty());
    }

    void receiverLines()
    {
        QVERIFY(writeFile(settings, R"({"Provider":"uxplay","VisualizerEnabled":false,
                                       "DiscordEnabled":false,"ArtworkUploadsEnabled":false})"));
        const QString next = home.filePath("next");
        QVERIFY(writeFile(home.filePath("large"), "Title: " + QByteArray(1024 * 1024, 'x') + "\n"));
        QVERIFY(script("stdbuf", "shift\nexec \"$@\"\n"));
        QVERIFY(script("uxplay", R"(
            printf 'warning \303' >&2
            printf 'Title: First\r\nAlbum: Before\rTitle: caf\303'
            while [ ! -e "$HOME/next" ]; do /bin/sleep 0.01; done
            printf '\251\r\nend of warning' >&2
            printf '\251\nArtist: After\r\n'
            while [ ! -e "$HOME/overflow" ]; do /bin/sleep 0.01; done
            /bin/cat "$HOME/large"
            printf 'Album: Finished\nend of output'
            exec /bin/sleep 30
        )"));
        AppController app;
        app.startReceiver();
        QTRY_COMPARE(app.album(), "Before");
        QCOMPARE(app.title(), "First");
        QVERIFY(writeFile(next, "go"));
        QTRY_COMPARE(app.artist(), "After");
        QCOMPARE(app.title(), QString::fromUtf8("café"));
        QTRY_VERIFY(app.logs().contains(QString::fromUtf8("[STDERR] warning é\n")));
        QVERIFY(writeFile(home.filePath("overflow"), "go"));
        QTRY_COMPARE(app.album(), "Finished");
        QVERIFY(app.title() == QString::fromUtf8("café"));
        QVERIFY(!app.logs().contains(QChar::ReplacementCharacter));
        QCOMPARE(app.logs().count("Skipped oversized receiver line"), 1);
        QVERIFY(!app.logs().contains("end of warning"));
        app.stopReceiver();
        QVERIFY(app.logs().contains("[STDERR] end of warning\n"));
        QVERIFY(app.logs().contains("end of output\n"));
        QVERIFY(app.logs().size() <= 100000);
    }

    void mprisRaiseRequestsTheExistingWindow()
    {
        QVERIFY(writeFile(settings, R"({"DiscordEnabled":false})"));
        AppController app;
        QSignalSpy requests(&app, &AppController::raiseRequested);
        for (auto *adaptor : app.findChildren<QDBusAbstractAdaptor *>()) {
            if (adaptor->metaObject()->indexOfProperty("CanRaise") < 0)
                continue;
            QVERIFY(adaptor->property("CanRaise").toBool());
            QVERIFY(QMetaObject::invokeMethod(adaptor, "Raise"));
        }
        QCOMPARE(requests.size(), 1);
    }

    void mprisTrackChanges()
    {
        QVERIFY(writeFile(settings, R"({"VisualizerEnabled":false,"DiscordEnabled":false,
                                       "ArtworkUploadsEnabled":false})"));
        AppController app;
        auto *player = mprisPlayer(app);
        QVERIFY(player);
        QSignalSpy seeks(player, SIGNAL(Seeked(qlonglong)));
        QVERIFY(seeks.isValid());
        const auto trackId = [player] {
            return player->property("Metadata").toMap().value("mpris:trackid").value<QDBusObjectPath>().path();
        };

        // The first Shairport clock can precede the title. Keep it for that track only.
        metadata(app, "prgr", "0/220500/441000");
        QCOMPARE(player->property("Position").toLongLong(), 0);
        metadata(app, "minm", "First", "core");
        QCOMPARE(player->property("Position").toLongLong(), 5'000'000);
        const auto first = trackId();
        QVERIFY(!first.isEmpty());
        metadata(app, "paus", {});
        metadata(app, "minm", "First", "core");
        metadata(app, "asar", "Artist", "core");
        QCOMPARE(trackId(), first);
        QCOMPARE(app.progressSeconds(), 5);
        QCOMPARE(app.lengthSeconds(), 10);

        metadata(app, "minm", "Second", "core");
        const auto second = trackId();
        QVERIFY(!second.isEmpty() && second != first);
        QCOMPARE(player->property("PlaybackStatus").toString(), "Paused");
        QCOMPARE(app.progressSeconds(), 0);
        QCOMPARE(app.lengthSeconds(), 0);
        QVERIFY(!player->property("Metadata").toMap().contains("mpris:length"));
        metadata(app, "prgr", "0/0/882000");
        QCOMPARE(trackId(), second);
        QVERIFY(seeks.isEmpty());

        // A real reposition while paused still reaches desktop clients in microseconds.
        metadata(app, "prgr", "0/132300/882000");
        QCOMPARE(seeks.size(), 1);
        QCOMPARE(seeks.first().first().toLongLong(), 3'000'000);
        QCOMPARE(player->property("PlaybackStatus").toString(), "Paused");
        metadata(app, "pend", {});
        metadata(app, "pbeg", {});
        metadata(app, "minm", "Second", "core");
        QVERIFY(!trackId().isEmpty() && trackId() != second);
        QCOMPARE(seeks.size(), 1);
    }

    void sparseShairportProgress()
    {
        QVERIFY(writeFile(settings, R"({"VisualizerEnabled":false,"DiscordEnabled":false,
                                       "ArtworkUploadsEnabled":false})"));
        AppController app;
        auto *player = mprisPlayer(app);
        QVERIFY(player);
        QSignalSpy seeks(player, SIGNAL(Seeked(qlonglong)));
        QVERIFY(seeks.isValid());

        // The sender reports 1.75 seconds, then stays silent. Both the UI and
        // MPRIS should keep advancing, even though the first clock preceded the title.
        metadata(app, "prgr", "0/77175/176400");
        metadata(app, "minm", "First", "core");
        QCOMPARE(app.progressText(), "0:01");
        QTRY_COMPARE_WITH_TIMEOUT(app.progressSeconds(), 2, 1500);
        QCOMPARE(player->property("Position").toLongLong(), 2'000'000);
        metadata(app, "paus", {});
        QTest::qWait(1100);
        QCOMPARE(app.progressSeconds(), 2);
        QCOMPARE(player->property("PlaybackStatus").toString(), "Paused");
        QVERIFY(seeks.isEmpty());

        metadata(app, "prsm", {});
        QTRY_COMPARE_WITH_TIMEOUT(app.progressSeconds(), 3, 1600);
        QVERIFY(seeks.isEmpty());
        // A new anchor within the same second still revises the next tick.
        metadata(app, "prgr", "0/167580/176400");
        QTRY_COMPARE_WITH_TIMEOUT(app.progressSeconds(), 4, 1400);
        QCOMPARE(app.lengthText(), "0:04");
        QVERIFY(seeks.isEmpty());

        metadata(app, "prgr", "0/44100/176400");
        QCOMPARE(app.progressSeconds(), 1);
        QCOMPARE(seeks.size(), 1);
        metadata(app, "minm", "Replacement", "core");
        QTest::qWait(1100);
        QCOMPARE(app.progressSeconds(), 0);
        QCOMPARE(app.lengthSeconds(), 0);
        QCOMPARE(seeks.size(), 1);
    }

    void uxplayDisconnect_data()
    {
        QTest::addColumn<QByteArray>("events");
        QTest::addColumn<bool>("forget");
        QTest::addColumn<bool>("replaced");
        QTest::newRow("late metadata") << QByteArray(
            "Connection closed for socket 1\n"
            "Title: Late\nArtist: Previous artist\nPlayback paused\n"
            "audio progress (min:sec): 0:12; remaining: 0:48; track length 1:00\n"
            "Accepted AirPlay client on socket 2\nTitle: Still late\n") << false << false;
        QTest::newRow("unrelated socket") << QByteArray(
            "Accepted AirPlay client on socket 9\nConnection closed for socket 9\n"
            "connection request from Renamed with deviceID = first\n"
            "Connection closed for socket 1\n") << false << false;
        QTest::newRow("forgotten device") << QByteArray(
            "Connection closed for socket 1\n") << true << false;
        QTest::newRow("reused socket") << QByteArray(
            "Accepted AirPlay client on socket 1\n"
            "connection request from Replacement with deviceID = second\n"
            "Client identified as User-Agent: New\nTitle: Replacement\n") << false << true;
    }

    void uxplayDisconnect()
    {
        QFETCH(QByteArray, events);
        QFETCH(bool, forget);
        QFETCH(bool, replaced);
        QFile::remove(home.filePath("go"));
        QFile::remove(home.filePath("reconnect"));
        QVERIFY(writeFile(settings, R"({"Provider":"uxplay","VisualizerEnabled":false,
                                       "DiscordEnabled":false,"ArtworkUploadsEnabled":false})"));
        QVERIFY(writeFile(home.filePath("events"), events));
        QVERIFY(script("stdbuf", "shift\nexec \"$@\"\n"));
        QVERIFY(script("uxplay", R"(
            printf 'Accepted AirPlay client on socket 1\n'
            printf 'connection request from First with deviceID = first\nTitle: Early\n'
            while [ ! -e "$HOME/go" ]; do /bin/sleep 0.01; done
            /bin/cat "$HOME/events"
            printf 'events processed\n'
            while [ ! -e "$HOME/reconnect" ]; do /bin/sleep 0.01; done
            printf 'Accepted AirPlay client on socket 3\n'
            printf 'connection request from Next with deviceID = next\nTitle: New stream\n'
            exec /bin/sleep 30
        )"));
        AppController app;
        app.startReceiver();
        QTRY_COMPARE(app.title(), "Early");
        if (forget)
            app.forgetDevice("first");
        QVERIFY(writeFile(home.filePath("go"), "go"));
        QTRY_VERIFY(app.logs().contains("events processed"));
        QCOMPARE(app.devices().size(), forget ? 0 : replaced ? 2 : 1);
        if (!forget) {
            const auto first = app.devices().first().toMap();
            QVERIFY(!first.contains("socket"));
            QVERIFY(!first.value("connected").toBool());
        }
        if (replaced) {
            QCOMPARE(app.title(), "Replacement");
            QVERIFY(app.devices().last().toMap().value("connected").toBool());
        } else {
            QVERIFY(app.title().isEmpty());
            QVERIFY(app.artist().isEmpty());
            QCOMPARE(app.progressSeconds(), 0);
        }
        QVERIFY(writeFile(home.filePath("reconnect"), "go"));
        QTRY_COMPARE(app.title(), "New stream");
        QVERIFY(app.artist().isEmpty());
        QVERIFY(app.playing());
    }

    void shairportDeviceBeforePlayback()
    {
        QVERIFY(writeFile(settings, R"({"VisualizerEnabled":false,"DiscordEnabled":false,
                                       "ArtworkUploadsEnabled":false})"));
        AppController app;
        // Shairport can identify the sender before the playback-begin event.
        metadata(app, "cdid", "first");
        metadata(app, "snam", "Office");
        metadata(app, "snua", "Fixture");
        metadata(app, "pbeg", {});
        metadata(app, "asfm", "PCM", "core");
        QCOMPARE(app.devices().size(), 1);
        const auto active = app.devices().first().toMap();
        QVERIFY(active.value("connected").toBool());
        QCOMPARE(active.value("format").toString(), "PCM");
        metadata(app, "pend", {});
        const auto offline = app.devices().first().toMap();
        QVERIFY(!offline.value("connected").toBool());
        QVERIFY(!offline.contains("socket"));
        QVERIFY(!offline.contains("format"));
        QCOMPARE(offline.value("name").toString(), "Office");
    }

    void shairportNameBeforeId()
    {
        QVERIFY(writeFile(settings, R"({"VisualizerEnabled":false,"DiscordEnabled":false,
                                       "ArtworkUploadsEnabled":false})"));
        AppController app;
        // AirPlay 2 can supply the name before the ID, without a User-Agent.
        metadata(app, "conn", "192.0.2.1");
        metadata(app, "pbeg", {});
        metadata(app, "snam", "Office");
        metadata(app, "cdid", "first");
        QCOMPARE(app.devices().size(), 1);
        const auto first = app.devices().first().toMap();
        QCOMPARE(first.value("name").toString(), "Office");
        QCOMPARE(first.value("deviceId").toString(), "first");
        QVERIFY(first.value("connected").toBool());

        metadata(app, "pend", {});
        metadata(app, "snam", "Renamed");
        metadata(app, "asfm", "PCM", "core");
        metadata(app, "cdid", "first");
        QCOMPARE(app.devices().size(), 1);
        const auto reconnected = app.devices().first().toMap();
        QCOMPARE(reconnected.value("name").toString(), "Renamed");
        QCOMPARE(reconnected.value("format").toString(), "PCM");
        QVERIFY(reconnected.value("connected").toBool());

        metadata(app, "minm", "Old", "core");
        metadata(app, "conn", "192.0.2.2");
        metadata(app, "snam", "Kitchen");
        metadata(app, "cdid", "second");
        QVERIFY(app.title().isEmpty());
        QCOMPARE(app.devices().size(), 2);
        QCOMPARE(app.devices().first().toMap().value("name").toString(), "Renamed");
        QVERIFY(!app.devices().first().toMap().value("connected").toBool());
        const auto second = app.devices().last().toMap();
        QCOMPARE(second.value("name").toString(), "Kitchen");
        QVERIFY(second.value("connected").toBool());
        QVERIFY(!second.contains("format"));
    }

    void shairportAnonymousSender()
    {
        QVERIFY(writeFile(settings, R"({"VisualizerEnabled":false,"DiscordEnabled":false,
                                       "ArtworkUploadsEnabled":true})"));
        qputenv("UIPLAY_APP_SECRET", "test-only");
        ArtNetwork network;
        QVERIFY(script("shairport-sync", "exec /bin/sleep 30\\n"));
        AppController app(nullptr, &network);
        app.startReceiver();
        QVERIFY(app.running());
        // An older sender can supply only its display name and user agent.
        metadata(app, "snam", "Living room");
        metadata(app, "snua", "Fixture");
        metadata(app, "pbeg", {});
        metadata(app, "PICT", "P6\\n1 1\\n255\\nabc");
        QVERIFY(network.requests.isEmpty());
        QCOMPARE(app.devices().size(), 1);
        const auto sender = app.devices().first().toMap();
        QVERIFY(sender.value("deviceId").toString().isEmpty());
        QCOMPARE(sender.value("name").toString(), "Living room");
        QCOMPARE(sender.value("userAgent").toString(), "Fixture");
        QVERIFY(sender.value("connected").toBool());
        metadata(app, "pend", {});
        QVERIFY(app.devices().isEmpty());

        metadata(app, "snam", "Another sender");
        QCOMPARE(app.devices().size(), 1);
        QVERIFY(!app.devices().first().toMap().contains("userAgent"));
        app.stopReceiver();
        QVERIFY(app.devices().isEmpty());
    }

    void shairportEndWithoutDeviceName()
    {
        QVERIFY(writeFile(settings, R"({"VisualizerEnabled":false,"DiscordEnabled":false,
                                       "ArtworkUploadsEnabled":true})"));
        qputenv("UIPLAY_APP_SECRET", "test-only");
        ArtNetwork network;
        QVERIFY(script("shairport-sync", "exec /bin/sleep 30\n"));
        AppController app(nullptr, &network);
        app.startReceiver();
        QVERIFY(app.running());
        metadata(app, "pbeg", {});
        metadata(app, "cdid", "first");
        metadata(app, "minm", "Previous", "core");
        metadata(app, "pend", {});
        QVERIFY(app.title().isEmpty());

        // The next sender's artwork and title can precede its device ID.
        metadata(app, "pbeg", {});
        metadata(app, "minm", "Next", "core");
        const QByteArray cover = "P6\n1 1\n255\nabc";
        metadata(app, "PICT", cover);
        QVERIFY(!app.albumArt().isEmpty());
        QVERIFY(network.requests.isEmpty());
        metadata(app, "cdid", "second");
        QCOMPARE(app.title(), "Next");
        metadata(app, "PICT", cover);
        QCOMPARE(network.requests.size(), 1);
        QCOMPARE(QUrlQuery(network.requests.first()->url()).queryItemValue("device_id"), "second");
    }

    void shairportControlsStayWithTheirSender()
    {
        QVERIFY(writeFile(settings, R"({"VisualizerEnabled":false,"DiscordEnabled":false,
                                       "ArtworkUploadsEnabled":false})"));
        QVERIFY(script("shairport-sync", "exec /bin/sleep 30\n"));
        QTcpServer endpoint;
        QVERIFY(endpoint.listen(QHostAddress::LocalHost));
        AppController app;
        app.startReceiver();
        QVERIFY(app.running());
        // AirPlay 2 may announce Active-Remote during GET /info, before SETUP.
        metadata(app, "acre", "test-remote");
        metadata(app, "conn", "127.0.0.1");
        metadata(app, "clip", "127.0.0.1");
        metadata(app, "pbeg", {});
        metadata(app, "snam", "Office");
        metadata(app, "cdid", "first");
        metadata(app, "dapo", QByteArray::number(endpoint.serverPort()));
        metadata(app, "minm", "First", "core");
        app.playbackControl("next");
        QTRY_VERIFY(endpoint.hasPendingConnections());
        auto *socket = endpoint.nextPendingConnection();
        QTRY_VERIFY(socket->canReadLine());
        QVERIFY(socket->readLine().startsWith("GET /ctrl-int/1/nextitem "));
        socket->write("HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n");
        socket->disconnectFromHost();

        metadata(app, "pend", {});
        metadata(app, "pbeg", {});
        metadata(app, "cdid", "second");
        metadata(app, "minm", "Second", "core");
        app.playbackControl("next");
        // No DACP address has been supplied by the second sender.
        QTRY_VERIFY_WITH_TIMEOUT(app.logs().contains("Playback control failed")
                                 || endpoint.hasPendingConnections(), 1500);
        QVERIFY(!endpoint.hasPendingConnections());
        // There is no session bus in this fixture. A failed toggle should neither
        // change playback nor keep subsequent controls waiting on a missing reply.
        const auto errors = app.logs().count("Playback control failed");
        app.playbackControl("pause");
        app.playbackControl("pause");
        QCOMPARE(app.logs().count("Playback control failed"), errors + 2);
        QVERIFY(app.playing());
    }

    void privateReceiverFiles()
    {
        QVERIFY(writeFile(settings, R"({"Provider":"shairport","DiscordEnabled":false})"));
        const QStringList legacyFiles = {"shairport-metadata", "shairport-sync.conf", "uxplay.dacp", "albumart.png"};
        for (const QString &name : legacyFiles)
            QVERIFY(writeFile(home.filePath("uiplay/" + name), "keep"));

        QVERIFY(script("shairport-sync", "exec /bin/sleep 30\n"));
        AppController app;
        app.startReceiver();
        QVERIFY(app.running());
        for (const QString &name : legacyFiles) {
            QFile file(home.filePath("uiplay/" + name));
            QVERIFY2(QFileInfo(file).isFile(), qPrintable(name));
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), "keep");
        }

        QDir config(home.filePath("uiplay"));
        const auto sessions = [&] { return config.entryList(QDir::Dirs | QDir::NoDotAndDotDot); };
        QCOMPARE(sessions().size(), 1);
        const QString old = config.filePath(sessions().first());
        QVERIFY(!QFileInfo(old).permissions().testAnyFlags(QFile::ReadGroup | QFile::ReadOther));
        QVERIFY(QFileInfo::exists(old + "/shairport-metadata"));
        QVERIFY(QFileInfo::exists(old + "/shairport-sync.conf"));
        AppController second;
        second.startReceiver();
        QVERIFY(second.running());
        QCOMPARE(sessions().size(), 2);
        app.restartReceiver();
        QVERIFY(app.running());
        QVERIFY(!QFileInfo::exists(old));
        QCOMPARE(sessions().size(), 2);
        app.stopReceiver();
        QCOMPARE(sessions().size(), 1);
        QVERIFY(second.running());
        second.stopReceiver();
        QVERIFY(sessions().isEmpty());

        // Starting can also fail after the directory and reader were created.
        QVERIFY(writeFile(home.filePath("shairport-sync"), "#!/missing-interpreter\n"));
        app.startReceiver();
        QVERIFY(!app.running());
        QVERIFY(sessions().isEmpty());
        for (const QString &name : legacyFiles) {
            QFile file(config.filePath(name));
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), "keep");
        }
    }

    void discordHandshakeFallback_data()
    {
        QTest::addColumn<bool>("sendClose");
        QTest::newRow("rejected") << true;
        QTest::newRow("disconnected") << false;
    }

    void discordHandshakeFallback()
    {
        QFETCH(bool, sendClose);
        QVERIFY(writeFile(settings, R"({"VisualizerEnabled":false,"DiscordEnabled":true,
                                       "ArtworkUploadsEnabled":false})"));
        QLocalServer first, second;
        QVERIFY(first.listen(home.filePath("discord-ipc-0")));
        // Leave a gap so connection failures are covered as well.
        QVERIFY(second.listen(home.filePath("discord-ipc-2")));
        AppController app;
        metadata(app, "minm", "Fixture track", "core");
        QTRY_VERIFY(first.hasPendingConnections());
        auto *rejected = first.nextPendingConnection();
        QJsonObject frame;
        readFrame(rejected, 0, frame);
        if (sendClose)
            rejected->write(discordFrame(2, "{}"));
        else
            rejected->disconnectFromServer();
        QTRY_VERIFY_WITH_TIMEOUT(second.hasPendingConnections(), 800);
        auto *accepted = second.nextPendingConnection();
        readFrame(accepted, 0, frame);
        QCOMPARE(frame.value("v").toInt(), 1);
        accepted->write(discordFrame(1, R"({"evt":"READY"})"));
        readFrame(accepted, 1, frame);
        QCOMPARE(frame.value("args").toObject().value("activity").toObject().value("details"), "Fixture track");
        QVERIFY(!first.hasPendingConnections());
    }

    void discordIncompleteHandshake()
    {
        QVERIFY(writeFile(settings, R"({"VisualizerEnabled":false,"DiscordEnabled":false,
                                       "ArtworkUploadsEnabled":false})"));
        QLocalServer stalled, ready;
        QVERIFY(stalled.listen(home.filePath("discord-ipc-0")));
        QVERIFY(ready.listen(home.filePath("discord-ipc-1")));
        AppController app;
        DiscordRpc rpc(&app, nullptr, 400);
        metadata(app, "minm", "Previous", "core");
        QTRY_VERIFY(stalled.hasPendingConnections());
        auto *first = stalled.nextPendingConnection();
        QJsonObject frame;
        readFrame(first, 0, frame);
        const auto readyFrame = discordFrame(1, R"({"evt":"READY"})");
        first->write(readyFrame.chopped(1));
        metadata(app, "minm", "Current", "core");
        QTRY_VERIFY_WITH_TIMEOUT(ready.hasPendingConnections(), 1500);
        QTRY_COMPARE(first->state(), QLocalSocket::UnconnectedState);
        QCOMPARE(first->bytesAvailable(), 0);
        auto *second = ready.nextPendingConnection();
        readFrame(second, 0, frame);

        // A partial header and a PING are permitted before READY.
        const auto ping = discordFrame(3, R"({"id":42})");
        second->write(ping.left(4));
        QTest::qWait(15);
        QCOMPARE(second->bytesAvailable(), 0);
        second->write(ping.mid(4) + readyFrame);
        readFrame(second, 4, frame);
        QCOMPARE(frame.value("id").toInt(), 42);
        readFrame(second, 1, frame);
        QCOMPARE(frame.value("args").toObject().value("activity").toObject().value("details"), "Current");
    }

    void discordRestartsOnAnEarlierEndpoint()
    {
        QVERIFY(writeFile(settings, R"({"VisualizerEnabled":false,"DiscordEnabled":false,
                                       "ArtworkUploadsEnabled":false})"));
        QLocalServer last, first;
        QVERIFY(last.listen(home.filePath("discord-ipc-9")));
        AppController app;
        DiscordRpc rpc(&app, nullptr, 300);
        metadata(app, "minm", "Current", "core");
        QTRY_VERIFY(last.hasPendingConnections());
        auto *old = last.nextPendingConnection();
        QJsonObject frame;
        readFrame(old, 0, frame);
        const auto ready = discordFrame(1, R"({"evt":"READY"})");
        old->write(ready);
        readFrame(old, 1, frame);
        QVERIFY(first.listen(home.filePath("discord-ipc-0")));
        old->disconnectFromServer();
        QTRY_VERIFY_WITH_TIMEOUT(first.hasPendingConnections(), 1200);
        auto *active = first.nextPendingConnection();
        readFrame(active, 0, frame);
        active->write(ready);
        readFrame(active, 1, frame);
        QCOMPARE(frame.value("args").toObject().value("activity").toObject().value("details"), "Current");
        QVERIFY(!last.hasPendingConnections());
    }

    void discordWaitsBetweenFullScans()
    {
        QVERIFY(writeFile(settings, R"({"DiscordEnabled":false})"));
        QLocalServer server;
        QVERIFY(server.listen(home.filePath("discord-ipc-0")));
        AppController app;
        DiscordRpc rpc(&app, nullptr, 350);
        QTRY_VERIFY(server.hasPendingConnections());
        auto *peer = server.nextPendingConnection();
        QJsonObject frame;
        readFrame(peer, 0, frame);
        QElapsedTimer elapsed;
        elapsed.start();
        peer->disconnectFromServer();
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 1500);
        // Allow timer coalescing but reject an immediate retry loop.
        QVERIFY(elapsed.elapsed() >= 250);
        readFrame(server.nextPendingConnection(), 0, frame);
    }

    void liveControls()
    {
        QVERIFY(writeFile(settings, R"({"Provider":"uxplay","VisualizerEnabled":false,
                                       "DiscordEnabled":false,"ArtworkUploadsEnabled":false})"));
        QVERIFY(script("stdbuf", "shift\nexec \"$@\"\n"));
        QVERIFY(script("uxplay", "echo 'Title: Sample'\nexec /bin/sleep 30\n"));
        QVERIFY(writeFile(home.filePath("pcm"), QByteArray(8192, '\x20')));
        QVERIFY(script("parec", "/bin/cat \"$HOME/pcm\"\nexec /bin/sleep 30\n"));
        QLocalServer server;
        QVERIFY(server.listen(home.filePath("discord-ipc-0")));
        {
            AppController app;
            app.startReceiver();
            QTRY_COMPARE(app.title(), "Sample");
            QSignalSpy restarts(&app, &AppController::runningChanged);
            const QVariantList silent(12, 0.0);
            QCOMPARE(app.visualizerLevels(), silent);
            QVERIFY(!server.hasPendingConnections());

            QVERIFY(app.applyPreferences(" UiPlay ", "uxplay", true, false, false).isEmpty());
            QTRY_VERIFY(app.visualizerLevels().first().toDouble() > 0);
            QVERIFY(!server.hasPendingConnections());
            QVERIFY(app.applyPreferences("UiPlay", "uxplay", false, true, false).isEmpty());
            QCOMPARE(app.visualizerLevels(), silent);

            QTRY_VERIFY(server.hasPendingConnections());
            auto *socket = server.nextPendingConnection();
            QJsonObject frame;
            readFrame(socket, 0, frame);
            QCOMPARE(frame.value("v").toInt(), 1);
            socket->write(discordFrame(1, R"({"evt":"READY"})"));
            readFrame(socket, 1, frame);
            QCOMPARE(frame.value("args").toObject().value("activity").toObject().value("details"), "Sample");

            QVERIFY(app.applyPreferences("UiPlay", "uxplay", false, false, false).isEmpty());
            readFrame(socket, 1, frame);
            QVERIFY(frame.value("args").toObject().value("activity").isNull());
            QTRY_COMPARE(socket->state(), QLocalSocket::UnconnectedState);
            QVERIFY(restarts.isEmpty());
            QCOMPARE(app.title(), "Sample");

            QVERIFY(app.applyPreferences("New name", "uxplay", false, false, false).isEmpty());
            QCOMPARE(restarts.size(), 2);
            QTRY_COMPARE(app.title(), "Sample");
            app.restartReceiver();
            QCOMPARE(restarts.size(), 4);
            QTRY_COMPARE(app.title(), "Sample");
            QCOMPARE(app.visualizerLevels(), silent);
            QVERIFY(!server.hasPendingConnections());
        }

        AppController reopened;
        QCOMPARE(reopened.receiverName(), "New name");
        QVERIFY(!reopened.discordEnabled());
        QVERIFY(!reopened.visualizerEnabled());
        QVERIFY(!reopened.artworkUploadsEnabled());
    }

    void artworkControl()
    {
        QVERIFY(writeFile(settings, R"({"Provider":"uxplay","VisualizerEnabled":false,
                                       "DiscordEnabled":false,"ArtworkUploadsEnabled":false})"));
        qputenv("UIPLAY_APP_SECRET", "test-only");
        ArtNetwork network;
        QVERIFY(script("stdbuf", "shift\nexec \"$@\"\n"));
        QVERIFY(script("uxplay", "exec /bin/sleep 30\n"));
        AppController app(nullptr, &network);
        app.startReceiver();
        QVERIFY(app.running());
        const QByteArray one = "P6\n1 1\n255\nabc", two = "P6\n1 1\n255\ndef";
        metadata(app, "cdid", "test-sender");
        metadata(app, "PICT", one);
        QVERIFY(!app.albumArt().isEmpty());
        QVERIFY(network.requests.isEmpty());
        QVERIFY(app.applyPreferences("UiPlay", "uxplay", false, false, true).isEmpty());
        QVERIFY(network.requests.isEmpty());

        metadata(app, "PICT", two);
        QCOMPARE(network.requests.size(), 1);
        QCOMPARE(network.requests.last()->url().path(), "/auth");
        network.requests.last()->complete("test-token");
        QCOMPARE(network.requests.size(), 2);
        QCOMPARE(network.requests.last()->url().path(), "/upload");
        QCOMPARE(network.uploaded, two);
        network.requests.last()->complete("https://example.invalid/cover.png");
        QCOMPARE(app.remoteAlbumArt(), "https://example.invalid/cover.png");
        const auto local = app.albumArt();
        const auto accent = app.accentColor();
        QSignalSpy changed(&app, &AppController::nowPlayingChanged);
        QVERIFY(app.applyPreferences("UiPlay", "uxplay", false, false, false).isEmpty());
        QCOMPARE(changed.size(), 1);
        QVERIFY(app.remoteAlbumArt().isEmpty());
        QCOMPARE(app.albumArt(), local);
        QCOMPARE(app.accentColor(), accent);

        QVERIFY(app.applyPreferences("UiPlay", "uxplay", false, false, true).isEmpty());
        metadata(app, "PICT", one);
        QCOMPARE(network.requests.size(), 3);
        QCOMPARE(network.requests.last()->url().path(), "/auth");
        network.requests.last()->complete("fresh");
        QCOMPARE(network.requests.size(), 4);
        metadata(app, "PICT", two); // queued behind the previous cover
        QVERIFY(app.applyPreferences("UiPlay", "uxplay", false, false, false).isEmpty());
        QCOMPARE(network.requests.last()->error(), QNetworkReply::OperationCanceledError);
        metadata(app, "PICT", one);
        QVERIFY(app.remoteAlbumArt().isEmpty());
        QCOMPARE(network.requests.size(), 4);
        QVERIFY(!app.logs().contains("test-token"));
        QVERIFY(!app.logs().contains("test-only"));
    }
};

QTEST_MAIN(AppControllerTest)
#include "tst_appcontroller.moc"
