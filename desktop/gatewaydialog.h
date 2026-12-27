#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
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
	GatewayDialog(PatClient *pat, GatewayLog *log, const Settings &s, bool canConnect,
		      const QString &band, QWidget *parent = nullptr);
	bool chosen(Gateway *g) const;

private:
	void load(bool download);
	void selectionChanged();
	void toggleFavorite();

	PatClient *m_pat;
	QString m_modem;
	GatewayLog *m_log;
	bool m_canConnect;
	QString m_here;            /* The band the radio is on; empty once used. */
	GatewayModel *m_model;
	GatewayFilter *m_filter;
	QTableView *m_table;
	QComboBox *m_band, *m_within;
	QPushButton *m_update, *m_favorite, *m_ok;
	QCheckBox *m_onlyFavorites;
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
