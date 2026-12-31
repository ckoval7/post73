/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QUrl>

#include "settings.h"

/** What the update server says is the newest version of Post73. */
struct Release {
	QString version;            /**< "0.6.0". Empty if the answer made no sense. */
	QUrl url;                   /**< Where to download it: a web page. */
	QString summary;            /**< What's new, as plain text. May be empty. */

	static Release read(const QByteArray &json);
	/** True for the finished 0.6.0 when 0.6.0-rc.1 is installed. */
	bool newerThan(const QString &installed) const;
};

/**
 * Asks the update server whether there is a newer Post73, and tells the person. It
 * sends nothing about them or their station, and it doesn't download or install
 * anything itself.
 */
class Updates : public QObject {
	Q_OBJECT
public:
	/** @p window is what its messages belong to. */
	Updates(Settings &settings, const QString &installed, QWidget *window);

	/** At startup. Says nothing unless there is a version to tell about. */
	void checkQuietly() { check(false); }
	/** From the Help menu. Always says how it went. */
	void checkNow() { check(true); }

signals:
	/** For the log. */
	void logged(const QString &line);

private:
	void check(bool asked);
	void finished(QNetworkReply *reply);
	void failed(const QString &why);
	void offer(const Release &r);
	void show(QMessageBox *b);

	Settings &m_settings;
	const QString m_installed;
	QWidget *m_window;
	QNetworkAccessManager m_net;
	QPointer<QNetworkReply> m_reply;   /* The check that is running. */
	QPointer<QMessageBox> m_box;       /* The message on the screen. */
	bool m_asked = false;              /* The person is waiting for the answer. */
};
