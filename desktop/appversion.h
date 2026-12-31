/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QString>
#include <QVersionNumber>

/**
 * A version of Post73: "0.6.0" for a finished release, "0.6.0-rc.1" for a release
 * candidate, or "0.6.0-dev+1a2b3c4" for any other build, with its commit.
 */
struct AppVersion {
	QString name;               /**< All of it, as above. */
	QVersionNumber number;      /**< 0.6.0 in each case. Null if @p name isn't a version. */
	QString stage;              /**< "rc.1" or "dev", or empty for a finished release. */

	static AppVersion read(const QString &name);
	/** This program. */
	static AppVersion own();

	bool finished() const { return stage.isEmpty(); }
	bool development() const { return stage == QLatin1String("dev"); }
	/** Whether the finished release @p number replaces this one. */
	bool olderThan(const QVersionNumber &release) const;
	/** "Post73", with the version if this isn't a finished release. */
	QString title() const;
	/** For Help > About: what kind of test version this is. Empty for a finished release. */
	QString about() const;
};
