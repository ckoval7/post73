/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QLabel>
#include <QListWidget>
#include <QSortFilterProxyModel>
#include <QTableView>
#include <QTextBrowser>
#include <QWidget>

#include "mailmodel.h"
#include "patclient.h"
#include "settings.h"
#include "station.h"

/** The folders, the messages in one of them, and the message being read. */
class MailView : public QWidget {
	Q_OBJECT
public:
	/* The person's own folders come after these, and all count as Own. */
	enum Folder { Inbox, Outbox, Sent, Drafts, Archive, Deleted, Own };

	MailView(const Settings &s, const Station *station, PatClient *pat, QWidget *parent = nullptr);

	Folder folder() const;
	static QString box(Folder f);
	QString box() const;                    /**< What Pat calls the folder shown. */
	QString boxDir(const QString &box) const;
	void showFolder(int row) { m_folders->setCurrentRow(row); }
	void loadFolders();
	/** The person's own folder on show is now called @p name. */
	void renamed(const QString &name) { m_folders->currentItem()->setText(name); }
	/** The row of the folder at @p at, or -1. */
	int folderAt(const QPoint &at) const { return m_folders->row(m_folders->itemAt(at)); }
	QPoint onScreen(const QPoint &inFolders) const { return m_folders->viewport()->mapToGlobal(inFolders); }

	void refresh();
	void updateCounts();
	int count() const { return m_model->rowCount(); }
	QList<MailMessage> selection() const;
	bool selected(MailMessage *m) const;    /**< Only if it is just one. */
	void clearSelection() { m_table->clearSelection(); }
	void selectAll();
	/** Don't come back to this message after the next refresh. */
	void forget() { m_keep.clear(); }
	void search(const QString &text);

	/** The one in the reading pane, with its text. */
	const MailMessage &open() const { return m_open; }
	QString heading() const { return m_meta->text(); }
	void copy() { m_text->copy(); }
	/** In place of a message. */
	void explain(const QString &text) { m_empty->setText(text); }

signals:
	void changed();                         /**< Another folder, selection or message. */
	void draftOpened(const MailMessage &m);
	void formOpened(const QString &file);
	void attachmentOpened(const QString &file);
	void messageMenu(const QPoint &onScreen);
	void folderMenu(const QPoint &inFolders);
	void outboxCounted(int waiting);

private:
	void buildFolders();
	void buildList();
	QWidget *buildReader();
	void connectParts();
	void loadFolder();
	void showList(const QList<MailMessage> &list);
	void selectionChanged();
	void showMessage(const MailMessage &m);
	void showFiles(const QList<Attachment> &files);
	void clearReader();

	const Settings &m_settings;
	const Station *m_station;
	PatClient *m_pat;
	QListWidget *m_folders;
	MailModel *m_model;
	QSortFilterProxyModel *m_filter;
	QTableView *m_table;
	QLabel *m_subject, *m_meta, *m_empty;
	QTextBrowser *m_text;
	QWidget *m_files;
	QString m_search;
	QString m_keep;             /* Message to stay on across a refresh. */
	MailMessage m_open;
};
