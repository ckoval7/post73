#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableView>

#include "gateways.h"
#include "patclient.h"
#include "settings.h"

class GatewayModel;
class GatewayFilter;

class GatewayDialog : public QDialog {
	Q_OBJECT
public:
	GatewayDialog(PatClient *pat, GatewayLog *log, const Settings &s,
		      const QString &band, QWidget *parent = nullptr);
	bool chosen(Gateway *g) const;
	/** Whether it can call now, and if not, why. May change while it is open. */
	void setRadio(bool canConnect, const QString &why);

signals:
	void tryAgain();
	void settingsWanted();

private:
	void load(bool download);
	void selectionChanged();
	void toggleFavorite();

	PatClient *m_pat;
	QString m_modem;
	GatewayLog *m_log;
	bool m_canConnect = false;
	QString m_here;            /* The band the radio is on; empty once used. */
	GatewayModel *m_model;
	GatewayFilter *m_filter;
	QTableView *m_table;
	QComboBox *m_band, *m_within;
	QPushButton *m_update, *m_favorite, *m_ok;
	QCheckBox *m_onlyFavorites;
	QLineEdit *m_search;
	QWidget *m_warning;
	QLabel *m_why;
	QLabel *m_note;
};

/** For a station that is not in the list. */
class EnterGatewayDialog : public QDialog {
	Q_OBJECT
public:
	explicit EnterGatewayDialog(const QString &modem, quint64 dialHz, QWidget *parent = nullptr);
	Gateway gateway() const { return m_g; }

private:
	Gateway m_g;
};
