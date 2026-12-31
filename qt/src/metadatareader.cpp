#include "metadatareader.h"

#include <QFile>
#include <QScopeGuard>
#include <QSocketNotifier>
#include <QXmlStreamReader>

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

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

    const auto invalid = [this] { emit error(QStringLiteral("Invalid metadata item")); };
    QString kind, code;
    QByteArray data;
    bool hasData = false;
    qint64 expected = -1;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"type" || xml.name() == u"code") {
            QString &field = xml.name() == u"type" ? kind : code;
            const QByteArray hex = xml.readElementText().trimmed().toLatin1();
            if (!field.isEmpty() || hex.size() != 8)
                return invalid();
            // fromHex otherwise silently skips bad characters and accepts half bytes.
            const auto decoded = QByteArray::fromHex(hex);
            if (decoded.toHex() != hex.toLower())
                return invalid();
            field = QString::fromLatin1(decoded);
        } else if (xml.name() == u"length") {
            const auto text = xml.readElementText().trimmed();
            bool ok;
            const auto length = text.toLongLong(&ok);
            if (expected >= 0 || !ok || length < 0 || !text.front().isDigit())
                return invalid();
            expected = length;
        } else if (xml.name() == u"data") {
            if (hasData || xml.attributes().value(u"encoding") != u"base64")
                return invalid();
            hasData = true;
            // Shairport wraps long payloads across lines. Only XML whitespace is optional.
            auto encoded = xml.readElementText().toLatin1();
            encoded.removeIf([](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; });
            if (encoded.size() % 4 == 1)
                return invalid();
            auto decoded = QByteArray::fromBase64Encoding(std::move(encoded),
                                                          QByteArray::AbortOnBase64DecodingErrors);
            if (!decoded)
                return invalid();
            data = std::move(decoded.decoded);
        } else {
            xml.skipCurrentElement();
        }
    }
    // A zero-length event may omit the data element entirely.
    if (xml.hasError() || kind.isEmpty() || code.isEmpty() || data.size() != expected)
        return invalid();
    emit item(kind, code, data);
}

void MetadataReader::run()
{
    // Holding both ends of the FIFO avoids a blocking open at startup and
    // repeated EOF notifications when Shairport closes its writer.
    const int pipe = ::open(QFile::encodeName(m_pipePath).constData(),
                            O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (pipe < 0) {
        emit error(QStringLiteral("Failed to open metadata pipe: %1").arg(qt_error_string(errno)));
        return;
    }
    const auto closePipe = qScopeGuard([pipe] { ::close(pipe); });
    struct stat info {};
    if (::fstat(pipe, &info) != 0 || !S_ISFIFO(info.st_mode)) {
        emit error(QStringLiteral("Expected a Shairport metadata pipe"));
        return;
    }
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
        constexpr qsizetype maximum = 32 * 1024 * 1024;
        constexpr auto openingTag = QByteArrayView("<item>");
        constexpr auto closingTag = QByteArrayView("</item>");
        qsizetype from = std::max<qsizetype>(0, pending.size() - closingTag.size() + 1);
        pending.append(chunk, count);
        while (!isInterruptionRequested()) {
            const qsizetype end = pending.indexOf(closingTag, from);
            if (end < 0)
                break;
            // A new header supersedes a truncated item left by a previous writer.
            const qsizetype start = pending.lastIndexOf(openingTag, end);
            if (start >= 0) {
                const qsizetype length = end + closingTag.size() - start;
                if (length > maximum)
                    emit error(QStringLiteral("Metadata item too large"));
                else
                    readItem(pending.sliced(start, length));
            }
            pending.remove(0, end + closingTag.size());
            from = 0;
        }
        if (pending.size() > maximum) {
            // Keep a newer item or a possible split opening tag on overflow.
            const qsizetype start = pending.lastIndexOf(openingTag);
            pending = start >= 0 && pending.size() - start <= maximum
                ? pending.sliced(start) : pending.right(openingTag.size() - 1);
            emit error(QStringLiteral("Metadata item too large"));
        }
    });
    if (!isInterruptionRequested())
        exec();
}
