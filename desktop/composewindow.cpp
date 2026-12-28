/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "composewindow.h"

#include <QCloseEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QJsonDocument>
#include <QMessageBox>
#include <QPointer>
#include <QUuid>
#include <QVBoxLayout>

#include "addressbook.h"
#include "mailmodel.h"
#include "photodialog.h"

namespace {
constexpr qint64 kWinlinkLimit = 120 * 1024;   /* The Winlink system's own limit. */

QByteArray fingerprint(const MailMessage &m)
{
	QJsonObject o = m.toJson();
	o.remove("date");
	o.remove("id");
	return QJsonDocument(o).toJson();
}
}

ComposeWindow::ComposeWindow(PatClient *pat, const MailMessage &start)
	: m_pat(pat), m_msg(start)
{
	setObjectName("composeWindow");
	setAttribute(Qt::WA_DeleteOnClose);
	setAttribute(Qt::WA_StyledBackground);
	setWindowTitle(start.subject.isEmpty() ? tr("New message") : start.subject);
	resize(760, 580);

	m_to = new QLineEdit(start.to.join(", "));
	m_to->setPlaceholderText(tr("Callsigns or email addresses, separated by commas"));
	m_to->setCompleter(new AddressCompleter(this));
	m_cc = new QLineEdit(start.cc.join(", "));
	m_cc->setCompleter(new AddressCompleter(this));
	m_subject = new QLineEdit(start.subject);
	m_body = new QPlainTextEdit(start.body);
	m_body->setAccessibleName(tr("Message"));
	m_body->setTabChangesFocus(true);
	m_p2p = new QCheckBox(tr("Deliver only when connected directly to this station"));
	m_p2p->setToolTip(tr("With peer-to-peer delivery, your message never goes to a Winlink gateway."));
	m_p2p->setChecked(start.peerToPeer);

	auto *form = new QFormLayout;
	form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	form->setHorizontalSpacing(14);
	form->setVerticalSpacing(8);
	form->addRow(tr("&To"), m_to);
	form->addRow(tr("&Cc"), m_cc);
	form->addRow(tr("&Subject"), m_subject);

	m_files = new QHBoxLayout;
	m_files->setSpacing(8);

	m_send = new QPushButton(tr("Put in outbox"));
	m_send->setProperty("big", true);
	m_send->setProperty("kind", "primary");
	auto *draft = new QPushButton(tr("Save draft"));
	draft->setProperty("big", true);
	if (!start.formKey.isEmpty()) {
		draft->setEnabled(false);
		draft->setToolTip(tr("You can't save a completed form as a draft. Put it in the outbox instead."));
	}
	auto *file = new QPushButton(QIcon(":/icons/attach.svg"), tr("Attach a file"));
	file->setProperty("big", true);
	m_size = new QLabel;
	m_size->setProperty("role", "caption");
	auto *buttons = new QHBoxLayout;
	buttons->setSpacing(12);
	buttons->addWidget(m_send);
	buttons->addWidget(draft);
	buttons->addWidget(file);
	buttons->addStretch();
	buttons->addWidget(m_size);

	auto *all = new QVBoxLayout(this);
	all->setContentsMargins(20, 16, 20, 16);
	all->setSpacing(12);
	all->addLayout(form);
	all->addWidget(m_body, 1);
	all->addLayout(m_files);
	all->addWidget(m_p2p);
	all->addLayout(buttons);

	connect(m_send, &QPushButton::clicked, this, &ComposeWindow::queue);
	connect(draft, &QPushButton::clicked, this, &ComposeWindow::saveDraft);
	connect(file, &QPushButton::clicked, this, &ComposeWindow::attach);
	connect(m_body, &QPlainTextEdit::textChanged, this, &ComposeWindow::showFiles);

	showFiles();
	if (start.formKey.isEmpty())             /* A form is always worth asking about. */
		m_saved = fingerprint(collect());
	if (start.to.isEmpty())
		m_to->setFocus();
	else {
		m_body->setFocus();
		m_body->moveCursor(QTextCursor::Start);
	}
}

MailMessage ComposeWindow::collect() const
{
	MailMessage m = m_msg;
	m.to = AddressBook::addresses(m_to->text());
	m.cc = AddressBook::addresses(m_cc->text());
	m.subject = m_subject->text().trimmed();
	m.body = m_body->toPlainText();
	m.peerToPeer = m_p2p->isChecked();
	m.date = QDateTime::currentDateTime();
	return m;
}

void ComposeWindow::showFiles()
{
	while (QLayoutItem *i = m_files->takeAt(0)) {
		if (i->widget())
			i->widget()->deleteLater();
		delete i;
	}
	qint64 total = m_body->toPlainText().toUtf8().size();
	for (int n = 0; n < m_msg.files.size(); n++) {
		const Attachment &a = m_msg.files[n];
		total += a.size;
		auto *b = new QPushButton(QStringLiteral("%1 (%2)  \u00d7").arg(a.name, sizeText(a.size)));
		b->setToolTip(tr("Remove this attachment"));
		b->setAccessibleName(tr("Remove attachment %1").arg(a.name));
		connect(b, &QPushButton::clicked, this, [this, n] {
			m_msg.files.removeAt(n);
			showFiles();
		});
		m_files->addWidget(b);
	}
	if (!m_msg.formKey.isEmpty()) {
		auto *l = new QLabel(tr("The form is attached."));
		l->setProperty("role", "caption");
		m_files->addWidget(l);
	}
	m_files->addStretch();
	m_size->setText(total > kWinlinkLimit
				? tr("%1. Winlink's limit is 120 KB.").arg(sizeText(total))
				: sizeText(total));
}

void ComposeWindow::attach()
{
	for (const QString &path : QFileDialog::getOpenFileNames(this, tr("Attach a file"))) {
		Attachment photo;
		switch (PhotoDialog::shrink(path, &photo, this)) {
		case PhotoDialog::Shrunk:
			m_msg.files << photo;
			continue;
		case PhotoDialog::Cancelled:
			continue;
		case PhotoDialog::AsIs:
			break;
		}
		QFile f(path);
		if (!f.open(QIODevice::ReadOnly)) {
			QMessageBox::warning(this, tr("Attach a file"),
					     tr("Couldn't read %1. Check that you can open the file and try again.").arg(QFileInfo(path).fileName()));
			continue;
		}
		if (f.size() > 10 * kWinlinkLimit) {
			QMessageBox::warning(this, tr("Attach a file"),
					     tr("%1 is %2. Choose a smaller file. Winlink limits each message to 120 KB.")
						     .arg(QFileInfo(path).fileName(), sizeText(f.size())));
			continue;
		}
		Attachment a;
		a.name = QFileInfo(path).fileName();
		a.data = f.readAll();
		a.size = a.data.size();
		m_msg.files << a;
	}
	showFiles();
}

void ComposeWindow::queue()
{
	const MailMessage m = collect();
	if (m.to.isEmpty()) {
		QMessageBox::information(this, tr("New message"), tr("Add at least one address first."));
		m_to->setFocus();
		return;
	}
	if (m.subject.isEmpty()) {
		QMessageBox::information(this, tr("New message"), tr("Winlink messages need a subject."));
		m_subject->setFocus();
		return;
	}
	if (m.body.trimmed().isEmpty() && m.files.isEmpty()) {
		QMessageBox::information(this, tr("New message"), tr("The message is empty. Enter some text or attach a file."));
		m_body->setFocus();
		return;
	}
	m_send->setEnabled(false);
	const QPointer<ComposeWindow> self(this);
	m_pat->post(m, [self](bool ok, const QByteArray &why) {
		if (!self)
			return;
		if (ok) {
			self->m_done = true;
			emit self->queued(self->m_msg.mid);
			self->close();
			return;
		}
		self->m_send->setEnabled(true);
		QMessageBox::warning(self, tr("New message"),
				     why.contains("form instance key")
				     ? tr("Pat restarted and lost your completed form. Copy any text you want to keep, "
					  "then fill in the form again.")
				     : tr("Couldn't put the message in the outbox. Try again.\n\n%1")
					       .arg(QString::fromUtf8(why)));
	});
}

void ComposeWindow::saveDraft()
{
	if (m_msg.mid.isEmpty())
		m_msg.mid = QUuid::createUuid().toString(QUuid::WithoutBraces);
	const MailMessage m = collect();
	m_saved = fingerprint(m);
	emit draftSaved(m);
}

void ComposeWindow::closeEvent(QCloseEvent *e)
{
	if (m_done || fingerprint(collect()) == m_saved) {
		e->accept();
		return;
	}
	if (!m_msg.formKey.isEmpty()) {
		e->setAccepted(QMessageBox::question(this, tr("New message"),
				tr("Discard this form? You haven't put it in the outbox yet."),
				QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Discard);
		return;
	}
	const auto answer = QMessageBox::question(
		this, tr("New message"), tr("Save this message in Drafts?"),
		QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
	if (answer == QMessageBox::Save)
		saveDraft();
	e->setAccepted(answer != QMessageBox::Cancel);
}
