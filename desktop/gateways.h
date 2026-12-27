#pragma once
#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QString>

struct Gateway {
	QString call;
	QString modem = QStringLiteral("ardop");   /**< Settings::modemKey() to call it with. */
	double dialKhz = 0;
	int bandwidth = 500;
	double km = -1;            /**< -1 if unknown. */
	double bearing = 0;

	bool ardop() const { return modem == QLatin1String("ardop"); }
	QString key() const
	{
		return QStringLiteral("%1@%2").arg(call).arg(dialKhz, 0, 'f', 3)
		       + (ardop() ? QString() : '/' + modem);
	}
	QString url() const;       /**< The form Pat dials. */
	QString frequency() const; /**< As a radio shows it: 7.103.500 */
	QString label() const;
	QString band() const;
	QString direction() const;
	QJsonObject toJson() const;
	static Gateway fromJson(const QJsonObject &o);
	static Gateway fromPat(const QJsonObject &o, const QString &modem);
};

QString frequencyText(quint64 hz);
/** "Today 19:42", "Yesterday 21:17", "Dec 23, 14:30". */
QString whenText(const QDateTime &t, bool withTime = true);

/** Gateways used lately, and how each one's last call went. */
class GatewayLog {
public:
	GatewayLog();
	QList<Gateway> recent(const QString &modem) const;
	void use(const Gateway &g);
	void record(const Gateway &g, bool answered);
	QString lastTry(const Gateway &g) const;
	QDateTime lastConnected() const { return m_lastConnected; }

private:
	void save() const;
	QList<Gateway> m_recent;
	QJsonObject m_tries;
	QDateTime m_lastConnected;
};
