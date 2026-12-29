/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QCheckBox>
#include <QDateTime>
#include <QLineEdit>
#include <QList>
#include <QPlainTextEdit>
#include <QWidget>

/**
 * What the modem, Pat and the app are doing, as it happens. It collects from the
 * start of the app, also while closed, so that opening it shows what led up to now.
 */
class LiveLog : public QWidget {
	Q_OBJECT
public:
	LiveLog();

	/** Show it, in front of the others. */
	void open();
	/** @p source is "Modem", "Pat", "App" or another program's name. No secrets in @p text. */
	void add(const QString &source, const QString &text);
	/** The lines shown, for a file or the clipboard. */
	QString text() const;

protected:
	void showEvent(QShowEvent *e) override;
	void hideEvent(QHideEvent *e) override;

private:
	struct Line {
		QDateTime at;
		QString source, text;
	};
	static QString plain(const Line &l);
	bool shown(const Line &l) const;
	void append(const Line &l);
	void rebuild();
	void save();

	QList<Line> m_lines;
	QPlainTextEdit *m_view;
	QCheckBox *m_modem, *m_pat, *m_app, *m_follow;
	QLineEdit *m_find;
};
