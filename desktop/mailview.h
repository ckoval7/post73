/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QListWidget>
#include <QSortFilterProxyModel>
#include <QTableView>
#include <QWidget>

#include "mailmodel.h"
#include "mailreader.h"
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
	QString box() const;                    /**< What Pat calls the folder shown. */
	QString boxDir(const QString &box) const;
	void showFolder(int row) { m_folders->setCurrentRow(row); }
	void loadFolders();
	/** The person's own folder on show is now called @p name. */
	void renamed(const QString &name) { m_folders->currentItem()->setText(name); }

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

	MailReader *reader() const { return m_reader; }

signals:
	void changed();                         /**< Another folder, selection or message. */
	void draftOpened(const MailMessage &m);
	void messageMenu(const QPoint &onScreen);
	void folderMenu(int row, const QPoint &onScreen);   /**< -1 if it is below the last. */
	void outboxCounted(int waiting);

private:
	void buildFolders();
	void buildList();
	void connectParts();
	void loadFolder();
	void showList(const QList<MailMessage> &list);
	void selectionChanged();
	void clearReader();

	const Settings &m_settings;
	const Station *m_station;
	PatClient *m_pat;
	QListWidget *m_folders;
	MailModel *m_model;
	QSortFilterProxyModel *m_filter;
	QTableView *m_table;
	MailReader *m_reader = new MailReader;
	QString m_search;
	QString m_keep;             /* Message to stay on across a refresh. */
};
