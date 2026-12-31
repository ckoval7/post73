/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QMenu>
#include <QObject>

#include "mailforms.h"
#include "mailview.h"

/** What can be done with the messages and folders in a MailView. */
class MailActions : public QObject {
	Q_OBJECT
public:
	MailActions(const Settings &s, PatClient *pat, MailView *view, MailForms *forms, QWidget *window);

	/* Writing. */
	void compose(const MailMessage &m);
	void reply(bool all);
	void forward();
	void editAsNew();

	/* What is selected, or open. */
	void removeSelected();
	void moveSelected(const QString &to);
	void fillMoveMenu(QMenu *menu);
	void markUnread();
	void saveMessage();
	void printMessage();
	void saveAttachment(const QString &name);
	void showWeather(const QString &name);
	void addSender();

	QString newFolder();
	void messageLog();
	void openAddressBook();

private:
	void composeWith(const MailMessage &m);
	void storeDrafts(const QList<MailMessage> &l);
	/** One after another, then shows what is left. */
	template <typename What>
	void forEach(const QList<MailMessage> &l, const QString &problem, What what);
	void folderMenu(int row, const QPoint &at);
	void renameFolder();
	void removeFolder();
	void emptyDeleted();
	void failed(const QString &what, const QByteArray &why = {});

	const Settings &m_settings;
	PatClient *m_pat;
	MailView *m_view;
	MailForms *m_forms;
	QWidget *m_window;
};
