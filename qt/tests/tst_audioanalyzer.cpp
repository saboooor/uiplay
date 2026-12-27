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
private slots:
    void discardLateResults()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        qunsetenv("FLATPAK_ID");
        qputenv("PATH", directory.path().toUtf8());
        auto script = [&directory](const QString &name, const QByteArray &body) {
            QFile file(directory.filePath(name));
            return file.open(QIODevice::WriteOnly) && file.write("#!/bin/sh\n" + body) > 0
                   && file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        };
        QVERIFY(script("pactl", "echo test-sink\n"));
        QFile pcm(directory.filePath("input"));
        QVERIFY(pcm.open(QIODevice::WriteOnly));
        QCOMPARE(pcm.write(QByteArray(8192, '\x20')), 8192);
        pcm.close();
        qputenv("TEST_PCM", QFile::encodeName(pcm.fileName()));
        const QByteArray capture = "/bin/cat \"$TEST_PCM\"\n";
        QVERIFY(script("parec", capture));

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
        analyzer.start();
        const bool stopped = changes.wait(3000);
        resume.release();
        QVERIFY(pool->waitForDone(3000));
        QVERIFY(stopped);
        QCoreApplication::processEvents();
        QCOMPARE(changes.size(), 1);
        QCOMPARE(analyzer.levels(), QVariantList(12, 0.0));

        // A fresh capture should still be able to publish levels.
        QVERIFY(script("parec", capture + "exec /bin/sleep 10\n"));
        analyzer.start();
        QTRY_VERIFY(analyzer.levels().first().toDouble() > 0.0);

        // Resume without giving the old process time to exit first.
        changes.clear();
        analyzer.stop();
        analyzer.start();
        QTRY_VERIFY(changes.size() >= 2);
        QTRY_VERIFY(analyzer.levels().first().toDouble() > 0.0);
        analyzer.stop();
        QTRY_COMPARE(analyzer.levels(), QVariantList(12, 0.0));
    }
};

QTEST_GUILESS_MAIN(AudioAnalyzerTest)
#include "tst_audioanalyzer.moc"
