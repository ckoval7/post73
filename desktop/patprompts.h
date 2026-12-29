/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include "patclient.h"
#include "promptdialog.h"

/** The questions Pat asks during a call, one at a time. */
class PatPrompts : public QObject {
	Q_OBJECT
public:
	PatPrompts(PatClient *pat, QWidget *window);

	/** Shows @p p, unless it is about a busy channel. Then it waits, and with
	 *  @p skipBusy gives up on the call after a while. */
	void ask(const QJsonObject &p, const QString &callsign, const QString &caller, bool skipBusy);
	/** Tells Pat to give up the call it asks about. */
	void abort();
	/** The same, and the question goes away now. */
	void drop();
	void stopTimer() { m_busyWait.stop(); }

signals:
	void waiting(bool on);
	void changed();
	void stayedBusy();
	void declined();

private:
	void setId(const QString &id);
	void gone(const QString &id);

	PatClient *m_pat;
	QWidget *m_window;
	QString m_id;
	QPointer<PromptDialog> m_dialog;
	QTimer m_busyWait;
};
