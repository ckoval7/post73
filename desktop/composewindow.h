/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QWidget>

#include "patclient.h"

class ComposeWindow : public QWidget {
	Q_OBJECT
public:
	ComposeWindow(PatClient *pat, const MailMessage &start);
	QString draftId() const { return m_msg.mid; }

signals:
	void draftSaved(const MailMessage &m);
	/** Now in the outbox, so any draft of it can go. */
	void queued(const QString &draftId);

protected:
	void closeEvent(QCloseEvent *e) override;

private:
	MailMessage collect() const;
	void queue();
	void saveDraft();
	void attach();
	void showFiles();

	PatClient *m_pat;
	MailMessage m_msg;
	QByteArray m_saved;
	QLineEdit *m_to, *m_cc, *m_subject;
	QPlainTextEdit *m_body;
	QCheckBox *m_p2p;
	QHBoxLayout *m_files;
	QLabel *m_size;
	QPushButton *m_send;
	bool m_done = false;
};
