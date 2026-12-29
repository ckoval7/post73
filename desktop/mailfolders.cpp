/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "mailfolders.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringDecoder>

#include "settings.h"

namespace {
const QStringList kPats {"in", "out", "sent", "archive", "deleted"};

QString text(const char *s) { return QCoreApplication::translate("MailFolders", s); }

/* RFC 2047, "=?utf-8?q?caf=C3=A9?=", which Winlink programs use in a header
 * that is not plain ASCII. */
QString decodeWords(const QByteArray &raw)
{
	static const QRegularExpression word(R"(=\?([^?]+)\?([qQbB])\?([^?]*)\?=)"),
		between(R"((\?=)\s+(=\?))");
	QString s = QString::fromUtf8(raw);
	if (!s.contains("=?"))
		return s;
	s.replace(between, "\\1\\2");
	QString out;
	qsizetype at = 0;
	for (auto i = word.globalMatch(s); i.hasNext();) {
		const auto m = i.next();
		QByteArray b = m.captured(3).toLatin1();
		if (m.captured(2).toLower() == "q")
			b = QByteArray::fromPercentEncoding(b.replace('_', ' '), '=');
		else
			b = QByteArray::fromBase64(b);
		QStringDecoder d(m.captured(1).toLatin1().constData());
		out += s.mid(at, m.capturedStart() - at)
		       + (d.isValid() ? QString(d(b)) : QString::fromLatin1(b));
		at = m.capturedEnd();
	}
	return out + s.mid(at);
}

QString address(QString a)
{
	if (a.startsWith("SMTP:", Qt::CaseInsensitive))
		a.remove(0, 5);
	return a;
}
}

QStringList MailFolders::own(const QString &mailbox)
{
	QStringList out;
	for (const QString &d : QDir(mailbox).entryList(QDir::Dirs | QDir::NoDotAndDotDot,
							QDir::Name | QDir::IgnoreCase))
		if (!d.startsWith('.') && !kPats.contains(d, Qt::CaseInsensitive))
			out << d;
	return out;
}

QString MailFolders::problem(const QString &mailbox, const QString &name)
{
	static const QRegularExpression bad(R"([\\/:*?"<>|%\x00-\x1f])"),
		device("^(con|prn|aux|nul|com\\d|lpt\\d)(\\..*)?$", QRegularExpression::CaseInsensitiveOption);
	const QStringList shown {text("Inbox"), text("Outbox"), text("Drafts")};
	if (name.isEmpty())
		return text("Give the folder a name.");
	if (name.size() > 40)
		return text("That name is too long. Use 40 characters or fewer.");
	if (name.contains(bad) || name.startsWith('.') || name.endsWith('.') || device.match(name).hasMatch())
		return text("You can't use that name. Try letters, numbers, spaces and dashes.");
	if (kPats.contains(name, Qt::CaseInsensitive) || shown.contains(name, Qt::CaseInsensitive)
	    || own(mailbox).contains(name, Qt::CaseInsensitive))
		return text("That folder name is already in use. Choose another name.");
	return {};
}

MailMessage MailFolders::parseHeader(const QByteArray &header)
{
	MailMessage m;
	for (QByteArray line : header.split('\n')) {
		line = line.trimmed();
		const qsizetype colon = line.indexOf(':');
		if (colon < 1) {
			if (line.isEmpty() && !m.mid.isEmpty())
				break;
			continue;
		}
		const QByteArray key = line.left(colon).toLower(), value = line.mid(colon + 1).trimmed();
		if (key == "mid") {
			m.mid = QString::fromLatin1(value);
		} else if (key == "date") {
			m.date = QDateTime::fromString(QString::fromLatin1(value), "yyyy/MM/dd HH:mm");
			m.date.setTimeSpec(Qt::UTC);
			m.date = m.date.toLocalTime();
		} else if (key == "from") {
			m.from = address(QString::fromLatin1(value));
		} else if (key == "to") {
			m.to << address(QString::fromLatin1(value));
		} else if (key == "cc") {
			m.cc << address(QString::fromLatin1(value));
		} else if (key == "subject") {
			m.subject = decodeWords(value);
		} else if (key == "file") {
			const qsizetype space = value.indexOf(' ');
			m.files << Attachment {decodeWords(value.mid(space + 1)), value.left(space).toLongLong(), {}};
		} else if (key == "x-unread") {
			m.unread = value == "true";
		} else if (key == "x-p2ponly") {
			m.peerToPeer = value == "true";
		}
	}
	return m;
}

QList<MailMessage> MailFolders::read(const QString &dir)
{
	QList<MailMessage> out;
	for (const QFileInfo &i : QDir(dir).entryInfoList({"*.b2f"}, QDir::Files)) {
		QFile f(i.filePath());
		if (!f.open(QIODevice::ReadOnly))
			continue;
		QByteArray header;
		while (!f.atEnd() && header.size() < 256 * 1024) {
			const QByteArray line = f.readLine(64 * 1024);
			if (line.trimmed().isEmpty() && !header.isEmpty())
				break;
			header += line;
		}
		MailMessage m = parseHeader(header);
		if (m.mid.isEmpty())
			continue;
		m.mid = i.completeBaseName();          /* Pat finds it by its file name. */
		m.size = i.size();
		out << m;
	}
	return out;
}

bool MailFolders::dissolve(const QString &dir, const QString &into)
{
	QDir().mkpath(into);
	for (const QFileInfo &i : QDir(dir).entryInfoList({"*.b2f"}, QDir::Files)) {
		const QString to = into + '/' + i.fileName();
		if (QFile::exists(to) ? !QFile::remove(i.filePath()) : !QFile::rename(i.filePath(), to))
			return false;
	}
	return QDir().rmdir(dir);              /* Not if anything else is in it. */
}

QList<MailMessage> MailFolders::drafts()
{
	QList<MailMessage> l;
	for (const QJsonValue &v : Files::read(Files::path("drafts.json")).array())
		l << MailMessage::fromJson(v.toObject());
	return l;
}

bool MailFolders::storeDrafts(const QList<MailMessage> &l)
{
	QJsonArray a;
	for (const MailMessage &m : l)
		a << m.toJson();
	return Files::write(Files::path("drafts.json"), QJsonDocument(a));
}
