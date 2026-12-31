#include "audioanalyzer.h"

#include <QFile>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThreadPool>

class AudioAnalyzerTest final : public QObject
{
    Q_OBJECT

    static bool script(const QTemporaryDir &directory, const QString &name, const QByteArray &body)
    {
        QFile file(directory.filePath(name));
        return file.open(QIODevice::WriteOnly) && file.write("#!/bin/sh\n" + body) > 0
               && file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }

private slots:
    void discardLateResults()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        qunsetenv("FLATPAK_ID");
        qputenv("PATH", directory.path().toUtf8());
        QFile pcm(directory.filePath("input"));
        QVERIFY(pcm.open(QIODevice::WriteOnly));
        QCOMPARE(pcm.write(QByteArray(8192, '\x20')), 8192);
        pcm.close();
        qputenv("TEST_PCM", QFile::encodeName(pcm.fileName()));
        const QByteArray capture = "/bin/cat \"$TEST_PCM\"\n";
        QVERIFY(script(directory, "parec", capture));

        // Hold the only worker until the capture process has finished.
        auto *pool = QThreadPool::globalInstance();
        pool->setMaxThreadCount(1);
        QSemaphore ready, resume;
        pool->start([&] {
            ready.release();
            resume.acquire();
        });
        ready.acquire();
        AudioAnalyzer analyzer;
        QSignalSpy changes(&analyzer, &AudioAnalyzer::levelsChanged);
        analyzer.setActive(true);
        const bool stopped = changes.wait(3000);
        resume.release();
        QVERIFY(pool->waitForDone(3000));
        QVERIFY(stopped);
        QCoreApplication::processEvents();
        QCOMPARE(changes.size(), 1);
        QCOMPARE(analyzer.levels(), QVariantList(12, 0.0));

        // A fresh capture should still be able to publish levels.
        QVERIFY(script(directory, "parec", capture + "exec /bin/sleep 10\n"));
        analyzer.setActive(true);
        QTRY_VERIFY(analyzer.levels().first().toDouble() > 0.0);
    }

    void pauseAndResume_data()
    {
        QTest::addColumn<bool>("flatpak");
        QTest::newRow("native") << false;
        QTest::newRow("flatpak") << true;
    }

    void pauseAndResume()
    {
        QFETCH(bool, flatpak);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        qputenv("PATH", QFile::encodeName(directory.path()));
        QByteArray command;
        if (flatpak) {
            qputenv("FLATPAK_ID", "test");
            command = R"(
                [ "$1" = --host ] && [ "$2" = --watch-bus ] && [ "$3" = parec ] || exit 1
                shift 3
            )";
        } else {
            qunsetenv("FLATPAK_ID");
        }

        QFile pcm(directory.filePath("partial"));
        QVERIFY(pcm.open(QIODevice::WriteOnly));
        QCOMPARE(pcm.write(QByteArray(8195, '\x20')), 8195);
        pcm.close();
        qputenv("TEST_PCM", QFile::encodeName(pcm.fileName()));
        command += R"(
            [ "$1" = --device=@DEFAULT_MONITOR@ ] || exit 2
            /bin/cat "$TEST_PCM"
            exec /bin/sleep 10
        )";
        QVERIFY(script(directory, flatpak ? "flatpak-spawn" : "parec", command));

        AudioAnalyzer analyzer;
        const QVariantList silent(12, 0.0);
        for (int i = 0; i < 4; ++i) {
            // Pause before the start notification or the previous child exit can arrive.
            analyzer.setActive(true);
            analyzer.setActive(false);
            QCOMPARE(analyzer.levels(), silent);
            analyzer.setActive(true);
            QTRY_VERIFY_WITH_TIMEOUT(analyzer.levels().first().toDouble() > 0.0, 1500);
            analyzer.setActive(false);
            QCOMPARE(analyzer.levels(), silent);
        }
        QSignalSpy changes(&analyzer, &AudioAnalyzer::levelsChanged);
        analyzer.setActive(false);
        QVERIFY(QThreadPool::globalInstance()->waitForDone(2000));
        QVERIFY(!changes.wait(100));
        QCOMPARE(analyzer.levels(), silent);
    }

    void recoverFromMissingLauncher()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        qputenv("PATH", QFile::encodeName(directory.path()));
        qputenv("FLATPAK_ID", "test");
        AudioAnalyzer analyzer;
        QSignalSpy changes(&analyzer, &AudioAnalyzer::levelsChanged);
        analyzer.setActive(true);
        QTRY_COMPARE(changes.size(), 1);
        QCOMPARE(analyzer.levels(), QVariantList(12, 0.0));
        QVERIFY(script(directory, "flatpak-spawn", "exit 0\n"));
        analyzer.setActive(true);
        QTRY_COMPARE(changes.size(), 2);
    }
};

QTEST_GUILESS_MAIN(AudioAnalyzerTest)
#include "tst_audioanalyzer.moc"
