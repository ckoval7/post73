/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "mailreader.h"

#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>

#include "formsdialog.h"
#include "gateways.h"
#include "grib.h"
#include "mailmodel.h"

MailReader::MailReader()
{
	setObjectName("reader");
	setAttribute(Qt::WA_StyledBackground);
	m_subject->setObjectName("readerSubject");
	m_subject->setWordWrap(true);
	m_subject->setTextFormat(Qt::PlainText);
	m_subject->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_meta->setProperty("role", "caption");
	m_meta->setWordWrap(true);
	m_meta->setTextFormat(Qt::PlainText);
	m_meta->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_text->setAccessibleName(tr("Message text"));
	m_text->document()->setDocumentMargin(0);
	new QHBoxLayout(m_files);
	m_files->layout()->setContentsMargins(0, 0, 0, 0);
	m_empty->setProperty("role", "caption");
	m_empty->setAlignment(Qt::AlignCenter);
	m_empty->setWordWrap(true);
	auto *r = new QVBoxLayout(this);
	r->setContentsMargins(24, 18, 24, 12);
	r->setSpacing(10);
	r->addWidget(m_subject);
	r->addWidget(m_meta);
	r->addWidget(m_files);
	r->addWidget(m_text, 1);
	r->addWidget(m_empty, 1);
}

void MailReader::showMessage(const MailMessage &m, bool draft)
{
	m_open = m;
	m_subject->setText(m.subject.isEmpty() ? tr("(no subject)") : m.subject);
	const QString day = whenText(m.date, false), at = m.date.toString("HH:mm");
	const QString to = draft && m.to.isEmpty() ? tr("nobody yet") : m.to.join(", ");
	QString meta = draft
		? tr("Draft to %1. Double-click the draft in the list to keep writing.")
			  .arg(to)
		: tr("From %1 to %2, %3 at %4").arg(m.from, to, day, at);
	if (!m.cc.isEmpty())
		meta += tr("\nCopy to %1").arg(m.cc.join(", "));
	m_meta->setText(meta);
	/* Plain text only: this came over the air from a stranger. */
	m_text->setPlainText(m.body);

	showFiles(m.files, draft);
	m_subject->show();
	m_meta->show();
	m_text->show();
	m_empty->hide();
}

void MailReader::showFiles(const QList<Attachment> &files, bool draft)
{
	auto *row = static_cast<QHBoxLayout *>(m_files->layout());
	while (QLayoutItem *i = row->takeAt(0)) {
		if (i->widget())
			i->widget()->deleteLater();
		delete i;
	}
	for (const Attachment &a : files) {
		if (!Grib::isGrib(a.name) || draft)
			continue;
		auto *b = new QPushButton(tr("Show the weather map"));
		b->setToolTip(tr("See the forecast in this file on a map"));
		connect(b, &QPushButton::clicked, this, [this, name = a.name] { emit weatherOpened(name); });
		row->addWidget(b);
	}
	for (const Attachment &a : files) {
		const bool form = isFormData(a.name);
		auto *b = new QPushButton(QIcon(form ? ":/icons/form.svg" : ":/icons/attach.svg"),
					  form ? tr("Show the form")
					       : QStringLiteral("%1 (%2)").arg(a.name, sizeText(a.size)));
		b->setToolTip(form ? tr("View the completed form in your web browser")
				   : tr("Save this attachment"));
		b->setEnabled(!draft);
		connect(b, &QPushButton::clicked, this, [this, form, name = a.name] {
			if (form)
				emit formOpened(name);
			else
				emit attachmentOpened(name);
		});
		row->addWidget(b);
	}
	row->addStretch();
	m_files->setVisible(!files.isEmpty());
}

void MailReader::clear()
{
	m_open = {};
	m_subject->hide();
	m_meta->hide();
	m_text->clear();
	m_text->hide();
	m_files->hide();
	m_empty->show();
}

void MailReader::selectAll()
{
	m_text->setFocus();
	m_text->selectAll();
}
