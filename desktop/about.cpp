/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "about.h"

#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFontDatabase>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "appversion.h"

static QString tr(const char *s) { return QCoreApplication::translate("About", s); }

static void showLicenses(QWidget *window)
{
	QFile f(QCoreApplication::applicationDirPath() + "/licenses/licenses.txt");
	QDialog d(window);
	d.setWindowTitle(tr("Credits and licenses"));
	d.resize(760, 600);
	auto *text = new QPlainTextEdit;
	text->setReadOnly(true);
	text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
	text->setPlainText(f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll())
						       : tr("Couldn't open the license file. You can find it in every "
							    "release at github.com/ckoval7/post73"));
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
	auto *l = new QVBoxLayout(&d);
	l->setContentsMargins(20, 16, 20, 16);
	l->setSpacing(12);
	l->addWidget(text);
	l->addWidget(buttons);
	d.exec();
}

void showAbout(QWidget *window)
{
	QMessageBox b(window);
	b.setWindowTitle(tr("About Post73"));
	b.setIconPixmap(window->windowIcon().pixmap(64, 64));
	b.setTextFormat(Qt::RichText);
	const AppVersion version = AppVersion::own();
	const QString note = version.finished() ? QString() : "<p>" + version.about() + "</p>";
	b.setText(tr("<h3>Post73 %1</h3><p>%2</p>%3<p>Credits</p>")
			  .arg(version.name, QStringLiteral(APP_TAGLINE).toHtmlEscaped(), note));
	b.setInformativeText(
		tr("<p><b>Pat</b> handles your Winlink mail. Martin Hebnes Pedersen LA5NTA and other contributors "
		   "developed Pat. It comes with Post73, and you don't have to set it up. "
		   "<a href='https://getpat.io'>getpat.io</a></p>"
		   "<p><b>ARDOP</b> was created by Rick Muething KN6KB. The Post73 modem is based on "
		   "<a href='https://github.com/rfb/ardopb'>ardopb</a> by Ryan Barber, which comes from "
		   "<a href='https://github.com/pflarue/ardop'>ardopcf</a> by Peter LaRue AI7YN and "
		   "ardopc by John Wiseman G8BPQ.</p>"
		   "<p><b>Mercury</b> is a modem by Rhizomatica. To use it instead of ARDOP, install it "
		   "separately. <a href='https://github.com/Rhizomatica/mercury'>github.com/Rhizomatica/mercury</a></p>"
		   "<p><b>Data2G</b> is a modem by Andrew Rodland KC2G. You can use it instead of ARDOP to "
		   "reach other Data2G stations. Install it separately. "
		   "<a href='https://github.com/arodland/Data2G'>github.com/arodland/Data2G</a></p>"
		   "<p><b>Dire Wolf</b> is a packet radio modem by John Langner WB2OSZ. Post73 uses it to reach "
		   "packet gateways. Install it separately. "
		   "<a href='https://github.com/wb2osz/direwolf'>github.com/wb2osz/direwolf</a></p>"
		   "<p>The window uses <b>Qt</b> %1, \u00a9 The Qt Company Ltd. and other contributors, "
		   "under the GNU LGPL version 3. <a href='https://www.qt.io'>qt.io</a></p>"
		   "<p>The gateway map uses free public domain data from <b>Natural Earth</b>. "
		   "<a href='https://www.naturalearthdata.com'>naturalearthdata.com</a></p>"
		   "<p>Pat, the ARDOP modems and Post73 use the MIT License. Winlink and these projects "
		   "didn't create Post73 and don't endorse it.</p>").arg(QLatin1String(qVersion())));
	auto *licenses = b.addButton(tr("Licenses"), QMessageBox::ActionRole);
	b.addButton(QMessageBox::Close);
	b.setDefaultButton(QMessageBox::Close);
	b.exec();
	if (b.clickedButton() == licenses)
		showLicenses(window);
}
