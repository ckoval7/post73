/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "mailforms.h"

#include <QDesktopServices>
#include <QMessageBox>
#include <QPushButton>
#include <QXmlStreamReader>

#include "formsdialog.h"
#include "mailfolders.h"
#include "problem.h"
#include "requestdialog.h"

MailForms::MailForms(const Settings &s, PatClient *pat, MailView *view, QWidget *window)
	: QObject(window), m_settings(s), m_pat(pat), m_view(view), m_window(window)
{
}

void MailForms::newForm()
{
	if (!m_pat->ready())
		return;
	FormsDialog d(m_pat, m_window);
	if (d.exec() != QDialog::Accepted)
		return;
	const QString key = FormWait::newKey();
	waitFor(m_pat->formUrl(d.chosen(), key), key, {});
}

/* @p answered fills in what the form leaves open: whom a reply goes to. */
void MailForms::waitFor(const QUrl &url, const QString &key, const MailMessage &answered)
{
	auto *w = new FormWait(m_pat, url, key, m_window);
	connect(w, &FormWait::filled, this, [this, answered](MailMessage m) {
		if (m.to.isEmpty()) {
			m.to = answered.to;
			m.cc = answered.cc;
		}
		if (m.subject.isEmpty())
			m.subject = answered.subject;
		m.peerToPeer = answered.peerToPeer;
		emit write(m);
	});
	w->show();
}

/* Some forms come with another for the answer, as ICS-213 does. */
static bool hasReplyForm(const QByteArray &form)
{
	QXmlStreamReader x(form);
	while (!x.atEnd())
		if (x.readNext() == QXmlStreamReader::StartElement && x.name() == u"reply_template"
		    && !x.readElementText(QXmlStreamReader::SkipChildElements).trimmed().isEmpty())
			return true;
	return false;
}

void MailForms::reply(const MailMessage &m, const QString &file)
{
	const QString b = m_view->box(), mid = m_view->reader()->open().mid;
	m_pat->fetchAttachment(b, mid, file, [this, m, b, mid, file](bool ok, const QByteArray &data) {
		if (!ok || !hasReplyForm(data)) {
			emit write(m);
			return;
		}
		const QString key = FormWait::newKey();
		const QUrl url = m_pat->formReplyUrl(b, mid, file, key);
		QMessageBox ask(QMessageBox::Question, tr("Reply"),
				tr("This form has its own reply form."), QMessageBox::Cancel, m_window);
		auto *fill = ask.addButton(tr("Fill in the reply form"), QMessageBox::AcceptRole);
		auto *plain = ask.addButton(tr("Write a plain reply"), QMessageBox::ActionRole);
		ask.setDefaultButton(fill);
		ask.exec();
		if (ask.clickedButton() == plain)
			emit write(m);
		if (ask.clickedButton() != fill)
			return;
		m_pat->check(url, [this, url, key, m](bool ok, const QByteArray &why) {
			if (ok)
				waitFor(url, key, m);
			else
				showProblem(m_window, tr("Couldn't open the reply form. Choose File > New form to download the "
					  "latest forms."), why);
		});
	});
}

void MailForms::view(const QString &file)
{
	const QUrl url = m_pat->formViewUrl(m_view->box(), m_view->reader()->open().mid, file);
	/* A look first, because the browser would only show Pat's error. */
	m_pat->check(url, [this, url](bool ok, const QByteArray &why) {
		if (ok)
			QDesktopServices::openUrl(url);
		else
			showProblem(m_window, tr("Couldn't display the form. Choose File > New form to download the latest forms. "
				  "You can also read the answers in the message text."), why);
	});
}

PatClient::Reply MailForms::queued(const QString &problem)
{
	return [this, problem](bool ok, const QByteArray &why) {
		if (!ok) {
			showProblem(m_window, problem, why);
			return;
		}
		m_view->refresh();
		emit said(tr("Added to the outbox. Post73 will send it the next time you connect."));
	};
}

void MailForms::request()
{
	if (!m_pat->ready())
		return;
	RequestDialog d(m_settings, m_window);
	if (d.exec() != QDialog::Accepted)
		return;
	m_pat->post(d.message(), queued(tr("Couldn't add the request to the outbox.")));
}

void MailForms::sendPosition()
{
	if (!m_pat->ready())
		return;
	PositionDialog d(m_settings, m_window);
	if (d.exec() != QDialog::Accepted)
		return;
	m_pat->sendPosition(QDateTime::currentDateTimeUtc(), d.lat(), d.lon(), d.comment(),
			    queued(tr("Couldn't add the position report to the outbox.")));
}

void MailForms::deletePosition()
{
	if (!m_pat->ready())
		return;
	QStringList sent;
	for (const QString &b : QStringList {"sent", "archive", "deleted"} + MailFolders::own(m_view->boxDir({})))
		sent << m_view->boxDir(b);
	DeletePositionDialog d(PositionReport::find(m_view->boxDir("out"), sent), m_window);
	if (d.exec() != QDialog::Accepted)
		return;
	const PositionReport p = d.chosen();
	if (p.state == PositionReport::Waiting) {
		m_pat->remove("out", p.mid, [this](bool ok, const QByteArray &why) {
			m_view->refresh();
			if (ok)
				emit said(tr("Took the position report out of the outbox."));
			else
				showProblem(m_window, tr("Couldn't take the position report out of the outbox. "
					  "Post73 may have just sent it."), why);
		});
		return;
	}
	/* Winlink deletes the report that has this time. */
	m_pat->sendPosition(p.when, p.lat, p.lon, "DELETE", queued(tr("Couldn't add the request to the outbox.")));
}
