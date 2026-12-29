/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QCoreApplication>

#include "session.h"

/** What the status bar and the panel say of a session. */
struct SessionWords {
	Q_DECLARE_TR_FUNCTIONS(SessionWords)
public:
	QString session, note;
	RadioPanel::Activity card;

	/** @p outbox is how many messages wait there, and @p callsign this station's. */
	static SessionWords of(const SessionState &s, int outbox, const QString &callsign);

private:
	static SessionWords idle(const SessionState &s, int outbox, const QString &callsign);
	static SessionWords calling(const SessionState &s);
	static SessionWords connected(const SessionState &s);
	static SessionWords ending(const SessionState &s);
	/** How far down the list of gateways it is, and who didn't answer. */
	static RadioPanel::Activity activity(const SessionState &s, const QString &detail);
};
