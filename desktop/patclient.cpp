/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "patclient.h"

#include <QHttpMultiPart>
#include <QJsonDocument>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>

namespace {
constexpr int kRetryMs = 400;
constexpr int kOpenMs = 5000;

/* Pat writes addresses as {"Proto": "", "Addr": "N0CALL"}. */
QString address(const QJsonValue &v)
{
	const QJsonObject o = v.toObject();
	const QString proto = o["Proto"].toString();
	const QString addr = o["Addr"].toString();
	return proto.isEmpty() || proto == "SMTP" ? addr : proto + ':' + addr;
}

QStringList addresses(const QJsonValue &v)
{
	QStringList out;
	for (const QJsonValue &a : v.toArray())
		out << address(a);
	return out;
}

MailMessage fromPat(const QJsonObject &o)
{
	MailMessage m;
	m.mid = o["MID"].toString();
	m.date = QDateTime::fromString(o["Date"].toString(), Qt::ISODate).toLocalTime();
	m.from = address(o["From"]);
	m.to = addresses(o["To"]);
	m.cc = addresses(o["Cc"]);
	m.subject = o["Subject"].toString();
	m.body = o["Body"].toString();
	m.body.replace("\r\n", "\n");
	m.unread = o["Unread"].toBool();
	m.peerToPeer = o["P2POnly"].toBool();
	for (const QJsonValue &f : o["Files"].toArray())
		m.files << Attachment {f.toObject()["Name"].toString(),
				       qint64(f.toObject()["Size"].toDouble()), {}};
	return m;
}

QString part(const QString &s)
{
	return QString::fromLatin1(QUrl::toPercentEncoding(s));
}
}

QJsonObject MailMessage::toJson() const
{
	QJsonArray f;
	for (const Attachment &a : files)
		f << QJsonObject {{"name", a.name},
				  {"data", QString::fromLatin1(a.data.toBase64())}};
	return {{"id", mid}, {"date", date.toUTC().toString(Qt::ISODate)},
		{"from", from}, {"to", QJsonArray::fromStringList(to)},
		{"cc", QJsonArray::fromStringList(cc)}, {"subject", subject},
		{"body", body}, {"p2p", peerToPeer}, {"files", f}};
}

MailMessage MailMessage::fromJson(const QJsonObject &o)
{
	auto strings = [](const QJsonValue &v) {
		QStringList l;
		for (const QJsonValue &s : v.toArray())
			l << s.toString();
		return l;
	};
	MailMessage m;
	m.mid = o["id"].toString();
	m.date = QDateTime::fromString(o["date"].toString(), Qt::ISODate).toLocalTime();
	m.from = o["from"].toString();
	m.to = strings(o["to"]);
	m.cc = strings(o["cc"]);
	m.subject = o["subject"].toString();
	m.body = o["body"].toString();
	m.peerToPeer = o["p2p"].toBool();
	m.size = m.body.toUtf8().size();
	for (const QJsonValue &v : o["files"].toArray()) {
		Attachment a;
		a.name = v.toObject()["name"].toString();
		a.data = QByteArray::fromBase64(v.toObject()["data"].toString().toLatin1());
		a.size = a.data.size();
		m.size += a.size;
		m.files << a;
	}
	return m;
}

PatClient::PatClient(QObject *parent) : QObject(parent)
{
	m_net.setProxy(QNetworkProxy::NoProxy);
	/* Once it is trying, it gets a while to answer and then a fresh start. */
	connect(&m_retry, &QTimer::timeout, this, [this] {
		if (m_port) {
			m_retry.start(kOpenMs);
			m_ws.open(m_port, "/ws");
		}
	});
	connect(&m_ws, &WebSocket::opened, this, [this] {
		m_retry.stop();
		emit readyChanged(true);
	});
	connect(&m_ws, &WebSocket::closed, this, [this] {
		emit readyChanged(false);
		if (m_port)
			m_retry.start(kRetryMs);
	});
	connect(&m_ws, &WebSocket::message, this, &PatClient::onMessage);
}

void PatClient::start(quint16 port)
{
	m_port = port;
	m_retry.start(kRetryMs);
}

void PatClient::stop()
{
	m_port = 0;
	m_retry.stop();
	m_ws.close();
	emit readyChanged(false);
}

QNetworkRequest PatClient::request(const QString &path) const
{
	/* fromEncoded, because a message id or an attachment name in the path is
	 * already percent-encoded. */
	return QNetworkRequest(QUrl::fromEncoded(
		QStringLiteral("http://127.0.0.1:%1/api/%2").arg(m_port).arg(path).toLatin1()));
}

/* A folder made by the person can have any name. */
QString PatClient::inBox(const QString &box, const QString &mid, const QString &file)
{
	QString p = "mailbox/" + part(box);
	if (!mid.isEmpty())
		p += '/' + part(mid);
	if (!file.isEmpty())
		p += '/' + part(file);
	return p;
}

void PatClient::finish(QNetworkReply *r, const Reply &done) const
{
	connect(r, &QNetworkReply::finished, this, [r, done] {
		r->deleteLater();
		const QByteArray body = r->readAll();
		if (!done)
			return;
		if (r->error() == QNetworkReply::NoError)
			done(true, body);
		else
			done(false, body.trimmed().isEmpty() ? r->errorString().toUtf8()
							     : body.trimmed());
	});
}

void PatClient::followReason(const QString &line, QString *reason)
{
	/* "*** [1] Reason (address)" is the far end giving up. Pat may lose
	 * the first star, and then leaves the reason out of its own error. */
	static const QRegularExpression gaveUp("^\\*+\\s*(?:\\[\\d+\\]\\s*)*(.+?)(?:\\s*\\([\\d.]+\\))?\\s*$");
	/* Gateways report progress the same way: "*** N0CALL Connected to CMS". */
	static const QRegularExpression progress("\\bconnect(ed|ing) to\\b", QRegularExpression::CaseInsensitiveOption);
	/* Lines Pat wrote itself start with the time, and those it sent with ">". */
	static const QRegularExpression ours("^(\\d{4}/\\d\\d/\\d\\d |>)");
	if (const auto m = gaveUp.match(line); m.hasMatch() && !progress.match(line).hasMatch())
		*reason = m.captured(1);
	else if (!ours.match(line).hasMatch())
		reason->clear();         /* It went on, so that was not the end. */
}

void PatClient::list(const QString &box, const std::function<void(bool, QList<MailMessage>)> &done)
{
	finish(m_net.get(request(inBox(box))), [done](bool ok, const QByteArray &b) {
		QList<MailMessage> out;
		for (const QJsonValue &v : QJsonDocument::fromJson(b).array())
			out << fromPat(v.toObject());
		done(ok, out);
	});
}

void PatClient::fetch(const QString &box, const QString &mid,
		      const std::function<void(bool, MailMessage)> &done)
{
	finish(m_net.get(request(inBox(box, mid))),
	       [done](bool ok, const QByteArray &b) {
		       done(ok, fromPat(QJsonDocument::fromJson(b).object()));
	       });
}

void PatClient::fetchAttachment(const QString &box, const QString &mid,
				const QString &name, const Reply &done)
{
	finish(m_net.get(request(inBox(box, mid, name))), done);
}

void PatClient::remove(const QString &box, const QString &mid, const Reply &done)
{
	finish(m_net.deleteResource(request(inBox(box, mid))), done);
}

void PatClient::move(const QString &from, const QString &mid, const QString &to, const Reply &done)
{
	QNetworkRequest q = request(inBox(to));
	q.setRawHeader("X-Pat-SourcePath", ("/api/" + inBox(from, mid)).toLatin1());
	q.setHeader(QNetworkRequest::ContentTypeHeader, "application/octet-stream");
	finish(m_net.post(q, QByteArray()), done);
}

void PatClient::setRead(const QString &box, const QString &mid, bool read, const Reply &done)
{
	QNetworkRequest q = request(inBox(box, mid) + "/read");
	q.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
	finish(m_net.post(q, read ? QByteArray("{\"Read\":true}") : QByteArray("{\"Read\":false}")),
	       done);
}

void PatClient::post(const MailMessage &m, const Reply &done)
{
	auto *form = new QHttpMultiPart(QHttpMultiPart::FormDataType);
	auto field = [form](const char *name, const QString &value) {
		QHttpPart p;
		p.setHeader(QNetworkRequest::ContentDispositionHeader,
			    QStringLiteral("form-data; name=\"%1\"").arg(QLatin1String(name)));
		p.setBody(value.toUtf8());
		form->append(p);
	};
	field("to", m.to.join(','));
	if (!m.cc.isEmpty())
		field("cc", m.cc.join(','));
	field("subject", m.subject);
	field("body", m.body);
	field("date", QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
	if (m.peerToPeer)
		field("p2ponly", "true");
	if (!m.formKey.isEmpty())
		field("forminstance", m.formKey);
	for (const Attachment &a : m.files) {
		QHttpPart p;
		QString name = a.name;
		name.remove('"').remove('\r').remove('\n');
		p.setHeader(QNetworkRequest::ContentTypeHeader, "application/octet-stream");
		p.setRawHeader("Content-Disposition",
			       "form-data; name=\"files\"; filename=\"" + name.toUtf8() + '"');
		p.setBody(a.data);
		form->append(p);
	}
	QNetworkReply *r = m_net.post(request("mailbox/out"), form);
	form->setParent(r);
	finish(r, done);
}

void PatClient::gateways(const QString &modem, bool download, const Reply &done)
{
	/* No gateway runs Data2G yet. Winlink's list would give VARA's, which
	 * can't hear it. */
	if (modem == "data2g") {
		QTimer::singleShot(0, this, [done] { done(true, "[]"); });
		return;
	}
	finish(m_net.get(request("rmslist?mode=" + (modem == "vara" ? QStringLiteral("varahf") : modem)
				 + (download ? "&force-download=true" : ""))), done);
}

void PatClient::reload(const Reply &done)
{
	finish(m_net.post(request("reload"), QByteArray()), done);
}

void PatClient::forms(const Reply &done) { finish(m_net.get(request("formcatalog")), done); }

void PatClient::updateForms(const Reply &done)
{
	finish(m_net.post(request("formsUpdate"), QByteArray()), done);
}

void PatClient::filledForm(const QString &key, const Reply &done)
{
	finish(m_net.get(request("form?forminstance=" + part(key))), done);
}

QUrl PatClient::formUrl(const QString &form, const QString &key) const
{
	return request("forms?template=" + part(form) + "&forminstance=" + part(key)).url();
}

QUrl PatClient::formReplyUrl(const QString &box, const QString &mid, const QString &file,
			     const QString &key) const
{
	return request(inBox(box, mid, file) + "?rendertohtml=true&in-reply-to=" + part(box + '/' + mid)
		       + "&forminstance=" + part(key)).url();
}

QUrl PatClient::formViewUrl(const QString &box, const QString &mid, const QString &file) const
{
	return request(inBox(box, mid, file) + "?rendertohtml=true").url();
}

void PatClient::check(const QUrl &url, const Reply &done) { finish(m_net.get(QNetworkRequest(url)), done); }

void PatClient::sendPosition(const QDateTime &when, double lat, double lon, const QString &comment, const Reply &done)
{
	/* Pat leaves out N, S, E or W at exactly 0. */
	const auto placed = [](double v) { return v == 0 ? 1e-9 : v; };
	QNetworkRequest q = request("posreport");
	q.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
	finish(m_net.post(q, QJsonDocument(QJsonObject {
		{"date", when.toUTC().toString(Qt::ISODate)}, {"lat", placed(lat)}, {"lon", placed(lon)},
		{"comment", comment}}).toJson(QJsonDocument::Compact)), done);
}

void PatClient::connectTo(const QString &url, const Reply &done)
{
	finish(m_net.post(request("connect?url=" + part(url)), QByteArray()), done);
}

void PatClient::disconnectNow(bool hard)
{
	finish(m_net.post(request(hard ? "disconnect?dirty=true" : "disconnect"), QByteArray()), {});
}

void PatClient::answerPrompt(const QString &id, const QString &value)
{
	m_ws.send({{"prompt_response", QJsonObject {{"id", id}, {"value", value}}}});
}

void PatClient::onMessage(const QJsonObject &o)
{
	if (o.contains("Ping"))
		m_ws.send({{"Pong", true}});
	if (o.contains("UpdateMailbox"))
		emit mailboxChanged();
	if (o.contains("Status")) {
		const QJsonObject s = o["Status"].toObject();
		emit status(s["connected"].toBool(), s["remote_addr"].toString(),
			    !s["active_listeners"].toArray().isEmpty());
	}
	if (o.contains("Progress"))
		emit progress(o["Progress"].toObject());
	if (o.contains("Prompt"))
		emit prompt(o["Prompt"].toObject());
	if (o.contains("PromptAbort"))
		emit promptGone(o["PromptAbort"].toObject()["id"].toString());
	if (o.contains("Notification")) {
		const QJsonObject n = o["Notification"].toObject();
		emit newMail(n["title"].toString(), n["body"].toString());
	}
	if (o.contains("LogLine"))
		emit logLine(o["LogLine"].toString());
}
