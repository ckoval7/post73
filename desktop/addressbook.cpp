#include "addressbook.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QPushButton>
#include <QVBoxLayout>

#include "settings.h"

AddressBook::AddressBook(QWidget *parent) : QDialog(parent)
{
	setWindowTitle(tr("Address book"));
	resize(520, 400);

	m_table = new QTableWidget(0, 2);
	m_table->setHorizontalHeaderLabels({tr("Name"), tr("Callsign or email address")});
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
	all->addLayout(row);

	auto enable = [=, this] {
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

void AddressBook::save()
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

QStringList AddressBook::entries()
{
	QStringList out;
	for (const QJsonValue &v : Files::read(Files::path("contacts.json")).array()) {
		const QString n = v.toObject()["name"].toString(), a = v.toObject()["address"].toString();
		out << (n.isEmpty() ? a : QStringLiteral("%1 <%2>").arg(n, a));
	}
	return out;
}
