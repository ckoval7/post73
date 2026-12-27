#pragma once
#include <QDialog>
#include <QTableWidget>

/** Names and Winlink addresses, kept in contacts.json. */
class AddressBook : public QDialog {
	Q_OBJECT
public:
	explicit AddressBook(QWidget *parent = nullptr);
	/** "Name <CALL>" for each entry, for completion. */
	static QStringList entries();

signals:
	void writeTo(const QString &address);

private:
	void save();
	QTableWidget *m_table;
};
