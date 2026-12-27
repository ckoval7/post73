#pragma once
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QStringList>
#include <QTimer>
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

	QJsonObject toJson() const;                    /**< For drafts. */
	static MailMessage fromJson(const QJsonObject &o);
};

/**
 * The Winlink half, which is Pat running out of sight. This class is the only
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

	void list(const QString &box, std::function<void(bool, QList<MailMessage>)> done);
	void fetch(const QString &box, const QString &mid, std::function<void(bool, MailMessage)> done);
	void fetchAttachment(const QString &box, const QString &mid, const QString &name, Reply done);
	void remove(const QString &box, const QString &mid, Reply done);
	void move(const QString &from, const QString &mid, const QString &to, Reply done);
	void setRead(const QString &box, const QString &mid, bool read, Reply done);
	void post(const MailMessage &m, Reply done);
	void gateways(const QString &modem, bool download, Reply done);
	void reload(Reply done);

	void connectTo(const QString &url, Reply done);  /**< Answers when the session is over. */
	void disconnectNow(bool hard);
	void answerPrompt(const QString &id, const QString &value);

signals:
	void readyChanged(bool ready);
	void mailboxChanged();
	void status(bool dialing, bool connected, const QString &remote);
	void progress(const QJsonObject &p);
	void prompt(const QJsonObject &p);
	void promptGone(const QString &id);
	void newMail(const QString &title, const QString &subject);
	void logLine(const QString &line);

private:
	QNetworkRequest request(const QString &path) const;
	void finish(QNetworkReply *r, Reply done);
	void onMessage(const QJsonObject &o);

	QNetworkAccessManager m_net;
	WebSocket m_ws;
	QTimer m_retry;
	quint16 m_port = 0;
};
