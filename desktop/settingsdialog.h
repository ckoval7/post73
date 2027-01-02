/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProcess>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTabWidget>

#include "formlayout.h"
#include "settings.h"

/**
 * All settings at once, or, for a first run, the same ones as a guided setup:
 * who you are, which radio, and then a look at whether the radio answers.
 */
class SettingsDialog : public QDialog {
	Q_OBJECT
public:
	SettingsDialog(const Settings &s, bool hasPassword, bool guided, QWidget *parent = nullptr);
	Settings settings() const;
	/** Empty unless a new one was typed. */
	QString newPassword() const { return m_password->text(); }

	/** Opens on the modems. */
	void showModems() { m_tabs->setCurrentWidget(m_modemPage); }

	/** What the radio is doing, for the last step of the guided setup. */
	void showModem(bool up, const QString &problem);
	void showFrequency(quint64 hz);
	void showLevel(const QString &words);

signals:
	void tryRadio();                     /**< Start with settings() now. */

private:
	enum Step { Everything, You, Radio, Check };
	/* Where a modem is, in Settings. */
	struct Address {
		QWidget *box;
		QLineEdit *host;
		QSpinBox *port;
		Settings::Address value() const { return {host->text().trimmed(), port->value()}; }
	};
	void next();
	void showStep(Step s);
	void showRows(Step s);
	void fit();                          /**< As tall as what is on show. The guided setup keeps one height. */
	int tallestRadio();
	bool check();                        /**< Says what is wrong with what is on show. */
	/* What is wrong with these, if anything, and the field to fix it in. */
	QString stationProblem(const Settings &s, QWidget **where) const;
	QString radioProblem(const Settings &s, QWidget **where) const;
	void radioChanged();
	/** What is wrong with the settings for packet. */
	QString packetProblem(const Settings &s, QWidget **where) const;
	/** What is wrong with the settings of another modem. */
	QString modemProblem(const Settings &s, Settings::Modem m, QWidget **where) const;
	QWidget *programBox();
	/* The tab for the modems: a list to turn them on in, and a page for each. */
	void makeModemFields();
	static Address address(const Settings::Address &a);
	QWidget *modemsPage();
	QWidget *ardopPage();
	QWidget *mercuryPage();
	QWidget *plainPage(Settings::Modem m, const Address &a, QLabel **hint);
	QWidget *packetPage();
	void showModemPage(Settings::Modem m) { m_modemList->setCurrentRow(int(m)); }
	void modemsChanged();
	/** Those turned on. The guided setup is only about the one in use. */
	QList<Settings::Modem> modems() const;
	QString direwolfProgram() const;
	void showPacketRows();
	void showMercuryRows();
	void showModemHints();
	QString vacHint() const;
	QString listenHint() const;
	void showRadio();                    /**< Only the rows this radio uses, and looks for its devices. */
	void showRadioRows();
	void findDevices();
	QWidget *callingPage();
	void fillPorts(QComboBox *box, const QString &saved);
	static QString serialPort(const QComboBox *box);
	Settings::Radio radio() const { return Settings::Radio(m_radio->currentIndex()); }
	/** The one in use. */
	Settings::Modem modem() const { return m_guided ? m_base.modem : Settings::Modem(m_modem->currentData().toInt()); }
	bool runsMercury() const { return m_mercury->currentIndex() == 0; }
	bool packet() const { return modem() == Settings::Modem::Packet; }
	bool runsDirewolf() const { return m_direwolf->currentIndex() == 0; }
	Settings::PacketPtt packetPtt() const { return Settings::PacketPtt(m_packetPtt->currentIndex()); }
	Settings m_base;
	bool m_guided;
	QLineEdit *m_call, *m_locator, *m_password, *m_host;
	QSpinBox *m_port, *m_drive, *m_tryCalls, *m_tryFar;
	QTabWidget *m_tabs;
	QList<QCheckBox *> m_bands;
	QComboBox *m_anyBand;
	QWidget *m_bandBox;
	FormLayout *m_form;
	QComboBox *m_units, *m_radio, *m_serial, *m_baud, *m_in, *m_out, *m_mercury;
	QComboBox *m_modem = new QComboBox(this);   /* The one in use. Not in the guided setup. */
	QComboBox *m_direwolf, *m_packetIn, *m_packetOut, *m_packetPtt, *m_packetSerial, *m_packetBaud;
	QSpinBox *m_packetDelay;
	QWidget *m_programBox;
	QLineEdit *m_program;
	QList<QWidget *> m_packetRows;
	QWidget *m_address, *m_modemPage = nullptr, *m_packetPage = nullptr;
	Address m_mercuryAt, m_data2gAt, m_varaAt, m_packetAt;
	QListWidget *m_modemList = new QListWidget(this);   /* In the order of Settings::Modem, as are the pages. */
	QStackedWidget *m_pages = nullptr;
	FormLayout *m_mercuryForm = nullptr, *m_packetForm = nullptr;
	QLabel *m_mercuryHint = nullptr, *m_data2gHint = nullptr, *m_varaHint = nullptr, *m_packetHint = nullptr;
	QLabel *m_hint, *m_stateText, *m_freqText, *m_levelText, *m_checkHint;
	QWidget *m_checkPage;
	QPushButton *m_ok, *m_back, *m_cancel;
	QList<int> m_youRows, m_radioRows, m_otherRows;
	Step m_step = Everything;
	bool m_up = false;
	int m_guidedHeight = 0;
	QProcess m_list;
	QCheckBox *m_record, *m_debugLog, *m_listen, *m_tryNext;
};
