/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTabWidget>

#include "patclient.h"
#include "settings.h"

/**
 * Asks for weather maps (GRIB files, from Saildocs) and for Winlink's bulletins.
 * Each request is an ordinary message. The answer is mail, a session or two later.
 */
class RequestDialog : public QDialog {
	Q_OBJECT
public:
	explicit RequestDialog(const Settings &s, QWidget *parent = nullptr);
	/** The message that asks for what was chosen. */
	MailMessage message() const;

	/** Saildocs' request for @p degrees each way of a place. */
	static QString gribRequest(double lat, double lon, int degrees, const QString &spacing,
				   int days, const QStringList &what);

private:
	void enable();
	void addBulletin(const QString &name, const QString &about, bool on);
	QTabWidget *m_tabs;
	QLineEdit *m_grid, *m_name;
	QComboBox *m_area, *m_spacing, *m_days;
	QList<QCheckBox *> m_what;
	QTableWidget *m_bulletins;
	QPushButton *m_ok;
};

/** Reports the station's position to Winlink. */
class PositionDialog : public QDialog {
	Q_OBJECT
public:
	explicit PositionDialog(const Settings &s, QWidget *parent = nullptr);
	double lat() const { return m_place.lat; }
	double lon() const { return m_place.lon; }
	QString comment() const { return m_comment->text().trimmed(); }

private:
	void read();
	QLineEdit *m_where, *m_comment;
	QLabel *m_shown;
	QPushButton *m_ok;
	struct { double lat = 0, lon = 0; } m_place;
};

/** Reads "CN87uo" or "47.61, -122.33". */
bool parsePlace(const QString &text, double *lat, double *lon);
