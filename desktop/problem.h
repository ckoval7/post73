/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QMessageBox>

/** Says what went wrong in @p what, with the program's own words for it below. */
inline void showProblem(QWidget *window, const QString &what, const QByteArray &why)
{
	QMessageBox b(QMessageBox::Warning, window->windowTitle(), what, QMessageBox::Ok, window);
	b.setTextFormat(Qt::PlainText);          /* A name in it may come from a stranger. */
	b.setInformativeText(QString::fromUtf8(why));
	b.exec();
}
