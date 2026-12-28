/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QDateTime>
#include <QList>
#include <QString>

/** Reads "47.61", "-122.33", "47 36.6 N" or "47-36.6N". The letter has to suit the axis. */
bool parseCoordinate(const QString &text, bool latitude, double *value);
/** Reads "CN87uo", "47.61, -122.33" or "47 36.6 N, 122 19.8 W". */
bool parsePlace(const QString &text, double *lat, double *lon);

/** Rounded to what a report holds, a ten-thousandth of a minute, so that what is
 *  shown is what Pat writes. */
double reportable(double degrees);
/** "47° 36.6000' N" */
QString coordinateText(double value, bool latitude);

/** A position report among the sent mail, or one that asks to delete another. */
struct PositionReport {
	enum State { Waiting, Sent, DeleteWaiting, DeleteSent };
	QString mid;
	QDateTime when;            /**< UTC, to the minute. Winlink knows the report by it. */
	double lat = 0, lon = 0;
	QString comment;
	State state = Sent;

	bool deletes() const { return comment.compare("DELETE", Qt::CaseInsensitive) == 0; }
	/** @p file is a message as Pat stores it. False if it is anything else. */
	static bool parse(const QByteArray &file, PositionReport *r);
	/** The reports in the outbox and in the directories of sent mail, newest first.
	 *  One that asks for a deletion shows only in the state of the one it deletes. */
	static QList<PositionReport> find(const QString &outbox, const QStringList &sent);
};
