#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLineEdit>
#include <QSpinBox>

#include "settings.h"

class SettingsDialog : public QDialog {
	Q_OBJECT
public:
	SettingsDialog(const Settings &s, bool hasPassword, bool firstRun, QWidget *parent = nullptr);
	Settings settings() const;
	/** Empty unless a new one was typed. */
	QString newPassword() const { return m_password->text(); }

private:
	void check();
	Settings m_base;
	QLineEdit *m_call, *m_locator, *m_password, *m_host;
	QSpinBox *m_port, *m_drive;
	QComboBox *m_units;
	QCheckBox *m_record;
};
