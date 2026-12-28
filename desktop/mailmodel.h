/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QAbstractTableModel>
#include <QSortFilterProxyModel>

#include "patclient.h"

class MailModel : public QAbstractTableModel {
	Q_OBJECT
public:
	enum Column { Who, Subject, When, Size, Columns };
	enum { SortRole = Qt::UserRole, SearchRole };

	using QAbstractTableModel::QAbstractTableModel;
	/** @p me is whose mail it is. Where sent and received are mixed, what they
	 *  sent shows whom it went to. */
	void set(const QList<MailMessage> &m, bool outgoing, const QString &me);
	const MailMessage &at(int row) const { return m_list[row]; }
	int find(const QString &mid) const;
	void markRead(int row, bool read);

	int rowCount(const QModelIndex &p = QModelIndex()) const override { return p.isValid() ? 0 : int(m_list.size()); }
	int columnCount(const QModelIndex &p = QModelIndex()) const override { return p.isValid() ? 0 : Columns; }
	QVariant data(const QModelIndex &i, int role) const override;
	QVariant headerData(int s, Qt::Orientation o, int role) const override;

private:
	QList<MailMessage> m_list;
	bool m_outgoing = false;
	QString m_me;
};

QString sizeText(qint64 bytes);
