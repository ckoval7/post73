/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QDateTime>
#include <QString>

/**
 * A rough guess at whether a radio path works at a given time.
 *
 * It needs no solar data and no internet: where the sun is over the middle of
 * the path decides how high a frequency the ionosphere bends back (F layer) and
 * how much it absorbs (D layer), with average solar activity and a 100 W station
 * assumed. It is good enough to put gateways in a sensible order. It knows
 * nothing about today's conditions, the antenna, or whether anyone is there.
 */
namespace Propagation {
struct Place {
	double lat = 0, lon = 0;   /**< Degrees. */
	bool valid = false;
};
/** The middle of a square such as FN31 or FN31pr. */
Place fromLocator(const QString &grid);

/** 0 (hopeless) to 1 (likely). */
double chance(const Place &from, double bearing, double km, double khz, const QDateTime &when);

/** "Good", "Fair", "Poor". */
QString words(double chance);
}
