/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QGridLayout>
#include <QLabel>
#include <QList>

/**
 * Labels beside fields, in rows that can be hidden.
 *
 * QFormLayout can hide rows too, but in Qt 6.4 it writes past the end of its own
 * list when some are hidden and a visible one holds wrapped text. The app then
 * crashes later, somewhere else. So do not call QFormLayout::setRowVisible().
 * A grid leaves out rows with nothing visible in them, spacing included.
 */
class FormLayout : public QGridLayout {
public:
	explicit FormLayout(QWidget *parent = nullptr) : QGridLayout(parent) { setColumnStretch(1, 1); }

	void addRow(QWidget *whole)
	{
		addWidget(whole, int(m_rows.size()), 0, 1, 2);
		m_rows << Row {nullptr, whole};
	}
	void addRow(QLabel *label, QWidget *field)
	{
		const int row = int(m_rows.size());
		addWidget(label, row, 0, Qt::AlignLeft | Qt::AlignVCenter);
		addWidget(field, row, 1);
		m_rows << Row {label, field};
	}
	void addRow(const QString &text, QWidget *field)
	{
		auto *label = new QLabel(text);
		label->setBuddy(field);
		addRow(label, field);
	}

	int rows() const { return int(m_rows.size()); }
	void setRowVisible(int row, bool on)
	{
		if (m_rows[row].label)
			m_rows[row].label->setVisible(on);
		m_rows[row].field->setVisible(on);
	}
	void setRowVisible(QWidget *field, bool on)
	{
		for (int i = 0; i < rows(); i++)
			if (m_rows[i].field == field)
				setRowVisible(i, on);
	}
	/** Whether it would show, if the window did. */
	bool isRowVisible(QWidget *field) const { return !field->isHidden(); }

private:
	struct Row {
		QLabel *label;
		QWidget *field;
	};
	QList<Row> m_rows;
};
