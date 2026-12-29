/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "mailmodel.h"

#include <QFont>
#include <QLocale>

#include "gateways.h"

QString sizeText(qint64 bytes)
{
	if (bytes < 0)
		return {};
	return QLocale().toString(std::max(bytes / 1024.0, 0.1), 'f', 1) + " KB";
}

void MailModel::set(const QList<MailMessage> &m, bool outgoing, const QString &me)
{
	beginResetModel();
	m_list = m;
	m_outgoing = outgoing;
	m_me = me;
	endResetModel();
}

int MailModel::find(const QString &mid) const
{
	for (int i = 0; i < m_list.size(); i++)
		if (m_list[i].mid == mid)
			return i;
	return -1;
}

void MailModel::markRead(int row, bool read)
{
	m_list[row].unread = !read;
	emit dataChanged(index(row, 0), index(row, Columns - 1));
}

QVariant MailModel::data(const QModelIndex &i, int role) const
{
	const MailMessage &m = m_list[i.row()];
	QString who = m.from;
	if (m_outgoing)
		who = m.to.join(", ");
	else if (m.from.compare(m_me, Qt::CaseInsensitive) == 0)
		who = tr("To %1").arg(m.to.join(", "));
	switch (role) {
	case Qt::DisplayRole:
	case Qt::ToolTipRole:
		switch (i.column()) {
		case Who: return who.isEmpty() ? tr("(nobody yet)") : who;
		case Subject: return m.subject.isEmpty() ? tr("(no subject)") : m.subject;
		case When: return whenText(m.date);
		case Size: return sizeText(m.size);
		default: break;
		}
		break;
	case Qt::FontRole:
		if (m.unread) {
			QFont f;
			f.setBold(true);
			return f;
		}
		break;
	case Qt::TextAlignmentRole:
		if (i.column() == Size)
			return int(Qt::AlignRight | Qt::AlignVCenter);
		break;
	case SortRole:
		switch (i.column()) {
		case Who: return who.toUpper();
		case Subject: return m.subject.toUpper();
		case When: return m.date;
		case Size: return m.size;
		default: break;
		}
		break;
	case SearchRole:
		return QString(m.from + ' ' + m.to.join(' ') + ' ' + m.cc.join(' ') + ' ' + m.subject);
	}
	return {};
}

QVariant MailModel::headerData(int s, Qt::Orientation o, int role) const
{
	if (o != Qt::Horizontal)
		return {};
	if (role == Qt::TextAlignmentRole)
		return int((s == Size ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
	if (role != Qt::DisplayRole)
		return {};
	switch (s) {
	case Who: return m_outgoing ? tr("To") : tr("From");
	case Subject: return tr("Subject");
	case When: return m_outgoing ? tr("Date") : tr("Received");
	default: return tr("Size");
	}
}
