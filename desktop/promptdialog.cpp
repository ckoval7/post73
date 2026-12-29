/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "promptdialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QVBoxLayout>

/* A box to tick for each message. The answer is what tells Pat which ones were. */
std::function<QString()> PromptDialog::addChoices(QVBoxLayout *l, const QJsonArray &options)
{
	QList<QCheckBox *> boxes;
	for (const QJsonValue &v : options) {
		QString label = v.toObject()["desc"].toString();
		/* A gateway names each message. A station called directly may not. */
		label.replace("Unkown sender", tr("Unknown sender"));
		label.replace("Unknown subject", tr("no subject"));
		auto *c = new QCheckBox(label.replace('&', "&&"));
		c->setProperty("mid", v.toObject()["value"].toString());
		c->setChecked(v.toObject()["checked"].toBool());
		boxes << c;
		l->addWidget(c);
	}
	return [boxes] {
		QStringList on;
		for (QCheckBox *c : boxes)
			if (c->isChecked())
				on << c->property("mid").toString();
		return on.join(',');
	};
}

PromptDialog::PromptDialog(const QJsonObject &prompt, const QString &callsign, const QString &caller, QWidget *window)
	: QDialog(window)
{
	const QString kind = prompt["kind"].toString();
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(window->windowTitle());
	setMinimumWidth(480);
	auto *l = new QVBoxLayout(this);
	l->setContentsMargins(22, 18, 22, 18);
	l->setSpacing(12);
	auto *text = new QLabel;
	text->setWordWrap(true);
	text->setTextFormat(Qt::PlainText);
	l->addWidget(text);
	auto *buttons = new QDialogButtonBox;
	auto button = [&](const QString &t, QDialogButtonBox::ButtonRole r) { return buttons->addButton(t, r); };

	if (kind == "password") {
		text->setText(tr("Winlink password for %1").arg(callsign));
		auto *e = new QLineEdit;
		e->setEchoMode(QLineEdit::Password);
		l->addWidget(e);
		button(tr("Continue"), QDialogButtonBox::AcceptRole);
		button(tr("Cancel"), QDialogButtonBox::RejectRole);
		m_value = [e] { return e->text(); };
	} else if (kind == "multi-select") {
		text->setText(tr("These messages are waiting. Choose the ones to download now.") + ' '
			      + (caller.isEmpty() ? tr("The others stay at the gateway.")
						 : tr("The others stay with %1.").arg(caller)));
		m_value = addChoices(l, prompt["options"].toArray());
		button(tr("Download"), QDialogButtonBox::AcceptRole);
		button(tr("Not now"), QDialogButtonBox::RejectRole);
	} else if (kind == "pre-account-activation") {
		text->setText(tr("Is %1 already registered with Winlink?\n\nPost73 couldn't check. If the callsign is "
				 "new, Winlink will create your account during the first session and send you a message "
				 "with your password. Keep that message. You can't sign back in without the password.")
				      .arg(callsign));
		button(tr("Continue"), QDialogButtonBox::AcceptRole);
		button(tr("Cancel"), QDialogButtonBox::RejectRole);
		m_value = [] { return QStringLiteral("confirmed"); };
	} else if (kind == "account-activation") {
		text->setText(tr("Winlink is ready to send your new account password. It only sends it "
				 "once, so write it down. Download it now?"));
		button(tr("Download"), QDialogButtonBox::AcceptRole);
		button(tr("Not now"), QDialogButtonBox::RejectRole);
		m_value = [] { return QStringLiteral("accept"); };
	} else {
		text->setText(prompt["message"].toString());
		button(tr("OK"), QDialogButtonBox::AcceptRole);
	}
	l->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}
