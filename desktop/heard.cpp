/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "heard.h"

#include <algorithm>

extern "C" {
#include "codec/frame.h"
}

namespace {
constexpr int kLiveS = 30;          /* Even an idle link sends every few seconds. */
constexpr int kNameS = 60;          /* An ID this soon after a contact belongs to it. */
constexpr int kKeepS = 30 * 60;
constexpr int kMost = 20;
}

int Heard::find(const HeardFrame &f, const QDateTime &now) const
{
	for (int i = 0; i < m_list.size(); i++) {
		const Contact &c = m_list[i];
		const qint64 age = c.last.secsTo(now);
		if (f.frameType == ARDOP_FT_ID) {
			if (c.from == f.from || c.to == f.from
			    || (c.frames > 1 && (c.from.isEmpty() || c.to.isEmpty()) && age <= kNameS))
				return i;
		} else if (!f.from.isEmpty()) {
			if (c.from == f.from && c.to == f.to)
				return i;
		} else if (c.session == f.session && !(c.ended && age > kLiveS)) {
			return i;
		}
	}
	return -1;
}

void Heard::add(const HeardFrame &f, const QDateTime &now)
{
	m_list.removeIf([&now](const Contact &c) { return c.last.secsTo(now) > kKeepS; });

	const bool isId = f.frameType == ARDOP_FT_ID;
	const int at = find(f, now);
	Contact c = at < 0 ? Contact() : m_list.takeAt(at);
	c.last = now;
	if (isId) {
		if (c.from.isEmpty())
			c.from = f.from;
		else if (c.from != f.from && c.to.isEmpty() && c.frames > 1)
			c.to = f.from;
	} else if (!f.from.isEmpty()) {
		c.from = f.from;
		c.to = f.to;
		c.session = f.session;
		c.frames = 0;
		c.ended = false;
	} else {
		c.session = f.session;
		c.frames++;
		c.ended = f.frameType == ARDOP_FT_DISC || f.frameType == ARDOP_FT_END
			  || f.frameType == ARDOP_FT_CON_REJ_BUSY || f.frameType == ARDOP_FT_CON_REJ_BW;
	}
	m_list.prepend(c);
	while (m_list.size() > kMost)
		m_list.removeLast();
}

/* One stray frame with an unknown number may just be misread. */
bool Heard::shown(const Contact &c, const QDateTime &now)
{
	return c.last.secsTo(now) <= kKeepS && (!c.from.isEmpty() || c.frames > 1);
}

QString Heard::past(const Contact &c)
{
	if (c.from.isEmpty())
		return tr("two stations, no callsigns heard");
	if (c.to.isEmpty())
		return c.from;
	return (c.frames ? tr("%1 with %2") : tr("%1 calling %2")).arg(c.from, c.to);
}

QString Heard::text(const QDateTime &now, const QString &me) const
{
	const auto it = std::find_if(m_list.begin(), m_list.end(),
				     [&now](const Contact &c) { return shown(c, now); });
	if (it == m_list.end())
		return {};
	const Contact &c = *it;
	const bool live = !c.ended && c.last.secsTo(now) <= kLiveS;
	if (!live || (c.frames == 0 && c.to.isEmpty()))
		return tr("Heard at %1: %2").arg(c.last.toString("HH:mm"), past(c));
	if (c.frames == 0)
		return c.to == me ? tr("%1 is calling you").arg(c.from) : tr("%1 is calling %2").arg(c.from, c.to);
	if (c.from.isEmpty())
		return tr("Two stations are in contact");
	return c.to.isEmpty() ? tr("%1 is in contact").arg(c.from)
			      : tr("%1 and %2 are in contact").arg(c.from, c.to);
}

QString Heard::history(const QDateTime &now) const
{
	QStringList lines;
	for (const Contact &c : m_list)
		if (shown(c, now) && lines.size() < 10)
			lines << c.last.toString("HH:mm") + "  " + past(c);
	return lines.join('\n');
}
