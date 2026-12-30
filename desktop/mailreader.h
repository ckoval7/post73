/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QLabel>
#include <QTextBrowser>
#include <QWidget>

#include "patclient.h"

/** The message being read, or a line about why there is none. */
class MailReader : public QWidget {
	Q_OBJECT
public:
	MailReader();

	void showMessage(const MailMessage &m, bool draft);
	void clear();
	/** In place of a message. */
	void explain(const QString &text) { m_empty->setText(text); }

	/** The one shown, with its text. */
	const MailMessage &open() const { return m_open; }
	QString heading() const { return m_meta->text(); }
	void copy() { m_text->copy(); }
	void selectAll();

signals:
	void formOpened(const QString &file);
	void attachmentOpened(const QString &file);
	void weatherOpened(const QString &file);

private:
	void showFiles(const QList<Attachment> &files, bool draft);

	QLabel *m_subject = new QLabel;
	QLabel *m_meta = new QLabel;
	QLabel *m_empty = new QLabel;
	QTextBrowser *m_text = new QTextBrowser;
	QWidget *m_files = new QWidget;
	MailMessage m_open;
};
