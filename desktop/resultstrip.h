/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QLabel>
#include <QToolButton>
#include <QWidget>

/** The strip under the toolbar, which says how internet mail is going and how a session went. */
class ResultStrip : public QWidget {
	Q_OBJECT
public:
	ResultStrip();

	/** Empty hides it. Once it's @p done, the person can close it. */
	void showResult(const QString &text, bool done);

private:
	QLabel *m_text = new QLabel;
	QToolButton *m_close = new QToolButton;
};
