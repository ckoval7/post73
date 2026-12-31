/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QCoreApplication>
#include <QDateTime>

#include "telemetrytypes.h"

/** How well the stations hear each other, from the frames that go by. */
class SignalReport {
	Q_DECLARE_TR_FUNCTIONS(SignalReport)
public:
	void add(const FrameRecord &f, const QDateTime &now);
	/** A frame between other stations. */
	void add(const HeardFrame &f, const QDateTime &now);
	void clear() { *this = SignalReport(); }

	/** The other station here, such as "12 dB, readable", or nothing. */
	QString received() const;
	/** This one at the far end, "readable" or "not readable", or nothing until it has received mail. */
	QString reported() const;
	/** Too long ago to tell what the frequency is like now. */
	bool old(const QDateTime &now) const { return !m_at.isValid() || m_at.secsTo(now) > 60; }

private:
	/** The latest data frames one way, true for each that was read. A missed one
	 * is sent again, and mail still moves when only some are read, so it takes
	 * more than a few misses to call the station not readable. */
	struct Tally {
		QList<bool> frames;
		void add(bool read);
		QString text() const;
	};

	int m_sn = 0;
	Tally m_here, m_there;
	bool m_unanswered = false;              /* Data was sent, and nothing has come back. */
	QDateTime m_at;                         /* Of the last one received. */
};
