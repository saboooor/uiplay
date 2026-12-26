#include "metadatareader.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <sys/stat.h>

class MetadataReaderTest final : public QObject
{
    Q_OBJECT
private slots:
    void stopWithoutWriter()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath("metadata");
        QCOMPARE(::mkfifo(QFile::encodeName(path).constData(), 0600), 0);

        MetadataReader reader(path);
        QSignalSpy started(&reader, &QThread::started);
        reader.start();
        QTRY_COMPARE(started.size(), 1);
        reader.stop();
        reader.stop();
        QVERIFY(!reader.isRunning());
    }

    void stopAfterOpenFailure()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath("missing");
        MetadataReader reader(path);
        QSignalSpy errors(&reader, &MetadataReader::error);
        reader.start();
        QVERIFY(reader.wait(2000));
        reader.stop();
        QCOMPARE(errors.size(), 1);
        QVERIFY(!QFile::exists(path));
    }

    void readAcrossWritesAndRecover()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath("metadata");
        QCOMPARE(::mkfifo(QFile::encodeName(path).constData(), 0600), 0);
        MetadataReader reader(path);
        QSignalSpy items(&reader, &MetadataReader::item);
        QSignalSpy errors(&reader, &MetadataReader::error);
        reader.start();

        QFile pipe(path);
        QVERIFY(pipe.open(QIODevice::ReadWrite | QIODevice::Unbuffered));
        const QByteArray header = "<item><type>636f7265</type><code>6d696e6d</code>";
        const QByteArray empty = header + "<length>0</length></item>\n";
        const QByteArray begin = header + "<length>5</length>\n<data encoding=\"base64\">\n";
        pipe.write(empty + begin + "SGVs\n");
        QTRY_COMPARE(items.size(), 1);
        QVERIFY(items[0][2].toByteArray().isEmpty());

        pipe.write("bG8=</data></it");
        pipe.write("em>\n");
        QTRY_COMPARE(items.size(), 2);
        QCOMPARE(items[1][0].toString(), "core");
        QCOMPARE(items[1][1].toString(), "minm");
        QCOMPARE(items[1][2].toByteArray(), "Hello");

        pipe.write(begin + "QQ==</data></item>\n" + begin);
        pipe.close();
        QTRY_COMPARE(errors.size(), 1);
        QVERIFY(pipe.open(QIODevice::ReadWrite | QIODevice::Unbuffered));
        pipe.write(empty + begin);
        QTRY_COMPARE(items.size(), 3);
        reader.stop();
        QVERIFY(!reader.isRunning());
    }
};

QTEST_GUILESS_MAIN(MetadataReaderTest)
#include "tst_metadatareader.moc"
