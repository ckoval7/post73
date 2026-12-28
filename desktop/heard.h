/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QCoreApplication>
#include <QDateTime>
#include <QList>

#include "telemetrytypes.h"

/**
 * Who else is on the frequency, from what the modem overhears while idle. Only
 * calls, pings and IDs name anyone. Frames inside a contact have just its number,
 * so they are matched to a call heard earlier.
 */
class Heard {
	Q_DECLARE_TR_FUNCTIONS(Heard)
public:
	void add(const HeardFrame &f, const QDateTime &now);
	void clear() { m_list.clear(); }
	bool isEmpty() const { return m_list.isEmpty(); }
	/** One line on the latest, or nothing. me is the user's own callsign. */
	QString text(const QDateTime &now, const QString &me) const;
	/** The latest ones, one a line. */
	QString history(const QDateTime &now) const;

private:
	struct Contact {
		QString from, to;
		int session = 0xFF;
		int frames = 0;             /**< Other than calls. */
		bool ended = false;
		QDateTime last;
	};
	/** Which contact a frame belongs to, or -1 for a new one. */
	int find(const HeardFrame &f, const QDateTime &now) const;
	static QString past(const Contact &c);
	static bool shown(const Contact &c, const QDateTime &now);

	QList<Contact> m_list;              /**< Latest first. */
};
