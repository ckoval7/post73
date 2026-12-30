/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "updates.h"

#include <QDesktopServices>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QPushButton>
#include <QVersionNumber>
#include <utility>

static constexpr qint64 kLargest = 64 * 1024;   /* Of an answer, in bytes. */
static constexpr int kTimeout = 10000;          /* ms */
static constexpr int kSummary = 600;            /* Characters shown. */

/* Only plain numbers, as in desktop/CMakeLists.txt. */
static QVersionNumber number(const QString &version)
{
	qsizetype end = 0;
	const QVersionNumber v = QVersionNumber::fromString(version, &end);
	return end == version.size() ? v.normalized() : QVersionNumber();
}

Release Release::read(const QByteArray &json)
{
	const QJsonObject o = QJsonDocument::fromJson(json).object();
	Release r;
	r.version = o["version"].toString();
	r.url = QUrl(o["url"].toString(), QUrl::StrictMode);
	r.summary = o["summary"].toString().trimmed();
	if (r.summary.size() > kSummary)
		r.summary = r.summary.left(kSummary).trimmed() + QChar(0x2026);
	/* The browser gets this address, so it must not be a file or a program. */
	if (number(r.version).isNull() || !r.url.isValid() || r.url.scheme() != "https" || r.url.host().isEmpty())
		return {};
	return r;
}

bool Release::newerThan(const QString &installed) const { return number(version) > number(installed); }

Updates::Updates(Settings &settings, const QString &installed, QWidget *window)
	: QObject(window), m_settings(settings), m_installed(installed), m_window(window)
{
}

void Updates::check(bool asked)
{
	m_asked = m_asked || asked;
	if (m_reply)
		return;
	QNetworkRequest request {QUrl(m_settings.updateUrl)};
	request.setHeader(QNetworkRequest::UserAgentHeader, "Post73/" + m_installed);
	request.setRawHeader("Accept", "application/json");
	request.setRawHeader("Accept-Language", "en");   /* Not the one of the computer. */
	request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
	request.setTransferTimeout(kTimeout);
	QNetworkReply *reply = m_net.get(request);
	m_reply = reply;
	connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 got) {
		if (got > kLargest)
			reply->abort();
	});
	connect(reply, &QNetworkReply::finished, this, [this, reply] { finished(reply); });
}

void Updates::finished(QNetworkReply *reply)
{
	reply->deleteLater();
	m_reply.clear();
	if (reply->error() != QNetworkReply::NoError) {
		failed(reply->errorString());
		return;
	}
	const Release r = Release::read(reply->readAll());
	if (r.version.isEmpty()) {
		failed(QStringLiteral("the answer isn't one Post73 can read"));
		return;
	}
	const bool newer = r.newerThan(m_installed);
	const bool asked = std::exchange(m_asked, false);
	emit logged(QStringLiteral("update check: the newest version is %1, this is %2").arg(r.version, m_installed));
	if (newer && (asked || r.version != m_settings.ignoredVersion)) {
		offer(r);
	} else if (asked) {
		show(new QMessageBox(QMessageBox::Information, tr("Check for updates"),
				     tr("You have the latest version, Post73 %1.").arg(m_installed),
				     QMessageBox::Ok, m_window));
	}
}

void Updates::failed(const QString &why)
{
	emit logged(QStringLiteral("update check failed: %1").arg(why));
	if (std::exchange(m_asked, false))
		show(new QMessageBox(QMessageBox::Information, tr("Check for updates"),
				     tr("Couldn't check for updates. Check your internet connection, then try again."),
				     QMessageBox::Ok, m_window));
}

void Updates::offer(const Release &r)
{
	auto *b = new QMessageBox(QMessageBox::Information, tr("Update available"),
				  tr("Post73 %1 is available. You have %2.").arg(r.version, m_installed),
				  QMessageBox::NoButton, m_window);
	b->setInformativeText(r.summary);
	auto *download = b->addButton(tr("Open download page"), QMessageBox::AcceptRole);
	auto *ignore = b->addButton(tr("Ignore this version"), QMessageBox::DestructiveRole);
	auto *later = b->addButton(tr("Later"), QMessageBox::RejectRole);
	b->setDefaultButton(download);
	b->setEscapeButton(later);
	connect(download, &QPushButton::clicked, this, [url = r.url] { QDesktopServices::openUrl(url); });
	connect(ignore, &QPushButton::clicked, this, [this, version = r.version] {
		m_settings.ignoredVersion = version;
		m_settings.save();
	});
	show(b);
}

/* It leaves the main window usable, because it can come up during a call. */
void Updates::show(QMessageBox *b)
{
	delete m_box;
	m_box = b;
	b->setTextFormat(Qt::PlainText);     /* What the server says isn't HTML. */
	b->setAttribute(Qt::WA_DeleteOnClose);
	b->setWindowModality(Qt::NonModal);
	b->show();
}
