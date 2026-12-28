/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>

#include "patclient.h"

/** The Winlink forms to choose from, such as ICS-213 and the check-ins. */
class FormsDialog : public QDialog {
	Q_OBJECT
public:
	explicit FormsDialog(PatClient *pat, QWidget *parent = nullptr);
	/** Pat's name for the one chosen. */
	QString chosen() const;

private:
	void load();
	void show(const QJsonObject &tree);
	void filter();
	void download();
	void enable();

	PatClient *m_pat;
	QTreeWidget *m_tree;
	QLineEdit *m_search;
	QLabel *m_note;
	QPushButton *m_open, *m_update;
	bool m_any = false;
};

/** Stays open while a form is being filled in in the browser. */
class FormWait : public QDialog {
	Q_OBJECT
public:
	FormWait(PatClient *pat, const QUrl &url, const QString &key, QWidget *parent = nullptr);
	static QString newKey();

signals:
	/** What the form made of it: addresses, subject and text, and its key. */
	void filled(const MailMessage &m);

private:
	void look();
	PatClient *m_pat;
	QUrl m_url;
	QString m_key;
	QTimer m_timer;
	bool m_done = false;
};

/** "RMS_Express_Form_*.xml" is what a form sends along with the text. */
bool isFormData(const QString &attachment);
