#include "HttpServer.h"

#include <QTcpSocket>
#include <QTimer>
#include <QUrl>

namespace {

constexpr int kMaxHeaderBytes = 64 * 1024;
constexpr qint64 kMaxBodyBytes = 8 * 1024 * 1024;
constexpr int kIdleTimeoutMs = 30000;

enum class Parse { Incomplete, Complete, Error };

QByteArray reasonPhrase(int status)
{
    switch (status) {
    case 100: return "Continue";
    case 200: return "OK";
    case 201: return "Created";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 413: return "Payload Too Large";
    case 415: return "Unsupported Media Type";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    default: return "Unknown";
    }
}

// Parses headers into `req` as soon as they are complete (even if the body is not), so the
// caller can react to "Expect: 100-continue".
Parse parseRequest(const QByteArray &buf, HttpRequest *req, bool *headersDone, int *errStatus)
{
    *headersDone = false;
    int headerEnd = buf.indexOf("\r\n\r\n");
    int sepLen = 4;
    if (headerEnd < 0) {
        const int alt = buf.indexOf("\n\n");
        if (alt >= 0) {
            headerEnd = alt;
            sepLen = 2;
        }
    }
    if (headerEnd < 0) {
        if (buf.size() > kMaxHeaderBytes) {
            *errStatus = 431;
            return Parse::Error;
        }
        return Parse::Incomplete;
    }

    const QList<QByteArray> lines = buf.left(headerEnd).split('\n');
    const QList<QByteArray> requestLine = lines.value(0).trimmed().split(' ');
    if (requestLine.size() < 2) {
        *errStatus = 400;
        return Parse::Error;
    }
    req->method = requestLine.at(0).toUpper();
    QByteArray target = requestLine.at(1);
    if (target.startsWith("http://") || target.startsWith("https://")) {
        const QUrl u(QString::fromLatin1(target));
        target = u.path(QUrl::FullyEncoded).toLatin1();
        if (u.hasQuery())
            target += '?' + u.query(QUrl::FullyEncoded).toLatin1();
    }
    const int q = target.indexOf('?');
    const QByteArray rawPath = q < 0 ? target : target.left(q);
    QByteArray rawQuery = q < 0 ? QByteArray() : target.mid(q + 1);
    req->path = QUrl::fromPercentEncoding(rawPath);
    rawQuery.replace('+', "%20");
    req->query = QUrlQuery(QString::fromLatin1(rawQuery));

    req->headers.clear();
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines.at(i).trimmed();
        const int colon = line.indexOf(':');
        if (colon <= 0)
            continue;
        const QByteArray name = line.left(colon).trimmed().toLower();
        const QByteArray value = line.mid(colon + 1).trimmed();
        if (req->headers.contains(name))
            req->headers[name] += ", " + value;
        else
            req->headers.insert(name, value);
    }
    *headersDone = true;

    const int bodyStart = headerEnd + sepLen;
    if (req->headers.value("transfer-encoding").toLower().contains("chunked")) {
        QByteArray body;
        int pos = bodyStart;
        for (;;) {
            const int le = buf.indexOf("\r\n", pos);
            if (le < 0)
                return Parse::Incomplete;
            QByteArray sizeLine = buf.mid(pos, le - pos);
            const int semi = sizeLine.indexOf(';');
            if (semi >= 0)
                sizeLine.truncate(semi);
            bool ok = false;
            const qint64 size = sizeLine.trimmed().toLongLong(&ok, 16);
            if (!ok || size < 0) {
                *errStatus = 400;
                return Parse::Error;
            }
            pos = le + 2;
            if (size == 0) {
                // Skip optional trailers up to the terminating empty line.
                for (;;) {
                    const int end = buf.indexOf("\r\n", pos);
                    if (end < 0)
                        return Parse::Incomplete;
                    if (end == pos)
                        break;
                    pos = end + 2;
                }
                break;
            }
            if (body.size() + size > kMaxBodyBytes) {
                *errStatus = 413;
                return Parse::Error;
            }
            if (buf.size() < pos + size + 2)
                return Parse::Incomplete;
            body.append(buf.mid(pos, int(size)));
            pos += int(size) + 2;
        }
        req->body = body;
        return Parse::Complete;
    }

    bool ok = true;
    const QByteArray cl = req->headers.value("content-length", "0");
    const qint64 len = cl.toLongLong(&ok);
    if (!ok || len < 0) {
        *errStatus = 400;
        return Parse::Error;
    }
    if (len > kMaxBodyBytes) {
        *errStatus = 413;
        return Parse::Error;
    }
    if (buf.size() - bodyStart < len)
        return Parse::Incomplete;
    req->body = buf.mid(bodyStart, int(len));
    return Parse::Complete;
}

} // namespace

// ---------------------------------------------------------------- HttpResponse

HttpResponse HttpResponse::json(int status, const QJsonObject &o)
{
    return jsonDoc(status, QJsonDocument(o));
}

HttpResponse HttpResponse::jsonDoc(int status, const QJsonDocument &d)
{
    HttpResponse r;
    r.status = status;
    r.body = d.toJson(QJsonDocument::Compact);
    return r;
}

HttpResponse HttpResponse::text(int status, const QByteArray &body, const QByteArray &contentType)
{
    HttpResponse r;
    r.status = status;
    r.body = body;
    r.contentType = contentType;
    return r;
}

HttpResponse HttpResponse::error(int status, const QString &message)
{
    QJsonObject o;
    o[QStringLiteral("error")] = message;
    return json(status, o);
}

HttpResponse HttpResponse::empty(int status)
{
    HttpResponse r;
    r.status = status;
    r.contentType.clear();
    return r;
}

// ---------------------------------------------------------------- HttpServer

HttpServer::HttpServer(Handler handler, QObject *parent)
    : QObject(parent), m_handler(std::move(handler))
{
    connect(&m_server, &QTcpServer::newConnection, this, &HttpServer::onNewConnection);
}

bool HttpServer::listen(const QHostAddress &address, quint16 port)
{
    return m_server.listen(address, port);
}

void HttpServer::onNewConnection()
{
    while (QTcpSocket *s = m_server.nextPendingConnection()) {
        m_buffers.insert(s, QByteArray());
        connect(s, &QTcpSocket::readyRead, this, [this, s] { onReadyRead(s); });
        connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        connect(s, &QObject::destroyed, this, [this, s] {
            m_buffers.remove(s);
            m_continued.remove(s);
        });
        // Drop connections that never finish sending a request.
        QTimer::singleShot(kIdleTimeoutMs, s, [s] { s->abort(); });
    }
}

void HttpServer::onReadyRead(QTcpSocket *s)
{
    auto it = m_buffers.find(s);
    if (it == m_buffers.end()) {
        s->readAll(); // request already answered; ignore anything else
        return;
    }
    it.value().append(s->readAll());

    HttpRequest req;
    bool headersDone = false;
    int errStatus = 400;
    const Parse result = parseRequest(it.value(), &req, &headersDone, &errStatus);
    if (result == Parse::Incomplete) {
        if (headersDone && !m_continued.contains(s)
            && req.header("expect").toLower() == "100-continue") {
            m_continued.insert(s);
            s->write("HTTP/1.1 100 Continue\r\n\r\n");
        }
        return;
    }
    m_buffers.erase(it);

    if (result == Parse::Error) {
        send(s, HttpResponse::error(errStatus, QString::fromLatin1(reasonPhrase(errStatus))), false);
        return;
    }
    const bool head = req.method == "HEAD";
    if (head)
        req.method = "GET";
    HttpResponse resp;
    try {
        resp = m_handler(req);
    } catch (const std::exception &e) {
        resp = HttpResponse::error(500, QString::fromUtf8(e.what()));
    }
    send(s, resp, head);
}

void HttpServer::send(QTcpSocket *s, const HttpResponse &r, bool headOnly)
{
    QByteArray out;
    out.reserve(r.body.size() + 256);
    out += "HTTP/1.1 " + QByteArray::number(r.status) + ' ' + reasonPhrase(r.status) + "\r\n";
    if (!r.contentType.isEmpty())
        out += "Content-Type: " + r.contentType + "\r\n";
    out += "Content-Length: " + QByteArray::number(r.body.size()) + "\r\n";
    out += "Connection: close\r\n";
    out += "Cache-Control: no-store\r\n";
    out += "X-Content-Type-Options: nosniff\r\n";
    for (const auto &h : r.extraHeaders)
        out += h.first + ": " + h.second + "\r\n";
    out += "\r\n";
    if (!headOnly)
        out += r.body;
    s->write(out);
    s->disconnectFromHost();
}
