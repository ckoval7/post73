/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QLabel>
#include <QTimer>
#include <QWidget>

#include "gatewaymap.h"
#include "gateways.h"
#include "patclient.h"
#include "settings.h"

/**
 * The gateway map in a window of its own, which can stay open next to everything
 * else. It shows each call as it happens and how it went. It keeps track while it is
 * closed too, so opening it halfway through shows what led up to now.
 */
class MapWindow : public QWidget {
	Q_OBJECT
public:
	enum class Phase {
		Idle,
		Next,        /**< Tuning, and listening before the call. */
		Waiting,     /**< For a clear channel. */
		Calling,
		Connected,
		Ending,
	};
	enum class Result { Connected, NoAnswer, Busy, Failed, Stopped };

	MapWindow(PatClient *pat, const GatewayLog *log);
	void useSettings(const Settings &s);
	/** Where the radio is, or 0 when that isn't known. The map follows its band,
	 *  and stays on the last one when the radio is lost. */
	void setFrequency(quint64 hz);
	/** @p with is who the session is with, and @p text says so. */
	void setSession(Phase phase, const Gateway &with, const QString &text);
	/** The call or session with @p g is over. */
	void finished(const Gateway &g, Result result);
	/** Get the list of gateways again, if the window is open. */
	void reload();
	void open();
	void restore();            /**< Open it if it was open when Post73 last closed. */
	void quit();

protected:
	void showEvent(QShowEvent *e) override;
	void closeEvent(QCloseEvent *e) override;

private:
	struct Call {
		Gateway gateway;
		Result result;
		QDateTime at;
	};
	void showStations();
	void showCalls();
	void nameRadioBand();
	void listBands();          /**< Those of the modem. */
	void remember() const;
	QPointF position(const Gateway &g, bool *known) const;
	QString summary() const;

	PatClient *m_pat;
	const GatewayLog *m_log;
	Settings m_settings;
	bool m_haveSettings = false;
	QList<Gateway> m_list;
	QString m_radioBand;       /* Empty before it's known, and outside the ham bands. */
	quint64 m_request = 0;

	Phase m_phase = Phase::Idle;
	Gateway m_with;
	QString m_text;
	QList<Call> m_calls;       /* In this run, oldest first. */

	GatewayMap *m_map;
	QLabel *m_status, *m_detail;
	QComboBox *m_band, *m_within;
	QCheckBox *m_top;
	QTimer m_age;
};
