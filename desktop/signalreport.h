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

	/** The other station here, such as "12 dB, 9 of 10 read", or nothing. */
	QString received() const;
	/** This one at the far end, such as "4 of 5 read", or nothing until it has received mail. */
	QString reported() const;
	/** Too long ago to tell what the frequency is like now. */
	bool old(const QDateTime &now) const { return !m_at.isValid() || m_at.secsTo(now) > 60; }

	/** How many of the latest data frames count. */
	static constexpr int kFrames = 10;

private:
	/** The latest data frames one way, true for each that was read. A missed one
	 * is sent again, so a single miss says little about the link. */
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
