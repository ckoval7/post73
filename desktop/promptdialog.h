/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <functional>

class QVBoxLayout;

/** A question Pat asks in the middle of a session, such as which messages to download. */
class PromptDialog : public QDialog {
	Q_OBJECT
public:
	/** @p caller is the station that called here, or empty if this one called. */
	PromptDialog(const QJsonObject &prompt, const QString &callsign, const QString &caller, QWidget *window);
	/** What to tell Pat if the answer was yes. */
	QString value() const { return m_value ? m_value() : QString(); }

private:
	static std::function<QString()> addChoices(QVBoxLayout *l, const QJsonArray &options);
	std::function<QString()> m_value;
};
