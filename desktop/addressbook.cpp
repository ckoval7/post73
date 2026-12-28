/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "addressbook.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

#include "settings.h"

AddressBook::AddressBook(QWidget *parent) : QDialog(parent)
{
	setWindowTitle(tr("Address book"));
	resize(600, 440);

	m_table = new QTableWidget(0, 2);
	m_table->setHorizontalHeaderLabels({tr("Name"), tr("Callsigns or email addresses")});
	m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
	m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	m_table->verticalHeader()->hide();
	m_table->verticalHeader()->setDefaultSectionSize(34);
	m_table->setShowGrid(false);
	m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_table->setSelectionMode(QAbstractItemView::SingleSelection);
	for (const QJsonValue &v : Files::read(Files::path("contacts.json")).array()) {
		const int r = m_table->rowCount();
		m_table->insertRow(r);
		m_table->setItem(r, 0, new QTableWidgetItem(v.toObject()["name"].toString()));
		m_table->setItem(r, 1, new QTableWidgetItem(v.toObject()["address"].toString()));
	}

	auto *add = new QPushButton(tr("Add"));
	auto *remove = new QPushButton(tr("Remove"));
	auto *write = new QPushButton(tr("New message"));
	auto *close = new QPushButton(tr("Close"));
	auto *row = new QHBoxLayout;
	row->addWidget(add);
	row->addWidget(remove);
	row->addStretch();
	row->addWidget(write);
	row->addWidget(close);
	auto *all = new QVBoxLayout(this);
	all->setContentsMargins(20, 16, 20, 16);
	all->setSpacing(12);
	all->addWidget(m_table);
	auto *hint = new QLabel(tr("To make a group, give one name several addresses with commas between them. "
				   "Then type its name in To."));
	hint->setProperty("role", "caption");
	hint->setWordWrap(true);
	all->addWidget(hint);
	all->addLayout(row);

	auto enable = [this, remove, write] {
		const bool on = m_table->currentRow() >= 0;
		remove->setEnabled(on);
		write->setEnabled(on);
	};
	enable();
	connect(m_table, &QTableWidget::itemSelectionChanged, this, enable);
	connect(add, &QPushButton::clicked, this, [this] {
		const int r = m_table->rowCount();
		m_table->insertRow(r);
		m_table->setItem(r, 0, new QTableWidgetItem);
		m_table->setItem(r, 1, new QTableWidgetItem);
		m_table->setCurrentCell(r, 0);
		m_table->editItem(m_table->item(r, 0));
	});
	connect(remove, &QPushButton::clicked, this, [this, enable] {
		m_table->removeRow(m_table->currentRow());
		enable();
	});
	connect(write, &QPushButton::clicked, this, [this] {
		const QTableWidgetItem *a = m_table->item(m_table->currentRow(), 1);
		const QString address = a ? a->text().trimmed() : QString();
		accept();
		emit writeTo(address);
	});
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	connect(this, &QDialog::finished, this, &AddressBook::save);
}

void AddressBook::save() const
{
	QJsonArray a;
	for (int r = 0; r < m_table->rowCount(); r++) {
		const QString name = m_table->item(r, 0) ? m_table->item(r, 0)->text().trimmed() : QString();
		const QString addr = m_table->item(r, 1) ? m_table->item(r, 1)->text().trimmed() : QString();
		if (!addr.isEmpty())
			a << QJsonObject {{"name", name}, {"address", addr}};
	}
	Files::write(Files::path("contacts.json"), QJsonDocument(a));
}

void AddressBook::add(const QString &name, const QString &address)
{
	QJsonArray a = Files::read(Files::path("contacts.json")).array();
	a << QJsonObject {{"name", name}, {"address", address}};
	Files::write(Files::path("contacts.json"), QJsonDocument(a));
}

bool AddressBook::knows(const QString &address)
{
	for (const QJsonValue &v : Files::read(Files::path("contacts.json")).array())
		if (v.toObject()["address"].toString().compare(address, Qt::CaseInsensitive) == 0)
			return true;
	return false;
}

QStringList AddressBook::addresses(const QString &typed)
{
	static const QRegularExpression named("[^,;<>]*<([^>]*)>"), comma("[,;\\s]+"), sep("[,;]");
	QStringList out;
	auto take = [&out](const QString &list) {
		for (const QString &a : list.split(comma, Qt::SkipEmptyParts))
			if (!out.contains(a, Qt::CaseInsensitive))
				out << a;
	};
	/* In the order they were typed, whichever way each was written. */
	qsizetype at = 0;
	const QJsonArray book = Files::read(Files::path("contacts.json")).array();
	auto takePlain = [&](const QString &s) {
		for (const QString &piece : s.split(sep, Qt::SkipEmptyParts)) {
			const QString name = piece.trimmed();
			if (name.isEmpty())
				continue;
			QString found = name;
			for (const QJsonValue &v : book)
				if (v.toObject()["name"].toString().compare(name, Qt::CaseInsensitive) == 0)
					found = v.toObject()["address"].toString();
			take(found);
		}
	};
	for (auto i = named.globalMatch(typed); i.hasNext();) {
		const auto m = i.next();
		takePlain(typed.mid(at, m.capturedStart() - at));
		take(m.captured(1));
		at = m.capturedEnd();
	}
	takePlain(typed.mid(at));
	return out;
}

QStringList AddressBook::entries()
{
	QStringList out;
	for (const QJsonValue &v : Files::read(Files::path("contacts.json")).array()) {
		const QString n = v.toObject()["name"].toString(), a = v.toObject()["address"].toString();
		out << (n.isEmpty() ? a : QStringLiteral("%1 <%2>").arg(n, a));
	}
	return out;
}

namespace {
/* Where the last address in a field starts. Commas inside < > are a group's. */
qsizetype lastStart(const QString &s)
{
	const qsizetype open = s.lastIndexOf('<');
	if (open > s.lastIndexOf('>'))
		return s.size();              /* Inside a group, where nothing is offered. */
	qsizetype at = std::max(s.lastIndexOf(','), s.lastIndexOf(';')) + 1;
	while (at < s.size() && s[at].isSpace())
		at++;
	return std::max(at, s.lastIndexOf('>') + 1);
}
}

AddressCompleter::AddressCompleter(QObject *parent) : QCompleter(AddressBook::entries(), parent)
{
	setCaseSensitivity(Qt::CaseInsensitive);
	setFilterMode(Qt::MatchContains);
}

QStringList AddressCompleter::splitPath(const QString &path) const
{
	const QString last = path.mid(lastStart(path));
	return {last.isEmpty() ? QStringLiteral("\n") : last};      /* No entry has a line break in it. */
}

QString AddressCompleter::pathFromIndex(const QModelIndex &i) const
{
	const QString typed = completionPrefix();
	return typed.left(lastStart(typed)) + QCompleter::pathFromIndex(i);
}
