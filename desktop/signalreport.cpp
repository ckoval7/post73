/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "signalreport.h"

extern "C" {
#include "codec/frame.h"
}

void SignalReport::Tally::add(bool read)
{
	frames.append(read);
	if (frames.size() > 10)
		frames.removeFirst();
}

QString SignalReport::Tally::text() const
{
	const auto read = frames.count(true);
	if (frames.size() < 5)          /* Too few to call it not readable. */
		return read ? tr("readable") : QString();
	return 3 * read >= frames.size() ? tr("readable") : tr("not readable");
}

void SignalReport::add(const FrameRecord &f, const QDateTime &now)
{
	const quint8 t = f.frameType;
	const bool data = t > ARDOP_FT_PING && t < ARDOP_FRAME_DATA_ACK_MIN;
	if (f.direction == FrameRecord::Sent) {
		if (m_unanswered)               /* It is being sent again. */
			m_there.add(false);
		m_unanswered = data;
		return;
	}
	m_at = now;
	m_sn = f.sn;
	const bool read = f.direction == FrameRecord::Received;
	if (data)
		m_here.add(read);
	if (!read)
		return;
	/* The same answers follow frames that aren't data, and say nothing then. */
	const bool ack = t >= ARDOP_FRAME_DATA_ACK_MIN;
	if (m_unanswered && (ack || t <= ARDOP_FRAME_DATA_NAK_MAX))
		m_there.add(ack);
	m_unanswered = false;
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
	const QString state = m_here.text();
	return state.isEmpty() ? db : tr("%1, %2").arg(db, state);
}

QString SignalReport::reported() const { return m_there.text(); }
