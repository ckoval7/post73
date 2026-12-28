/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <QTcpSocket>

/**
 * Just enough of a WebSocket client for Pat's event stream: JSON text messages
 * over a connection to this computer. Qt's own module would be one more library
 * to ship for this.
 */
class WebSocket : public QObject {
	Q_OBJECT
public:
	explicit WebSocket(QObject *parent = nullptr);
	~WebSocket() override;
	void open(quint16 port, const QByteArray &path);
	void close();
	bool isOpen() const { return m_open; }
	void send(const QJsonObject &o);

signals:
	void opened();
	void closed();
	void message(const QJsonObject &o);

private:
	void frame(quint8 opcode, QByteArray payload);
	void onReadyRead();
	bool readHandshake();                /**< False until Pat has accepted. */
	bool readFrame();                    /**< False if there is no whole one yet, or no more to come. */
	void onDisconnected();

	QTcpSocket m_sock;
	QByteArray m_buf, m_text, m_path;
	quint16 m_port = 0;
	bool m_open = false;
};
