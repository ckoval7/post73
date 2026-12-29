/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "sessionreport.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include "session.h"

void SessionReport::begin()
{
	m_lastLog.clear();
	m_farEnd.clear();
	m_sentTitle.clear();
	m_receivedTitle.clear();
	m_eventsAt = QFileInfo(Files::path("pat-events.json")).size();
}

void SessionReport::add(const QString &l)
{
	/* " QSX " is Pat putting the radio back, never the reason a call ended. */
	if (l.contains(" QSX "))
		return;
	m_lastLog = l;
	static const QRegularExpression title("(Transmitting|Receiving) \\[(.*)\\] \\[offset \\d+\\]$");
	if (const auto m = title.match(l); m.hasMatch())
		(m.captured(1) == QLatin1String("Receiving") ? m_receivedTitle : m_sentTitle) = m.captured(2);
	PatClient::followReason(l, &m_farEnd);
}

bool SessionReport::noAnswer() const
{
	return m_lastLog.contains("Unable to establish connection") && !m_lastLog.contains("modem closed");
}

/* What went each way in the session that just ended, by Pat's own record: one JSON
 * object a line, written before it says that the session is over. */
QString SessionReport::mailMoved() const
{
	qsizetype sent = 0, received = 0;
	QFile f(Files::path("pat-events.json"));
	if (f.open(QIODevice::ReadOnly) && f.seek(m_eventsAt <= f.size() ? m_eventsAt : 0))
		while (!f.atEnd()) {
			const QJsonObject o = QJsonDocument::fromJson(f.readLine()).object();
			if (o["what"].toString() != QLatin1String("exchange"))
				continue;
			sent += o["sent"].toArray().size();
			received += o["received"].toArray().size();
		}
	QString in = tr("No new messages.");
	if (received > 1)
		in = tr("%1 new messages arrived.").arg(received);
	else if (received == 1)
		in = m_receivedTitle.isEmpty() ? tr("1 new message arrived.")
					       : tr("\u201c%1\u201d arrived.").arg(m_receivedTitle);
	if (sent == 0)
		return in;
	QString out = tr("%1 messages were sent.").arg(sent);
	if (sent == 1)
		out = m_sentTitle.isEmpty() ? tr("1 message was sent.") : tr("\u201c%1\u201d was sent.").arg(m_sentTitle);
	return out + ' ' + in;
}

QString SessionReport::reason(const SessionState &s, const QByteArray &why) const
{
	/* Pat's reason, without the time in front of it. */
	QString reason = m_lastLog;
	reason.remove(QRegularExpression("^\\d{4}/\\d\\d/\\d\\d \\d\\d:\\d\\d:\\d\\d "));
	if (reason.isEmpty())
		reason = QString::fromUtf8(why);
	if (!s.answered)
		return reason;
	if (!m_farEnd.isEmpty())
		return tr("The other end said: %1").arg(m_farEnd);
	if (reason.contains("connection lost"))
		return s.internet
			? tr("The connection was lost before the session finished. Check your internet connection and try again.")
			: tr("The radio link was lost before the session finished. This can happen when signals are weak "
			     "or fading. You can call again or try another gateway.");
	return reason;
}
