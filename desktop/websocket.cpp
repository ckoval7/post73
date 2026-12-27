#include "websocket.h"

#include <QHostAddress>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QtEndian>

namespace {
constexpr quint64 kMaxMessage = 16 * 1024 * 1024;
}

WebSocket::WebSocket(QObject *parent) : QObject(parent)
{
	connect(&m_sock, &QTcpSocket::connected, this, [this] {
		QByteArray key(16, 0);
		for (char &c : key)
			c = char(QRandomGenerator::global()->bounded(256));
		m_sock.write("GET " + m_path + " HTTP/1.1\r\nHost: 127.0.0.1:"
			     + QByteArray::number(m_port)
			     + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
			       "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: "
			     + key.toBase64() + "\r\n\r\n");
	});
	connect(&m_sock, &QTcpSocket::readyRead, this, &WebSocket::onReadyRead);
	connect(&m_sock, &QTcpSocket::disconnected, this, &WebSocket::onDisconnected);
	connect(&m_sock, &QTcpSocket::errorOccurred, this, [this] {
		if (m_sock.state() == QAbstractSocket::UnconnectedState)
			onDisconnected();
	});
}

void WebSocket::open(quint16 port, const QByteArray &path)
{
	close();
	m_port = port;
	m_path = path;
	m_sock.connectToHost(QHostAddress(QHostAddress::LocalHost), port);
}

void WebSocket::close()
{
	const QSignalBlocker quiet(this);
	m_sock.abort();
	m_open = false;
	m_buf.clear();
	m_text.clear();
}

void WebSocket::onDisconnected()
{
	m_open = false;
	m_buf.clear();
	m_text.clear();
	emit closed();
}

void WebSocket::send(const QJsonObject &o)
{
	frame(1, QJsonDocument(o).toJson(QJsonDocument::Compact));
}

void WebSocket::frame(quint8 opcode, QByteArray p)
{
	if (!m_open)
		return;
	QByteArray head(1, char(0x80 | opcode));
	if (p.size() < 126) {
		head += char(0x80 | p.size());
	} else if (p.size() < 65536) {
		head += char(0x80 | 126);
		const quint16 n = qToBigEndian(quint16(p.size()));
		head.append(reinterpret_cast<const char *>(&n), 2);
	} else {
		head += char(0x80 | 127);
		const quint64 n = qToBigEndian(quint64(p.size()));
		head.append(reinterpret_cast<const char *>(&n), 8);
	}
	const quint32 r = QRandomGenerator::global()->generate();
	const QByteArray mask(reinterpret_cast<const char *>(&r), 4);
	for (int i = 0; i < p.size(); i++)
		p[i] = char(p[i] ^ mask[i % 4]);
	m_sock.write(head + mask + p);
}

void WebSocket::onReadyRead()
{
	m_buf += m_sock.readAll();
	if (!m_open) {
		const int end = m_buf.indexOf("\r\n\r\n");
		if (end < 0)
			return;
		if (!m_buf.startsWith("HTTP/1.1 101")) {
			m_sock.abort();
			return;
		}
		m_buf.remove(0, end + 4);
		m_open = true;
		emit opened();
	}
	while (m_open && m_buf.size() >= 2) {
		const auto *b = reinterpret_cast<const uchar *>(m_buf.constData());
		quint64 len = b[1] & 0x7f;
		int head = 2;
		if (len == 126)
			head = 4;
		else if (len == 127)
			head = 10;
		if (m_buf.size() < head)
			return;
		if (head == 4)
			len = qFromBigEndian<quint16>(b + 2);
		else if (head == 10)
			len = qFromBigEndian<quint64>(b + 2);
		if (len > kMaxMessage) {
			m_sock.abort();
			return;
		}
		if (quint64(m_buf.size()) < head + len)
			return;
		const bool fin = b[0] & 0x80;
		const int op = b[0] & 0x0f;
		const QByteArray payload = m_buf.mid(head, int(len));
		m_buf.remove(0, head + int(len));

		if (op == 8) {
			m_sock.disconnectFromHost();
			return;
		}
		if (op == 9) {
			frame(10, payload);
			continue;
		}
		if (op > 2)
			continue;
		m_text += payload;
		if (!fin)
			continue;
		const QByteArray text = m_text;
		m_text.clear();
		emit message(QJsonDocument::fromJson(text).object());
	}
}
