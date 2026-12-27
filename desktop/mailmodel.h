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
	void set(const QList<MailMessage> &m, bool outgoing);
	const MailMessage &at(int row) const { return m_list[row]; }
	int find(const QString &mid) const;
	void markRead(int row, bool read);

	int rowCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : int(m_list.size()); }
	int columnCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : Columns; }
	QVariant data(const QModelIndex &i, int role) const override;
	QVariant headerData(int s, Qt::Orientation o, int role) const override;

private:
	QList<MailMessage> m_list;
	bool m_outgoing = false;
};

QString sizeText(qint64 bytes);
