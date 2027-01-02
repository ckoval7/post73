/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <functional>

#include "websocket.h"

struct Attachment {
	QString name;
	qint64 size = 0;
	QByteArray data;   /**< Only for messages being written. */
};

struct MailMessage {
	QString mid;
	QDateTime date;
	QString from;
	QStringList to, cc;
	QString subject, body;
	QList<Attachment> files;
	qint64 size = -1;          /**< -1 if unknown. */
	bool unread = false;
	bool peerToPeer = false;
	QString formKey;           /**< Pat holds a filled-in form under this key. */

	QJsonObject toJson() const;                    /**< For drafts. */
	static MailMessage fromJson(const QJsonObject &o);
};

/**
 * The Winlink half, which is Pat. This class is the only
 * one that knows Pat's HTTP interface.
 */
class PatClient : public QObject {
	Q_OBJECT
public:
	using Reply = std::function<void(bool ok, const QByteArray &body)>;

	explicit PatClient(QObject *parent = nullptr);
	void start(quint16 port);     /**< Keeps trying until stop(). */
	void stop();
	bool ready() const { return m_ws.isOpen(); }

	/** Follows Pat's log to keep the reason the far end gave for ending the
	 * session, in its words. Empty if it gave none. */
	static void followReason(const QString &line, QString *reason);

	void list(const QString &box, const std::function<void(bool, QList<MailMessage>)> &done);
	void fetch(const QString &box, const QString &mid, const std::function<void(bool, MailMessage)> &done);
	void fetchAttachment(const QString &box, const QString &mid, const QString &name, const Reply &done);
	void remove(const QString &box, const QString &mid, const Reply &done);
	void move(const QString &from, const QString &mid, const QString &to, const Reply &done);
	void setRead(const QString &box, const QString &mid, bool read, const Reply &done);
	void post(const MailMessage &m, const Reply &done);
	void gateways(const QString &modem, bool download, const Reply &done);
	/** Nothing asked of Pat is waiting for an answer, so it can be restarted. */
	bool quiet() const { return m_waiting == 0; }

	/* Winlink forms. The browser shows them, as Pat serves them, and Pat keeps
	 * what was filled in under a key chosen here. */
	void forms(const Reply &done);                          /**< The tree of installed forms. */
	void updateForms(const Reply &done);                    /**< Downloads the standard ones. */
	void filledForm(const QString &key, const Reply &done); /**< Fails until it is submitted. */
	QUrl formUrl(const QString &form, const QString &key) const;
	QUrl formReplyUrl(const QString &box, const QString &mid, const QString &file, const QString &key) const;
	QUrl formViewUrl(const QString &box, const QString &mid, const QString &file) const;
	void check(const QUrl &url, const Reply &done);         /**< Whether Pat can show it. */

	/** @p when is the time on the report. */
	void sendPosition(const QDateTime &when, double lat, double lon, const QString &comment, const Reply &done);

	void connectTo(const QString &url, const Reply &done);  /**< Answers when the session is over. */
	void disconnectNow(bool hard);
	void answerPrompt(const QString &id, const QString &value);

signals:
	void readyChanged(bool ready);
	void becameQuiet();
	void mailboxChanged();
	/** remote is the kind of link and the station, as in "ardop:N0CALL". */
	void status(bool connected, const QString &remote, bool listening);
	void progress(const QJsonObject &p);
	void prompt(const QJsonObject &p);
	void promptGone(const QString &id);
	void newMail(const QString &title, const QString &subject);
	void logLine(const QString &line);

private:
	static QString inBox(const QString &box, const QString &mid = {}, const QString &file = {});
	QNetworkRequest request(const QString &path) const;
	void finish(QNetworkReply *r, const Reply &done);
	void onMessage(const QJsonObject &o);

	QNetworkAccessManager m_net;
	WebSocket m_ws;
	QTimer m_retry;
	quint16 m_port = 0;
	int m_waiting = 0;         /* Requests without an answer yet. */
};
