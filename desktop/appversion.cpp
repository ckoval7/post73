/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "appversion.h"

#include <QCoreApplication>

#include "version.h"

static QString tr(const char *s) { return QCoreApplication::translate("Version", s); }

AppVersion AppVersion::read(const QString &name)
{
	const qsizetype dash = name.indexOf('-');
	const QString digits = name.left(dash);     /* All of it if there is no dash. */
	qsizetype end = 0;
	AppVersion v;
	v.name = name;
	v.number = QVersionNumber::fromString(digits, &end).normalized();
	if (dash >= 0)
		v.stage = name.mid(dash + 1).section('+', 0, 0);
	if (end != digits.size() || (dash >= 0 && v.stage.isEmpty()))
		v.number = {};
	return v;
}

AppVersion AppVersion::own() { return read(QStringLiteral(APP_VERSION)); }

bool AppVersion::olderThan(const QVersionNumber &release) const
{
	/* 0.6.0-rc.1 comes before 0.6.0. */
	return finished() ? number < release : number <= release;
}

QString AppVersion::title() const
{
	return finished() ? QStringLiteral("Post73") : QStringLiteral("Post73 %1").arg(name);
}

QString AppVersion::about() const
{
	if (finished())
		return {};
	const QString release = name.section('-', 0, 0);
	if (development())
		return tr("This is a development build of Post73 %1. It hasn't been released, and parts of it may "
			  "not work yet.").arg(release);
	if (stage.startsWith(QLatin1String("rc")))
		return tr("This is a release candidate, a test version of Post73 %1. Post73 tells you when the "
			  "finished version is out.").arg(release);
	return tr("This is a test version of Post73 %1. Post73 tells you when the finished version is out.").arg(release);
}
