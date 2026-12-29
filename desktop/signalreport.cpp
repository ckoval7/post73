/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "signalreport.h"

extern "C" {
#include "codec/frame.h"
#include "link/quality.h"
}

void SignalReport::add(const FrameRecord &f, const QDateTime &now)
{
	const quint8 t = f.frameType;
	/* Only these are long enough for the figure to mean much. */
	const bool data = t > ARDOP_FT_PING && t < ARDOP_FRAME_DATA_ACK_MIN;
	if (f.direction == FrameRecord::Sent) {
		m_sentData = data;
		return;
	}
	m_at = now;
	m_sn = f.sn;
	if (data)
		m_quality = f.direction == FrameRecord::Received ? f.quality : 0;
	/* The answer to a data frame says how well it arrived. The answer to
	 * anything else is the same frame, but always says 100. */
	const bool answer = t <= ARDOP_FRAME_DATA_NAK_MAX || t >= ARDOP_FRAME_DATA_ACK_MIN;
	if (answer && m_sentData && f.direction == FrameRecord::Received)
		m_reported = ardop_quality_from_type(t);
}

void SignalReport::add(const HeardFrame &f, const QDateTime &now)
{
	clear();                /* What is left of an earlier contact is not about these. */
	m_at = now;
	m_sn = f.sn;
}

QString SignalReport::received() const
{
	if (!m_at.isValid())
		return {};
	const QString db = tr("%1 dB").arg(m_sn);
	if (m_quality < 0)
		return db;
	return m_quality ? tr("%1, %2%").arg(db).arg(m_quality) : tr("%1, not readable").arg(db);
}

QString SignalReport::reported() const
{
	if (m_reported < 0)
		return {};
	/* 38 is the lowest the frame can say. */
	return m_reported <= 38 ? tr("38% or less") : tr("%1%").arg(m_reported);
}
