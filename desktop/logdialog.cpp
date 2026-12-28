/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "logdialog.h"

#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QMessageBox>
#include <QPdfWriter>
#include <QPushButton>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextDocument>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace {
const QString kTime = QStringLiteral("yyyy-MM-dd HH:mm");

QString cell(QString s)
{
	/* A spreadsheet runs text that starts like a formula, and a subject comes
	 * from whoever sent it. */
	if (!s.isEmpty() && QStringLiteral("=+-@\t\r").contains(s[0]))
		s.prepend('\'');
	return '"' + s.replace('"', "\"\"") + '"';
}
}

LogDialog::LogDialog(const Settings &s, const QList<MailMessage> &messages, QWidget *parent)
	: QDialog(parent), m_settings(s), m_all(messages)
{
	std::sort(m_all.begin(), m_all.end(), [](const MailMessage &a, const MailMessage &b) { return a.date < b.date; });
	setWindowTitle(tr("Message log (ICS-309)"));
	setMinimumWidth(500);
	const QDateTime now = QDateTime::currentDateTime();
	m_from = new QDateTimeEdit(QDateTime(now.date(), QTime(0, 0)));
	m_to = new QDateTimeEdit(QDateTime(now.date(), QTime(23, 59)));
	for (QDateTimeEdit *e : {m_from, m_to}) {
		e->setDisplayFormat(kTime);
		e->setCalendarPopup(true);
		connect(e, &QDateTimeEdit::dateTimeChanged, this, &LogDialog::count);
	}
	m_task = new QLineEdit;
	m_number = new QLineEdit;
	m_operator = new QLineEdit;
	m_count = new QLabel;
	m_count->setProperty("role", "caption");
	auto *f = new QFormLayout;
	f->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	f->setHorizontalSpacing(14);
	f->setVerticalSpacing(10);
	f->addRow(tr("&From"), m_from);
	f->addRow(tr("&To"), m_to);
	f->addRow(QString(), m_count);
	f->addRow(tr("Task &name"), m_task);
	f->addRow(tr("Task n&umber"), m_number);
	f->addRow(tr("&Operator"), m_operator);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
	auto *save = buttons->addButton(tr("Save log"), QDialogButtonBox::ActionRole);
	save->setProperty("kind", "primary");
	save->setDefault(true);
	connect(save, &QPushButton::clicked, this, &LogDialog::save);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	auto *all = new QVBoxLayout(this);
	all->setContentsMargins(22, 18, 22, 18);
	all->setSpacing(14);
	all->addLayout(f);
	all->addWidget(buttons);
	count();
}

QList<MailMessage> LogDialog::chosen() const
{
	QList<MailMessage> l;
	/* The last minute counts too. */
	for (const MailMessage &m : m_all)
		if (m.date >= m_from->dateTime() && m.date < m_to->dateTime().addSecs(60))
			l << m;
	return l;
}

void LogDialog::count()
{
	const auto n = chosen().size();
	m_count->setText(n == 1 ? tr("1 message written during this period")
				: tr("%1 messages written during this period").arg(n));
}

QString LogDialog::html() const
{
	auto e = [](const QString &s) { return s.toHtmlEscaped(); };
	QString rows;
	for (const MailMessage &m : chosen())
		rows += QStringLiteral("<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td></tr>")
				.arg(e(m.date.toString(kTime)), e(m.from), e((m.to + m.cc).join(", ")), e(m.subject));
	return QStringLiteral("<h2>%1</h2><table width='100%' cellpadding='3'>"
			      "<tr><td><b>%2</b> %3</td><td><b>%4</b> %5</td></tr>"
			      "<tr><td><b>%6</b> %7</td><td><b>%8</b> %9</td></tr>")
		       .arg(tr("Communications log (ICS-309)"), tr("Task name:"), e(m_task->text()),
			    tr("Task number:"), e(m_number->text()), tr("Operator:"), e(m_operator->text()),
			    tr("Station:"), e(m_settings.callsign))
	       + QStringLiteral("<tr><td><b>%1</b> %2</td><td><b>%3</b> %4</td></tr></table><br>"
				"<table width='100%' border='1' cellspacing='0' cellpadding='4' "
				"style='border-collapse:collapse'><thead><tr><th align='left'>%5</th>"
				"<th align='left'>%6</th><th align='left'>%7</th><th align='left'>%8</th></tr></thead>")
			 .arg(tr("Period:"), e(tr("%1 to %2").arg(m_from->dateTime().toString(kTime),
								 m_to->dateTime().toString(kTime))),
			      tr("Prepared:"), e(QDateTime::currentDateTime().toString(kTime)),
			      tr("Date and time"), tr("From"), tr("To"), tr("Subject"))
	       + rows + QStringLiteral("</table>");
}

QByteArray LogDialog::csv() const
{
	QString out = QStringLiteral("%1,%2,%3,%4\r\n").arg(cell(tr("Date and time")), cell(tr("From")),
							    cell(tr("To")), cell(tr("Subject")));
	for (const MailMessage &m : chosen())
		out += QStringList {cell(m.date.toString(kTime)), cell(m.from), cell((m.to + m.cc).join(", ")),
				    cell(m.subject)}.join(',') + "\r\n";
	return "\xef\xbb\xbf" + out.toUtf8();          /* Excel needs the mark to read UTF-8. */
}

void LogDialog::save()
{
	const QString pdf = tr("PDF, for printing (*.pdf)"), table = tr("Spreadsheet (*.csv)");
	QString kind = pdf;
	QString path = QFileDialog::getSaveFileName(
		this, tr("Save log"),
		QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
			+ QStringLiteral("/ICS-309 %1.pdf").arg(m_from->date().toString(Qt::ISODate)),
		pdf + ";;" + table, &kind);
	if (path.isEmpty())
		return;
	const QString picked = path;
	/* The kind chosen counts, whatever ending the suggested name still has. */
	const bool asCsv = path.endsWith(".csv", Qt::CaseInsensitive) || kind == table;
	if (asCsv && path.endsWith(".pdf", Qt::CaseInsensitive))
		path.replace(path.size() - 3, 3, "csv");
	/* The file dialog asked about the other name. */
	if (path != picked && QFile::exists(path)
	    && QMessageBox::question(this, windowTitle(), tr("%1 already exists. Replace it?").arg(QFileInfo(path).fileName()))
		       != QMessageBox::Yes)
		return;
	QSaveFile f(path);
	bool ok = f.open(QIODevice::WriteOnly);
	if (ok && asCsv) {
		f.write(csv());
	} else if (ok) {
		QPdfWriter w(&f);
		w.setPageSize(QPageSize(m_settings.miles ? QPageSize::Letter : QPageSize::A4));
		w.setPageMargins(QMarginsF(15, 15, 15, 15), QPageLayout::Millimeter);
		w.setTitle(tr("Communications log (ICS-309)"));
		QTextDocument d;
		d.setDefaultFont(QFont(font().family(), 9));
		d.setHtml(html());
		d.print(&w);
	}
	if (!ok || !f.commit()) {
		QMessageBox::warning(this, windowTitle(), tr("Couldn't save the log. Try another folder. %1").arg(f.errorString()));
		return;
	}
	QDesktopServices::openUrl(QUrl::fromLocalFile(path));
	accept();
}
