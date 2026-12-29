/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QLabel>
#include <QStatusBar>

#include "telemetryclient.h"

/** What the status bar says: the radio, the channel, the session and the last one. */
class StationStatus : public QObject {
	Q_OBJECT
public:
	explicit StationStatus(QStatusBar *bar);

	void setRadio(bool up, const QString &text);
	void setChannel(const LinkStatus &s);
	void setSession(const QString &text) { m_session->setText(text); }
	void setLast(const QString &text) { m_last->setText(text); }

private:
	QLabel *m_dot, *m_radio, *m_channel, *m_session, *m_last;
};
