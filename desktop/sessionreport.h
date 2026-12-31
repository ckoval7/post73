/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QCoreApplication>

struct SessionState;

/** How a call or a session went, from Pat's log and its own record of sessions. */
class SessionReport {
	Q_DECLARE_TR_FUNCTIONS(SessionReport)
public:
	/** Another call begins. */
	void begin();
	void add(const QString &logLine);

	bool noAnswer() const;
	/** The far end said goodbye, so it wasn't cut off. */
	bool disconnected() const { return m_lastLog.contains("Disconnected."); }
	/** The session was cut off, and the far end didn't say why. */
	bool linkLost() const { return m_farEnd.isEmpty() && m_lastLog.contains("connection lost"); }
	/** What was sent and received, in words. */
	QString mailMoved() const;
	/** Why it failed. @p why is what Pat answered. */
	QString reason(const SessionState &s, const QByteArray &why) const;

private:
	QString m_lastLog;
	QString m_farEnd;            /* Why the far end gave up, in its words. */
	qint64 m_eventsAt = 0;       /* Pat's record of sessions, when this one began. */
	QString m_sentTitle, m_receivedTitle;   /* The last ones. */
};
