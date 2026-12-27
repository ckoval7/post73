/* Checks the parts of the app that work without Pat or a window.
 * cmake -DBUILD_TESTING=ON, then ctest. */
#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QLockFile>
#include <QTemporaryDir>
#include <cstdio>

#include "addressbook.h"
#include "mailfolders.h"
#include "requestdialog.h"
#include "settings.h"

static int failures;
#define CHECK(x) do { if (!(x)) { failures++; std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

static void write(const QString &path, const QByteArray &data)
{
	QDir().mkpath(QFileInfo(path).path());
	QFile f(path);
	if (f.open(QIODevice::WriteOnly))
		f.write(data);
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	QTemporaryDir tmp;
	Files::setDataDir(tmp.path());

	/* Headers as Pat and Winlink Express write them. */
	const QByteArray head = "Mid: ABC123DEF456\r\nBody: 5\r\nCc: W1AW\r\nDate: 2026/12/27 04:05\r\n"
		"File: 120 RMS_Express_Form_X.xml\r\nFrom: SMTP:a.b@example.com\r\nSubject: =?utf-8?q?caf=C3=A9_net?= =?UTF-8?B?w7g=?=\r\n"
		"To: N0CALL\r\nTo: SMTP:x@example.com\r\nX-Unread: true\r\n\r\n";
	MailMessage m = MailFolders::parseHeader(head);
	CHECK(m.mid == "ABC123DEF456");
	CHECK(m.from == "a.b@example.com");
	CHECK(m.to == QStringList({"N0CALL", "x@example.com"}));
	CHECK(m.cc == QStringList({"W1AW"}));
	CHECK(m.subject == QString::fromUtf8("caf\xc3\xa9 net\xc3\xb8"));
	CHECK(m.date.toUTC().toString("yyyy-MM-dd HH:mm") == "2026-12-27 04:05");
	CHECK(m.unread && !m.peerToPeer);
	CHECK(m.files.size() == 1 && m.files[0].size == 120 && m.files[0].name == "RMS_Express_Form_X.xml");
	CHECK(MailFolders::parseHeader("nonsense\r\n").mid.isEmpty());

	const QString box = tmp.path() + "/mail";
	for (const char *d : {"in", "out", "sent", "archive", "deleted", "Net traffic", ".git"})
		QDir().mkpath(box + '/' + d);
	write(box + "/Net traffic/ABC123DEF456.b2f", head + "hello\r\n");
	write(box + "/Net traffic/junk.b2f", "junk");
	CHECK(MailFolders::own(box) == QStringList({"Net traffic"}));
	CHECK(MailFolders::read(box + "/Net traffic").size() == 1);
	for (const char *bad : {"", "IN", "inbox", "net traffic", "a/b", "a\\b", "..", "x:", "con", "Deleted", "50%"})
		CHECK(!MailFolders::problem(box, bad).isEmpty());
	CHECK(MailFolders::problem(box, "Skywarn 2026").isEmpty());
	QFile::remove(box + "/Net traffic/junk.b2f");
	CHECK(MailFolders::dissolve(box + "/Net traffic", box + "/deleted"));
	CHECK(MailFolders::own(box).isEmpty() && MailFolders::read(box + "/deleted").size() == 1);

	Files::write(Files::path("contacts.json"), QJsonDocument(QJsonArray {
		QJsonObject {{"name", "Net"}, {"address", "K1AAA, K2BBB"}},
		QJsonObject {{"name", "Ann"}, {"address", "ann@example.com"}}}));
	auto to = [](const char *s) { return AddressBook::addresses(s).join(' '); };
	CHECK(to("n0call; W1AW") == "n0call W1AW");
	CHECK(to("Net") == "K1AAA K2BBB");
	CHECK(to("W1AW, Net <K1AAA, K2BBB>, ann") == "W1AW K1AAA K2BBB ann@example.com");
	CHECK(to("k1aaa, net") == "k1aaa K2BBB");
	CHECK(to(" , ") == "");

	double lat, lon;
	CHECK(parsePlace("CN87uo", &lat, &lon) && qAbs(lat - 47.604) < 0.001 && qAbs(lon + 122.292) < 0.001);
	CHECK(parsePlace("47.61, -122.33", &lat, &lon) && lat == 47.61 && lon == -122.33);
	CHECK(!parsePlace("CN8", &lat, &lon) && !parsePlace("95, 10", &lat, &lon) && !parsePlace("", &lat, &lon));
	CHECK(RequestDialog::gribRequest(47.6, -122.3, 5, "1", 2, {"WIND", "PRMSL"})
	      == "send gfs:53N,43N,129W,115W|1,1|0,6..48|WIND,PRMSL");
	CHECK(RequestDialog::gribRequest(-1, 179, 3, "0.5", 1, {"WIND"}) == "send gfs:2N,4S,176E,178W|0.5,0.5|0,6..24|WIND");

	/* The folder of the app's earlier name. */
	const QString older = tmp.path() + "/older", newer = tmp.path() + "/newer";
	CHECK(Files::adopt(older, newer) == Files::Adopt::Ready && !QFile::exists(newer));
	write(older + "/settings.json", "old");
	write(older + "/recordings/a.wav", "a");
	{
		QLockFile running(older + "/running.lock");
		CHECK(running.tryLock());
		CHECK(Files::adopt(older, newer) == Files::Adopt::Busy && QFile::exists(older + "/settings.json"));
	}
	write(newer + "/other", "x");
	CHECK(Files::adopt(older, newer) == Files::Adopt::Failed && QFile::exists(older + "/settings.json"));
	QFile::remove(newer + "/other");
	CHECK(Files::adopt(older, newer) == Files::Adopt::Ready && !QFile::exists(older));
	CHECK(QFile::exists(newer + "/settings.json") && QFile::exists(newer + "/recordings/a.wav"));
	write(older + "/settings.json", "older still");   /* Settings here are never replaced. */
	CHECK(Files::adopt(older, newer) == Files::Adopt::Ready && QFile::exists(older + "/settings.json"));

	std::printf(failures ? "%d checks failed\n" : "all checks passed\n", failures);
	return failures != 0;
}
