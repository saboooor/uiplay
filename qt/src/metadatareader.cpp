#include "metadatareader.h"

#include <QFile>
#include <QScopeGuard>
#include <QSocketNotifier>
#include <QXmlStreamReader>

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>

MetadataReader::MetadataReader(QString pipePath, QObject *parent)
    : QThread(parent), m_pipePath(std::move(pipePath))
{
}

MetadataReader::~MetadataReader()
{
    stop();
}

void MetadataReader::stop()
{
    requestInterruption();
    quit();
    wait();
}

void MetadataReader::readItem(const QByteArray &bytes)
{
    QXmlStreamReader xml(bytes);
    if (!xml.readNextStartElement() || xml.name() != u"item")
        return;

    QString kind, code;
    QByteArray data;
    bool validLength = false;
    qint64 expected = -1;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"type")
            kind = QString::fromLatin1(QByteArray::fromHex(xml.readElementText().toLatin1()));
        else if (xml.name() == u"code")
            code = QString::fromLatin1(QByteArray::fromHex(xml.readElementText().toLatin1()));
        else if (xml.name() == u"length")
            expected = xml.readElementText().toLongLong(&validLength);
        else if (xml.name() == u"data" && xml.attributes().value(u"encoding") == u"base64")
            data = QByteArray::fromBase64(xml.readElementText().toLatin1());
        else
            xml.skipCurrentElement();
    }
    if (xml.hasError() || kind.size() != 4 || code.size() != 4 || !validLength || data.size() != expected) {
        emit error(QStringLiteral("Invalid metadata item"));
        return;
    }
    emit item(kind, code, data);
}

void MetadataReader::run()
{
    // Holding both ends of the FIFO avoids a blocking open at startup and
    // repeated EOF notifications when Shairport closes its writer.
    const int pipe = ::open(QFile::encodeName(m_pipePath).constData(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (pipe < 0) {
        emit error(QStringLiteral("Failed to open metadata pipe: %1").arg(qt_error_string(errno)));
        return;
    }
    const auto closePipe = qScopeGuard([pipe] { ::close(pipe); });
    QByteArray pending;
    QSocketNotifier notifier(pipe, QSocketNotifier::Read);
    connect(&notifier, &QSocketNotifier::activated, &notifier, [this, pipe, &pending] {
        char chunk[16384];
        const ssize_t count = ::read(pipe, chunk, sizeof(chunk));
        if (count < 0 && (errno == EAGAIN || errno == EINTR))
            return;
        if (count <= 0) {
            emit error(QStringLiteral("Failed to read metadata pipe"));
            quit();
            return;
        }

        // An item can span many reads (especially cover art). Only rescan
        // the bytes where the closing tag could straddle a read boundary.
        constexpr auto closingTag = QByteArrayView("</item>");
        qsizetype from = std::max<qsizetype>(0, pending.size() - closingTag.size() + 1);
        pending.append(chunk, count);
        while (!isInterruptionRequested()) {
            const qsizetype end = pending.indexOf(closingTag, from);
            if (end < 0)
                break;
            // A new header supersedes a truncated item left by a previous writer.
            const qsizetype start = pending.lastIndexOf("<item>", end);
            if (start >= 0)
                readItem(pending.sliced(start, end + closingTag.size() - start));
            pending.remove(0, end + closingTag.size());
            from = 0;
        }
        if (pending.size() > 32 * 1024 * 1024) {
            pending.clear();
            emit error(QStringLiteral("Metadata item too large"));
        }
    });
    if (!isInterruptionRequested())
        exec();
}
