/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QComboBox>
#include <QList>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>
#include <QWidget>

#include "gateways.h"
#include "waterfall.h"

class QStackedLayout;

/** The strip along the bottom: what the radio hears, and who to call. The
 *  waterfall and the words read from afar grow with its height. */
class RadioPanel : public QWidget {
	Q_OBJECT
public:
	enum class Session { None, Calling, Connected, Ending };

	/** A call or a session, shown where the gateway is otherwise chosen. */
	struct Activity {
		enum Step { Tried, Now, Ahead };
		QString headline, detail, footnote, tip;
		QList<Step> steps;       /**< One for each gateway, if more than one may be called. */
		bool connected = false;
	};

	explicit RadioPanel(QWidget *parent = nullptr);

	Waterfall *waterfall() const { return m_waterfall; }
	/** The menu to switch modems with, and what it says: the one in use. */
	void setModemMenu(QMenu *m) { m_modem->setMenu(m); }
	void setRadio(const QString &modem, const QString &radio);
	void setFrequency(quint64 hz);
	void setLevel(float rms, float peak);
	void setPacketLevel(int level);    /**< As Dire Wolf gives it, once for each packet. */
	void clearLevel();
	QString levelText() const { return m_levelText->text(); }
	void setGateways(const GatewayLog &log, const QString &modem);
	bool currentGateway(Gateway *g) const;
	void setHeadersFirst(bool on);
	void setSession(Session s, bool canConnect, bool internet = false);
	/** @p shown while there are gateways to go on to, and @p on while one can be skipped. */
	void setSkip(bool shown, bool on);
	/** Empty where not known. @p talking when they are about a station in contact with this one. */
	void setSignals(const QString &received, const QString &reported, bool talking);
	/** With no headline, the choice of gateway comes back. */
	void setActivity(const Activity &a);
	void setNote(const QString &text, const QString &tip = {});

signals:
	void connectPressed();
	void stopPressed();
	void findPressed();
	void skipPressed();
	void headersFirstChanged(bool on);

protected:
	void resizeEvent(QResizeEvent *e) override;
	void showEvent(QShowEvent *e) override;

private:
	void fit();
	Waterfall *m_waterfall;
	QLabel *m_freq, *m_radio, *m_levelText, *m_note, *m_received, *m_reported, *m_receivedName, *m_reportedName;
	QWidget *m_bar, *m_card, *m_steps;
	QStackedLayout *m_top;
	QLabel *m_headline, *m_detail, *m_footnote;
	Activity m_activity;
	int m_leastHeight = 0;      /* Before anything has grown. */
	double m_scale = 0;
	QComboBox *m_gateway, *m_what;
	QToolButton *m_modem;
	QPushButton *m_connect, *m_find, *m_skip;
	QList<Gateway> m_gateways;
	Session m_session = Session::None;
	QColor m_barColour;
	float m_shown = -90;
	qint64 m_lastText = 0;
};
