/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QDateTimeEdit>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>

#include "patclient.h"
#include "settings.h"

/** A list of the messages sent and received in a period, laid out like form ICS-309. */
class LogDialog : public QDialog {
	Q_OBJECT
public:
	/** @p messages are those that went through, sent and received. */
	LogDialog(const Settings &s, const QList<MailMessage> &messages, QWidget *parent = nullptr);

private:
	QList<MailMessage> chosen() const;
	QString html() const;
	QByteArray csv() const;
	void count();
	void save();
	Settings m_settings;
	QList<MailMessage> m_all;
	QDateTimeEdit *m_from, *m_to;
	QLineEdit *m_task, *m_number, *m_operator;
	QLabel *m_count;
};
