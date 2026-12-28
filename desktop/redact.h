/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QUrl>

/**
 * A log line without passwords, so that it can be shown to others. Besides the
 * passwords themselves, that is Pat's answer to Winlink's login challenge: together
 * with the challenge, it lets a password be guessed offline.
 */
inline QString redacted(QString line, const QStringList &passwords)
{
	static const QString stars = QStringLiteral("********");
	for (const QString &p : passwords) {
		if (p.isEmpty())
			continue;
		line.replace(p, stars, Qt::CaseInsensitive);
		line.replace(QString::fromLatin1(QUrl::toPercentEncoding(p)), stars, Qt::CaseInsensitive);
	}
	static const QRegularExpression answer(QStringLiteral(";PR:\\s*\\S+"));
	line.replace(answer, ";PR: " + stars);
	/* ";FW: N0CALL OTHER|12345678" does the same for a second address. */
	static const QRegularExpression more(QStringLiteral("\\|\\d{4,}\\b"));
	if (line.contains(QLatin1String(";FW:")))
		line.replace(more, "|" + stars);
	return line;
}
