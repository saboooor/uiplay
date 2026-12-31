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

    void rejectNonPipe()
    {
        QTemporaryDir directory;
        const auto fileName = directory.filePath("regular");
        QFile file(fileName);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("<item><type>636F7265</type><code>6D696E6D</code><length>0</length></item>");
        file.close();
        const auto link = directory.filePath("link");
        const auto pipe = directory.filePath("pipe");
        QCOMPARE(::mkfifo(QFile::encodeName(pipe).constData(), 0600), 0);
        QVERIFY(QFile::link(pipe, link));
        for (const auto &path : {fileName, link}) {
            MetadataReader reader(path);
            QSignalSpy items(&reader, &MetadataReader::item);
            QSignalSpy errors(&reader, &MetadataReader::error);
            reader.start();
            QVERIFY(reader.wait(2000));
            QCOMPARE(errors.size(), 1);
            QVERIFY(items.isEmpty());
        }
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

    void rejectMalformedFields()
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

        const QByteArray type = "<type>636f7265</type>", code = "<code>6d696e6d</code>";
        const QByteArray zero = "<length>0</length>", one = "<length>1</length>";
        const QByteArray data = R"(<data encoding="base64">QQ==</data>)";
        const QList<QByteArray> invalid = {
            "<type>63z6f7265</type>" + code + zero,
            type + "<code>6d696e6</code>" + zero,
            type + type + code + zero,
            type + code + code + zero,
            type + code + zero + zero,
            type + code + "<length>-0</length>",
            type + code + one,
            type + code + one + data + data,
            type + code + zero + "<data encoding=\"raw\">bad</data>",
            type + code + zero + "<data encoding=\"base64\">!</data>",
            type + code + zero + "<data encoding=\"base64\">A</data>",
            type + code + one + "<data encoding=\"base64\">Q*Q==</data>"
        };
        QByteArray batch;
        for (const QByteArray &body : invalid)
            batch += "<item>" + body + "</item>\n";
        batch += "<item>" + type + code + zero + "</item>\n";
        batch += "<item>" + type + code + "<extension/>" + one
                 + "<data encoding=\"base64\">\r\n Q\tQ==\n</data></item>";
        QCOMPARE(pipe.write(batch), batch.size());
        QTRY_COMPARE(items.size() + errors.size(), invalid.size() + 2);
        reader.stop();
        QCOMPARE(errors.size(), invalid.size());
        QCOMPARE(items.size(), 2);
        QVERIFY(items[0][2].toByteArray().isEmpty());
        QCOMPARE(items[1][2].toByteArray(), "A");
    }

    void foldedBinaryPayloads()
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
        const QList<int> lengths{0, 1, 2, 3, 255, 256, 257, 16383, 16384, 16385, 1024 * 1024};
        QList<QByteArray> payloads;
        for (int length : lengths) {
            QByteArray payload(length, '\0');
            for (int index = 0; index < length; ++index)
                payload[index] = char(index & 0xff);
            payloads.append(payload);
            const QByteArray encoded = payload.toBase64();
            QByteArray body = "<item><type>73736e63</type><code>50494354</code><length>"
                              + QByteArray::number(length) + "</length><data encoding=\"base64\">";
            for (qsizetype offset = 0; offset < encoded.size(); offset += 76)
                body += encoded.mid(offset, 76) + "\r\n";
            body += "</data></item>";
            QCOMPARE(pipe.write(body), body.size());
        }
        QTRY_COMPARE(items.size(), lengths.size());
        reader.stop();
        QVERIFY(errors.isEmpty());
        for (qsizetype index = 0; index < items.size(); ++index) {
            QCOMPARE(items[index][0].toString(), "ssnc");
            QCOMPARE(items[index][1].toString(), "PICT");
            QCOMPARE(items[index][2].toByteArray(), payloads[index]);
        }
    }

    void recoverAtSizeLimit()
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

        // A fresh header can start in the same read that exceeded the limit.
        const QByteArray chunk(64 * 1024, 'x');
        for (int i = 0; i < 512; ++i)
            QCOMPARE(pipe.write(chunk), chunk.size());
        QCOMPARE(pipe.write("<it"), 3);
        QTRY_COMPARE(errors.size(), 1);
        pipe.write("em><type>636F7265</type><code>6D696E6D</code><length>0</length></item>");
        QTRY_COMPARE_WITH_TIMEOUT(items.size(), 1, 1000);
        QCOMPARE(items[0][1].toString(), "minm");
        QCOMPARE(errors.size(), 1);
    }
};

QTEST_GUILESS_MAIN(MetadataReaderTest)
#include "tst_metadatareader.moc"
