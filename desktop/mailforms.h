/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QObject>

#include "mailview.h"

/** Winlink forms, and the messages the app writes by itself: requests and position reports. */
class MailForms : public QObject {
	Q_OBJECT
public:
	MailForms(const Settings &s, PatClient *pat, MailView *view, QWidget *window);

	void newForm();
	/** Answers the open message with the reply form of its form @p file, if there is one
	 *  and it is wanted, and otherwise with @p m. */
	void reply(const MailMessage &m, const QString &file);
	void view(const QString &file);
	void request();
	void sendPosition();
	void deletePosition();

signals:
	void write(const MailMessage &m);
	void said(const QString &news);

private:
	void waitFor(const QUrl &url, const QString &key, const MailMessage &answered);
	/** For Pat to answer once the message is in the outbox. */
	PatClient::Reply queued(const QString &problem);

	const Settings &m_settings;
	PatClient *m_pat;
	MailView *m_view;
	QWidget *m_window;
};
