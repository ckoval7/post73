/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "patprompts.h"

PatPrompts::PatPrompts(PatClient *pat, QWidget *window) : QObject(window), m_pat(pat), m_window(window)
{
	connect(m_pat, &PatClient::promptGone, this, &PatPrompts::gone);
	m_busyWait.setSingleShot(true);
	m_busyWait.setInterval(15000);
	connect(&m_busyWait, &QTimer::timeout, this, [this] {
		if (m_id.isEmpty())
			return;
		emit stayedBusy();
		abort();
	});
}

void PatPrompts::setId(const QString &id)
{
	m_id = id;
	emit waiting(!id.isEmpty());
}

/* Each question stops waiting by itself, and gone() then closes the window. */
void PatPrompts::ask(const QJsonObject &p, const QString &callsign, const QString &caller, bool skipBusy)
{
	const QString id = p["id"].toString();
	setId(id);
	if (p["kind"].toString() == "busy-channel") {
		if (skipBusy)
			m_busyWait.start();
		emit changed();       /* Shown in the panel; Stop answers it. */
		return;
	}
	auto *d = new PromptDialog(p, callsign, caller, m_window);
	connect(d, &QDialog::finished, this, [this, id, d](int r) {
		if (id != m_id)
			return;        /* It stopped waiting first. */
		setId({});
		if (r != QDialog::Accepted)
			emit declined();
		m_pat->answerPrompt(id, r == QDialog::Accepted ? d->value() : QString());
	});
	m_dialog = d;
	d->open();
}

void PatPrompts::gone(const QString &id)
{
	if (id != m_id)
		return;
	setId({});
	m_busyWait.stop();
	if (m_dialog)
		m_dialog->reject();
	emit changed();
}

void PatPrompts::abort() { m_pat->answerPrompt(m_id, "abort"); }

void PatPrompts::drop()
{
	m_busyWait.stop();
	if (!m_id.isEmpty()) {
		const QString id = m_id;
		setId({});
		m_pat->answerPrompt(id, "abort");
	}
	if (m_dialog)
		m_dialog->reject();
}
