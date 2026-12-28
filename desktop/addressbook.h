/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QCompleter>
#include <QDialog>
#include <QTableWidget>

/**
 * Names and Winlink addresses, kept in contacts.json. An entry with several
 * addresses is a group.
 */
class AddressBook : public QDialog {
	Q_OBJECT
public:
	explicit AddressBook(QWidget *parent = nullptr);
	/** "Name <CALL>" for each entry, for completion. */
	static QStringList entries();
	/** The addresses in what was typed in To or Cc. "Name <CALL>" gives CALL,
	 *  and the name of an entry gives all of its addresses. */
	static QStringList addresses(const QString &typed);
	static bool knows(const QString &address);
	static void add(const QString &name, const QString &address);

signals:
	void writeTo(const QString &address);

private:
	void save() const;
	QTableWidget *m_table;
};

/** Completes one address at a time in a field that holds several. */
class AddressCompleter : public QCompleter {
	Q_OBJECT
public:
	explicit AddressCompleter(QObject *parent = nullptr);
	QStringList splitPath(const QString &path) const override;
	QString pathFromIndex(const QModelIndex &i) const override;
};
