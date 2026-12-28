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

	/** The other station here, such as "12 dB, 85%", or nothing. */
	QString received() const;
	/** This one at the far end, such as "78%", or nothing until it has received mail. */
	QString reported() const;
	/** Too long ago to tell what the frequency is like now. */
	bool old(const QDateTime &now) const { return !m_at.isValid() || m_at.secsTo(now) > 60; }

private:
	int m_sn = 0;
	int m_quality = -1, m_reported = -1;    /* -1 when not known. */
	bool m_sentData = false;                /* The last frame sent here. */
	QDateTime m_at;                         /* Of the last one received. */
};
