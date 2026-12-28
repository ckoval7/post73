/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QString>

#include "settings.h"

struct Gateway {
	QString call;
	QString grid;              /**< Only in the list from Pat. */
	QString modem = QStringLiteral("ardop");   /**< Settings::modemKey() to call it with. */
	double dialKhz = 0;
	int bandwidth = 500;
	double km = -1;            /**< -1 if unknown. */
	double bearing = 0;
	quint32 hours = kAlways;   /**< One bit for each UTC hour it is on the air. */
	static constexpr quint32 kAlways = 0xffffff;

	bool ardop() const { return modem == QLatin1String("ardop"); }
	QString key() const
	{
		return QStringLiteral("%1@%2").arg(call).arg(dialKhz, 0, 'f', 3)
		       + (ardop() ? QString() : '/' + modem);
	}
	/** The form Pat dials. @p calls is how often to call, 0 for the usual. */
	QString url(int calls = 0) const;
	QString frequency() const; /**< As a radio shows it: 7.103.500 */
	QString label() const;
	QString band() const;
	QString direction() const;
	bool openAt(const QDateTime &t) const { return hours >> t.toUTC().time().hour() & 1; }
	QString hoursText() const; /**< In local time: "All day", "18:00 to 08:00". */
	QJsonObject toJson() const;
	static Gateway fromJson(const QJsonObject &o);
	/** Pat's answer to a request for its list for @p modem, with the hours it leaves out. */
	static QList<Gateway> listFromPat(const QByteArray &json, const QString &modem);
};

class GatewayLog;

/** How likely the path to @p g is to work at @p now, from 0 to 1. */
double chanceOf(const Gateway &g, const Settings &s, const QDateTime &now);

/**
 * Who to call when nobody answers: gateways that are on the air at @p now, no
 * farther than the settings say, on @p first's band and, if the settings allow
 * it, on other bands.
 *
 * Favorites come first. Then everything on @p first's band, then one band at a
 * time, the most promising first. Within a band the best chance goes first:
 * the predicted path, raised for a gateway that has answered before and lowered
 * for one that lately has not, or that is already on the list with another
 * frequency.
 */
QList<Gateway> gatewaysToTry(const QList<Gateway> &all, const Gateway &first, const Settings &s,
			     const GatewayLog &log, const QDateTime &now, int *closed);

QString frequencyText(quint64 hz);
/** "Today 19:42", "Yesterday 21:17", "Dec 23, 14:30". */
QString whenText(const QDateTime &t, bool withTime = true);

/** Gateways used lately, and how each one's last call went. */
class GatewayLog {
public:
	GatewayLog();
	void use(const Gateway &g);
	void record(const Gateway &g, bool answered);
	/** Above 1 if it has answered before, below 1 if it lately did not. */
	double weight(const Gateway &g) const;
	QString lastTry(const Gateway &g) const;
	QString history(const Gateway &g) const;   /**< "Answered 3 times, last on Dec 23." */

	/** A favorite is a station, on whichever frequency. */
	bool isFavorite(const Gateway &g) const;
	void setFavorite(const Gateway &g, bool on);
	/** Recent ones for @p modem, then favorites not among them. */
	QList<Gateway> choices(const QString &modem) const;
	void connectedNow();                       /**< Not by way of a gateway. */
	QDateTime lastConnected() const { return m_lastConnected; }

private:
	void save() const;
	QList<Gateway> m_recent, m_favorites;
	QJsonObject m_tries;
	QDateTime m_lastConnected;
};
