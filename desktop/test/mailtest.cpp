/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
/* Checks the parts of the app that work without Pat or a window.
 * cmake -DBUILD_TESTING=ON, then ctest. */
#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QTimeZone>
#include <cstdio>

#include "addressbook.h"
#include "appversion.h"
#include "devices.h"
#include "gateways.h"
#include "grib.h"
#include "heard.h"
#include "redact.h"
#include "signalreport.h"
#include "mailfolders.h"
#include "patclient.h"
#include "projection.h"
#include "requestdialog.h"
#include "settings.h"
#include "updates.h"

static int failures;
#define CHECK(x) do { if (!(x)) { failures++; std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

static void write(const QString &path, const QByteArray &data)
{
	QDir().mkpath(QFileInfo(path).path());
	QFile f(path);
	if (f.open(QIODevice::WriteOnly))
		f.write(data);
}

/* Headers as Pat and Winlink Express write them. */
static const QByteArray kHeader =
	"Mid: ABC123DEF456\r\nBody: 5\r\nCc: W1AW\r\nDate: 2026/12/27 04:05\r\n"
	"File: 120 RMS_Express_Form_X.xml\r\nFrom: SMTP:a.b@example.com\r\nSubject: =?utf-8?q?caf=C3=A9_net?= =?UTF-8?B?w7g=?=\r\n"
	"To: N0CALL\r\nTo: SMTP:x@example.com\r\nX-Unread: true\r\n\r\n";

static void testHeaders()
{
	MailMessage m = MailFolders::parseHeader(kHeader);
	CHECK(m.mid == "ABC123DEF456");
	CHECK(m.from == "a.b@example.com");
	CHECK(m.to == QStringList({"N0CALL", "x@example.com"}));
	CHECK(m.cc == QStringList({"W1AW"}));
	CHECK(m.subject == QString::fromUtf8("caf\xc3\xa9 net\xc3\xb8"));
	CHECK(m.date.toUTC().toString("yyyy-MM-dd HH:mm") == "2026-12-27 04:05");
	CHECK(m.unread && !m.peerToPeer);
	CHECK(m.files.size() == 1 && m.files[0].size == 120 && m.files[0].name == "RMS_Express_Form_X.xml");
	CHECK(MailFolders::parseHeader("nonsense\r\n").mid.isEmpty());
}

static void testFolders(const QString &dir)
{
	const QString box = dir + "/mail";
	for (const char *d : {"in", "out", "sent", "archive", "deleted", "Net traffic", ".git"})
		QDir().mkpath(box + '/' + d);
	write(box + "/Net traffic/ABC123DEF456.b2f", kHeader + "hello\r\n");
	write(box + "/Net traffic/junk.b2f", "junk");
	CHECK(MailFolders::own(box) == QStringList({"Net traffic"}));
	CHECK(MailFolders::read(box + "/Net traffic").size() == 1);
	for (const char *bad : {"", "IN", "inbox", "net traffic", "a/b", "a\\b", "..", "x:", "con", "Deleted", "50%"})
		CHECK(!MailFolders::problem(box, bad).isEmpty());
	CHECK(MailFolders::problem(box, "Skywarn 2026").isEmpty());
	QFile::remove(box + "/Net traffic/junk.b2f");
	CHECK(MailFolders::dissolve(box + "/Net traffic", box + "/deleted"));
	CHECK(MailFolders::own(box).isEmpty() && MailFolders::read(box + "/deleted").size() == 1);
}

static void testAddressBook()
{
	Files::write(Files::path("contacts.json"), QJsonDocument(QJsonArray {
		QJsonObject {{"name", "Net"}, {"address", "K1AAA, K2BBB"}},
		QJsonObject {{"name", "Ann"}, {"address", "ann@example.com"}}}));
	auto to = [](const char *s) { return AddressBook::addresses(s).join(' '); };
	CHECK(to("n0call; W1AW") == "n0call W1AW");
	CHECK(to("Net") == "K1AAA K2BBB");
	CHECK(to("W1AW, Net <K1AAA, K2BBB>, ann") == "W1AW K1AAA K2BBB ann@example.com");
	CHECK(to("k1aaa, net") == "k1aaa K2BBB");
	CHECK(to(" , ") == "");
}

static void testPlaces()
{
	double lat, lon;
	CHECK(parsePlace("CN87uo", &lat, &lon) && qAbs(lat - 47.604) < 0.001 && qAbs(lon + 122.292) < 0.001);
	CHECK(parsePlace("47.61, -122.33", &lat, &lon) && lat == 47.61 && lon == -122.33);
	CHECK(!parsePlace("CN8", &lat, &lon) && !parsePlace("95, 10", &lat, &lon) && !parsePlace("", &lat, &lon));
	CHECK(parsePlace("CN87uo12", &lat, &lon) && qAbs(lat - 47.59375) < 1e-6 && qAbs(lon + 122.320833) < 1e-6);
	CHECK(parsePlace("47.61 -122.33", &lat, &lon) && lat == 47.61 && lon == -122.33);
	CHECK(parsePlace("47 36.6 N, 122 19.8 W", &lat, &lon) && qAbs(lat - 47.61) < 1e-9 && qAbs(lon + 122.33) < 1e-9);
	CHECK(!parsePlace("CN87uo1", &lat, &lon) && !parsePlace("1,2,3", &lat, &lon));
}

static void testCoordinates()
{
	double v;
	for (const char *same : {"47.61", "+47.61", "N47.61", "47-36.6N", "47 36.6", "47\u00b0 36' 36\" N", "47:36:36n"})
		CHECK(parseCoordinate(QString::fromUtf8(same), true, &v) && qAbs(v - 47.61) < 1e-9);
	CHECK(parseCoordinate("-122 19.8", false, &v) && qAbs(v + 122.33) < 1e-9);
	CHECK(parseCoordinate("0-06.0S", true, &v) && qAbs(v + 0.1) < 1e-9);
	for (const char *bad : {"", "N", "91", "47 60", "47.5 30", "-47 S", "47 E", "N 47 N", "47,6", "4a"})
		CHECK(!parseCoordinate(bad, true, &v));
	CHECK(!parseCoordinate("180.1", false, &v) && parseCoordinate("180", false, &v));
	CHECK(coordinateText(-47.61, true) == QString::fromUtf8("47\u00b0 36.6000' S"));
	CHECK(coordinateText(46.99999999, false) == QString::fromUtf8("47\u00b0 0.0000' E"));
	CHECK(reportable(46.99999999) == 47);
}

/* Position reports, as Pat 1.1.0 stores them. */
static void testPositionReports(const QString &dir)
{
	auto report = [](const char *mid, const char *date, const char *comment) {
		const QByteArray body = QByteArray("DATE: ") + date + "\r\nLATITUDE: 47-36.6000N\r\n"
			"LONGITUDE: 122-19.8000W\r\n" + (*comment ? QByteArray("COMMENT: ") + comment + "\r\n" : QByteArray());
		return QByteArray("Mid: ") + mid + "\r\nBody: " + QByteArray::number(body.size())
			+ "\r\nDate: 2026/12/28 15:00\r\nFrom: N0CALL\r\nMbo: N0CALL\r\n"
			  "Subject: POSITION REPORT\r\nTo: QTH\r\nType: Position Report\r\n\r\n" + body + "\r\n";
	};
	PositionReport p;
	CHECK(PositionReport::parse(report("AAA", "2026/12/28 14:05", "At home: all well"), &p));
	CHECK(p.when.toString(Qt::ISODate) == "2026-12-28T14:05:00Z" && p.comment == "At home: all well");
	CHECK(qAbs(p.lat - 47.61) < 1e-9 && qAbs(p.lon + 122.33) < 1e-9 && !p.deletes());
	CHECK(!PositionReport::parse(kHeader + "hello\r\n", &p));
	CHECK(!PositionReport::parse(report("AAA", "yesterday", ""), &p));

	const QString d = dir + "/positions/";
	write(d + "sent/AAA.b2f", report("AAA", "2026/12/28 14:05", "one"));
	write(d + "sent/BBB.b2f", report("BBB", "2026/12/28 14:06", ""));
	write(d + "deleted/CCC.b2f", report("CCC", "2026/12/27 10:00", ""));
	write(d + "sent/CCD.b2f", report("CCD", "2026/12/27 10:00", "DELETE"));
	write(d + "out/BBD.b2f", report("BBD", "2026/12/28 14:06", "DELETE"));
	write(d + "out/EEE.b2f", report("EEE", "2026/12/28 15:00", "two"));
	QStringList got;
	for (const PositionReport &r : PositionReport::find(d + "out", {d + "sent", d + "deleted"}))
		got << r.mid + QString::number(r.state);
	CHECK(got == QStringList({"EEE0", "BBB2", "AAA1", "CCC3"}));
}

static void testGribRequests()
{
	CHECK(RequestDialog::gribRequest(47.6, -122.3, 5, "1", 2, {"WIND", "PRMSL"})
	      == "send gfs:53N,43N,129W,115W|1,1|0,6..48|WIND,PRMSL");
	CHECK(RequestDialog::gribRequest(-1, 179, 3, "0.5", 1, {"WIND"}) == "send gfs:2N,4S,176E,178W|0.5,0.5|0,6..24|WIND");
}

/* Passwords, and what is sent in their place, stay out of the logs. */
static void testRedaction()
{
	const QStringList secret {"S3cret/pw"};
	CHECK(redacted("login S3cret/pw now", secret) == "login ******** now");
	CHECK(redacted("telnet://X:s3cret%2fPW@host", secret) == "telnet://X:********@host");
	CHECK(redacted(";PQ: 12345678", secret) == ";PQ: 12345678");
	CHECK(redacted(">;PR: 72768415", {}) == ">;PR: ********");
	CHECK(redacted(";FW: N0AAA N0BBB|72768415", {}) == ";FW: N0AAA N0BBB|********");
	CHECK(redacted("[Pat-1.1.0-B2FHMG$]", {""}) == "[Pat-1.1.0-B2FHMG$]");
}

/* How well each side hears the other. */
static void testSignalReport()
{
	SignalReport s;
	const QDateTime now = QDateTime::currentDateTime();
	auto add = [&s, &now](int type, FrameRecord::Direction d, int sn = 0) {
		s.add(FrameRecord {quint8(type), d, qint16(sn), -1}, now);
	};
	auto here = [&add](int read, int missed) {
		for (int i = 0; i < read + missed; i++)
			add(0x50, i < read ? FrameRecord::Received : FrameRecord::Unreadable, 9);
	};
	auto there = [&add](int answer, int times) {
		for (int i = 0; i < times; i++) {
			add(0x50, FrameRecord::Sent);
			if (answer >= 0)
				add(answer, FrameRecord::Received, 9);
		}
	};
	CHECK(s.received().isEmpty() && s.reported().isEmpty() && s.old(now));
	here(0, 4);
	CHECK(s.received() == "9 dB");                  /* Too early to tell. */
	here(0, 1);
	CHECK(s.received() == "9 dB, not readable");
	here(3, 0);
	CHECK(s.received() == "9 dB, readable");
	here(10, 6);
	CHECK(s.received() == "9 dB, readable");
	here(0, 1);
	CHECK(s.received() == "9 dB, not readable");
	add(0x24, FrameRecord::Sent);
	add(0xFF, FrameRecord::Received, 9);
	CHECK(s.reported().isEmpty());                  /* Not about data. */
	there(0xF4, 1);
	CHECK(s.reported() == "readable");
	there(0x00, 3);
	CHECK(s.reported() == "readable");
	there(0x00, 1);
	CHECK(s.reported() == "not readable");
	there(0xF4, 10);
	there(-1, 7);                                   /* Nothing comes back. */
	CHECK(s.reported() == "readable");
	add(0x50, FrameRecord::Sent);
	CHECK(s.reported() == "not readable");
	CHECK(!s.old(now.addSecs(59)) && s.old(now.addSecs(61)));
	s.add(HeardFrame {0x50, 7, 4, {}, {}}, now);
	CHECK(s.received() == "4 dB" && s.reported().isEmpty());
}

/* Who is on the frequency: a call, its session, the hang-up, the ID. */
static void testHeard()
{
	const QDateTime t0(QDate(2026, 12, 27), QTime(14, 30));
	Heard h;
	auto hear = [&h, &t0](int s, int type, int session, const char *from = "", const char *to = "") {
		h.add({quint8(type), quint8(session), 10, from, to}, t0.addSecs(s));
	};
	auto says = [&h, &t0](int s) { return h.text(t0.addSecs(s), "W1ME"); };
	CHECK(says(0).isEmpty());
	hear(0, 0x32, 0x2a, "N0AAA", "N0BBB");
	CHECK(says(1) == "N0AAA is calling N0BBB");
	CHECK(says(60) == "Heard at 14:30: N0AAA calling N0BBB");
	hear(3, 0x3a, 0x2a);
	hear(5, 0x24, 0x77);        /* Misread: another number, once. */
	CHECK(says(6) == "N0AAA and N0BBB are in contact");
	hear(40, 0x29, 0x2a);
	hear(41, 0x2c, 0x2a);
	hear(45, 0x30, 0xff, "N0BBB");
	CHECK(says(46) == "Heard at 14:30: N0AAA with N0BBB");
	CHECK(h.history(t0.addSecs(46)) == "14:30  N0AAA with N0BBB");
	CHECK(says(45 + 31 * 60).isEmpty());
	h.clear();
	/* Joined halfway: nobody has a name until the IDs. */
	hear(0, 0x24, 0x2a);
	CHECK(says(0).isEmpty());
	hear(2, 0xe0, 0x2a);
	CHECK(says(2) == "Two stations are in contact");
	hear(4, 0x30, 0xff, "N0BBB");
	CHECK(says(4) == "N0BBB is in contact");
	hear(6, 0x30, 0xff, "N0AAA");
	CHECK(says(6) == "N0BBB and N0AAA are in contact");
	h.clear();
	hear(0, 0x32, 0x10, "N0AAA", "W1ME");
	CHECK(says(0) == "N0AAA is calling you");
	h.clear();
	hear(0, 0x30, 0xff, "N0CCC");
	CHECK(says(0) == "Heard at 14:30: N0CCC");
}

/* Why the far end ended a session. The first is a real one that faded out. */
static void testReasons()
{
	const auto reason = [](const QStringList &log) {
		QString r;
		for (const QString &l : log)
			PatClient::followReason(l, &r);
		return r;
	};
	CHECK(reason({"2026/12/28 12:08:17 Connected to N0AAA-10 (ardop)", "*** N0CALL Connected to CMS",
		      "[WL2K-5.0-B2FWIHJM$]", "CMS via N0AAA >", ">FC EM ABC123DEF456 289 236 0", ">F> 6D",
		      "2026/12/28 12:11:58 Exchange failed: connection lost"}).isEmpty());
	CHECK(reason({"*** N0CALL Connected to CMS", "2026/12/28 12:11:58 Exchange failed: connection lost"}).isEmpty());
	CHECK(reason({"*** N0CALL Connected to CMS", "** [1] Unknown callsign - Disconnecting (1.2.3.4)", ">FQ",
		      "2026/12/28 12:11:58 Exchange failed: Got error from CMS: "}) == "Unknown callsign - Disconnecting");
	CHECK(reason({"*** The gateway is slow today", "CMS via N0AAA >"}).isEmpty());
}

static void testGridSquares()
{
	const Propagation::Place hartford = Propagation::fromLocator("FN31pr");
	CHECK(std::abs(hartford.lat - 41.729) < 0.001 && std::abs(hartford.lon + 72.708) < 0.001);
	CHECK(Propagation::fromLocator("FN31").lat == 41.5 && Propagation::fromLocator("FN31").lon == -73);
	CHECK(!Propagation::fromLocator("ZZ99").valid);
}

/* Distance and direction on the map. */
static void testMap()
{
	const auto near = [](const QPointF &a, const QPointF &b) { return std::hypot(a.x() - b.x(), a.y() - b.y()) < 1; };
	const Projection map({40, -75, true});
	const double degree = Projection::kFarthest / 180;
	CHECK(near(map(40, -75), {0, 0}));
	CHECK(near(map(50, -75), {0, -10 * degree}));
	CHECK(near(map(90, 12), {0, -50 * degree}));
	/* The far side of the world is the edge, on every side. */
	CHECK(std::abs(std::hypot(map(-40, 104.99).x(), map(-40, 104.99).y()) - Projection::kFarthest) < 2);
	for (const Propagation::Place &p : {Propagation::Place {40, -75}, {51.5, 0}, {-33, 151}, {89, 170}}) {
		const Propagation::Place back = map.place(map(p.lat, p.lon));
		CHECK(std::abs(back.lat - p.lat) < 1e-6 && std::abs(back.lon - p.lon) < 1e-6);
	}
	/* London, worked out by hand. */
	CHECK(near(map(51.5, 0), Projection::at(50.485, 5694.2)));
	CHECK(near(Projection({0, 0, true})(0, 30), Projection::at(90, 30 * degree)));
}

/* A GRIB message on a grid of 3 by 2 points, 40 to 41 N and 179 E to 179 W, 6 hours after
 * noon UTC on December 29, 2026. Its values are bytes, from the north west corner on. */
static QByteArray gribMessage(int parameter, int levelType, const QByteArray &reference, const QByteArray &values,
			      const QByteArray &missing = {})
{
	QByteArray product = QByteArray::fromHex("00001c020760ff8000000000" "1a0c1d0c000106000000000015000000");
	product[7] = char(missing.isEmpty() ? 0x80 : 0xc0);
	product[8] = char(parameter);
	product[9] = char(levelType);
	/* Scans from the north. 179000 and -179000 thousandths, the second with the sign bit. */
	const QByteArray grid = QByteArray::fromHex("00002000ff0000030002" "00a02802bb3880" "009c4082bb38" "03e803e80000000000");
	QByteArray data = QByteArray::fromHex("0000000000" "00") + reference + char(8) + values;
	data[2] = char(data.size());
	QByteArray all = product + grid + missing + data + "7777";
	QByteArray length(3, 0);
	length[1] = char((all.size() + 8) >> 8);
	length[2] = char(all.size() + 8);
	return "GRIB" + length + char(1) + all;
}

static void testGrib()
{
	const auto near = [](double a, double b) { return std::abs(a - b) < 0.01; };
	CHECK(Grib::isGrib("gfs20261229212703125.GRB") && Grib::isGrib("a.grib") && !Grib::isGrib("grb.txt"));

	const QByteArray zero = QByteArray::fromHex("00000000");
	const QByteArray thousand = QByteArray::fromHex("45186a00");      /* 100000 as an IBM number. */
	const QByteArray east = gribMessage(33, 105, zero, QByteArray::fromHex("0a0a0a000000"));
	const QByteArray north = gribMessage(34, 105, zero, QByteArray::fromHex("0000000a0a0a"));
	const QByteArray pressure = gribMessage(2, 102, thousand, QByteArray::fromHex("00648064c800"));
	Grib::Forecast f;
	/* What comes between messages, or isn't known, is passed over. */
	CHECK(Grib::read("junk" + east + "GRIB" + north + gribMessage(7, 100, zero, QByteArray(6, 1)) + pressure, &f) == Grib::Result::Ok);
	CHECK(f.noaa && f.run == QDateTime(QDate(2026, 12, 29), QTime(12, 0), QTimeZone::utc()));
	CHECK(f.times.size() == 1 && f.times.firstKey() == f.run.addSecs(6 * 3600));
	CHECK(f.times.first().size() == 3 && !f.has(Grib::Rain));
	const QDateTime when = f.nearest(f.run);
	/* Blowing to the east is from the west, and to the north from the south. */
	CHECK(near(f.read(when, 41, 179).wind, 10) && near(f.read(when, 41, 179).from, 270));
	CHECK(near(f.read(when, 40, -179).from, 180));
	CHECK(near(f.read(when, 40.5, 180).from, 225));
	CHECK(near(f.read(when, 41, 180).pressure, 1001) && near(f.read(when, 40, 180).pressure, 1002));
	CHECK(near(f.read(when, 40.5, -180).pressure, 1001.5));
	CHECK(std::isnan(f.read(when, 42, 180).pressure) && std::isnan(f.read(when, 40.5, 178).pressure));
	CHECK(std::isnan(f.read(when, 40.5, 180).rain));
	const Grib::Grid g = f.times.first()[Grib::Pressure], fine = g.finer(4);
	CHECK(fine.nx == 9 && fine.ny == 5 && near(fine.at(4, 0), g.at(1, 0)) && near(fine.at(8, 4), g.at(2, 1)));

	/* Waves have no values on land: here the two points in the north west. */
	const QByteArray land = QByteArray::fromHex("000007" "02" "0000" "3c");
	CHECK(Grib::read(gribMessage(100, 1, zero, QByteArray::fromHex("03040506"), land), &f) == Grib::Result::Ok);
	CHECK(near(f.read(when, 41, -179).waves, 3) && near(f.read(when, 40, 179).waves, 4));
	CHECK(std::isnan(f.read(when, 41, 179).waves));

	/* Damaged files. */
	CHECK(Grib::read({}, &f) == Grib::Result::Unreadable);
	CHECK(Grib::read(east.left(60), &f) == Grib::Result::Unreadable);
	CHECK(Grib::read(gribMessage(33, 105, zero, QByteArray(5, 1)), &f) == Grib::Result::Unreadable);
	CHECK(Grib::read(QByteArray::fromHex("4752494200000002") + QByteArray(20, 0), &f) == Grib::Result::Edition2);
	for (qsizetype i = 0; i < pressure.size(); i++)
		for (int b = 0; b < 256; b++) {
			QByteArray broken = pressure;
			broken[i] = char(b);
			if (Grib::read(broken, &f) == Grib::Result::Ok)
				f.read(f.times.firstKey(), 40.5, 180);
		}
}

static void testVersion()
{
	const AppVersion release = AppVersion::read("0.6.0");
	const AppVersion rc = AppVersion::read("0.6.0-rc.1");
	const AppVersion dev = AppVersion::read("0.6.0-dev+1a2b3c4");
	CHECK(release.finished() && release.title() == "Post73" && release.about().isEmpty());
	CHECK(!rc.finished() && !rc.development() && rc.stage == "rc.1");
	CHECK(rc.title() == "Post73 0.6.0-rc.1" && rc.about().contains("release candidate"));
	CHECK(!dev.finished() && dev.development());
	CHECK(dev.title() == "Post73 0.6.0-dev+1a2b3c4" && dev.about().contains("development build"));
	CHECK(rc.number == release.number && dev.number == release.number);
	CHECK(AppVersion::read("0.6.0-dev").development() && !AppVersion::read("0.6.0-beta.1").finished());
	CHECK(!AppVersion::own().number.isNull());
}

static void testUpdates()
{
	const Release r = Release::read(R"({"version": "0.6.0", "url": "https://example.com/v0.6.0", "summary": " New ", "x": 1})");
	CHECK(r.version == "0.6.0" && r.url == QUrl("https://example.com/v0.6.0") && r.summary == "New");
	CHECK(r.newerThan("0.5.0") && r.newerThan("0.5.10") && !r.newerThan("0.6.0") && !r.newerThan("0.10.0"));
	CHECK(r.newerThan("0.6.0-rc.1") && r.newerThan("0.6.0-dev+1a2b3c4") && r.newerThan("0.5.0-rc.2"));
	CHECK(!r.newerThan("0.6.1-rc.1") && !r.newerThan("0.7.0-dev"));
	CHECK(!r.newerThan("0.6") && !r.newerThan("1.0.0"));
	const QByteArray form = R"({"version": "%1", "url": "%2"})";
	const auto read = [&form](const QByteArray &version, const QByteArray &url) {
		return Release::read(QByteArray(form).replace("%1", version).replace("%2", url)).version;
	};
	CHECK(read("0.6.0", "https://example.com/") == "0.6.0");
	for (const char *version : {"", "v0.6.0", "0.6.0-rc.1", "0.6.0-dev", "0.6.0-", "latest"})
		CHECK(read(version, "https://example.com/").isEmpty());
	for (const char *url : {"", "http://example.com/", "file:///C:/x.exe", "https://", "x"})
		CHECK(read("0.6.0", url).isEmpty());
	for (const char *json : {"", "<html>", "[]", "{}", R"({"version": 6})"})
		CHECK(Release::read(json).version.isEmpty());
}

/* What Post73 records from beside a separate modem, for the waterfall. */
static void testListening()
{
	Settings s;
	CHECK(!s.listens());                       /* ARDOP hears for itself. */
	s.audioIn = "radio";
	s.packetIn = "plughw:CARD=CODEC,DEV=0";
	s.packetInName = "USB Audio CODEC";
	s.modem = Settings::Modem::Data2G;
	CHECK(s.listens() && s.listenDevice() == "radio" && s.listensBeside(s.modem));
	s.modem = Settings::Modem::Mercury;        /* It needs the same device anyway. */
	CHECK(s.listens() && s.listenDevice() == "radio" && !s.listensBeside(s.modem));
	s.modem = Settings::Modem::Packet;
#ifdef Q_OS_WIN
	CHECK(s.listenDevice() == s.packetInName && Settings::canShare(s.listenDevice()));
#else
	CHECK(s.listenDevice() == s.packetIn && !Settings::canShare(s.packetIn) && Settings::canShare("default"));
#endif
	s.listen = false;
	CHECK(!s.listens());
	s.save();
	CHECK(!Settings::load().listen);
}

static void testPacketSettings()
{
	Settings s;
	s.callsign = "N0CALL-7";
	s.modem = Settings::Modem::Packet;
	s.modems << s.modem;
	s.packetIn = "Microphone (USB \"Audio\" CODEC";
	s.packetOut = "plughw:CARD=CODEC,DEV=0";
	s.packetPtt = Settings::PacketPtt::Rts;
	s.packetSerial = "COM12";
	s.packetBaud = 9600;
	s.packetDelay = 500;
	const QStringList l = s.direwolfConfig(8010).split('\n');
	CHECK(l.contains("ADEVICE \"Microphone (USB \"\"Audio\"\" CODEC\" \"plughw:CARD=CODEC,DEV=0\""));
	CHECK(l.contains("MYCALL N0CALL-7") && l.contains("MODEM 9600") && l.contains("TXDELAY 50"));
	CHECK(l.contains("PTT \"COM12\" RTS") && l.contains("AGWPORT 8010") && l.contains("KISSPORT 0"));
	s.packetPtt = Settings::PacketPtt::Vox;
	CHECK(!s.direwolfConfig(8010).contains("PTT"));

	s.save();
	const Settings back = Settings::load();
	CHECK(back.packet() && back.packetSerial == "COM12" && back.packetBaud == 9600 && back.packetDelay == 500);
	CHECK(back.packetIn == s.packetIn && back.packetPtt == Settings::PacketPtt::Vox && back.startsDirewolf());
}

static void testModems()
{
	using Modem = Settings::Modem;
	const auto read = [](const char *json) {
		Files::write(Files::path("settings.json"), QJsonDocument::fromJson(json));
		return Settings::load();
	};
	/* Someone new, and settings from before modems could be turned on and off. */
	CHECK(read("{}").modem == Modem::Ardop && read("{}").modems == QList {Modem::Ardop});
	Settings s = read(R"({"modem": "data2g", "modem_host": "10.0.0.2", "modem_port": 8400, "packet_port": 8001})");
	CHECK(s.modem == Modem::Data2G && s.modems == QList({Modem::Ardop, Modem::Data2G}));
	CHECK(s.data2gAt.host == "10.0.0.2" && s.data2gAt.port == 8400 && s.modemAddress().port == 8400);
	CHECK(s.varaAt.host == "127.0.0.1" && s.mercuryAt.port == 8300 && s.packetAt.port == 8001);

	/* Each keeps its own address, and ARDOP can be off. */
	s.modems = {Modem::Packet, Modem::Vara};
	s.modem = Modem::Packet;
	s.varaAt.port = 8500;
	s.save();
	s = Settings::load();
	CHECK(s.modem == Modem::Packet && s.modems == QList({Modem::Vara, Modem::Packet}));
	CHECK(s.data2gAt.port == 8400 && s.varaAt.port == 8500 && s.modemAddress().port == 8001);

	/* The one in use is always one that is on. */
	CHECK(read(R"({"modem": "mercury", "modems": ["packet", "nonsense"]})").modem == Modem::Packet);
	CHECK(read(R"({"modem": "mercury", "modems": []})").modem == Modem::Ardop);
}

/* As Pat lists them. */
static void testPacketGateways()
{
	const QByteArray list = R"([
		{"callsign":"W1AAA-10","distance":12,"azimuth":90,"modes":"Packet 1200","freq":{"hz":145010000},"url":"ax25:///W1AAA-10?freq=145010"},
		{"callsign":"W1BBB-10","distance":20,"azimuth":10,"modes":"Packet 1200","freq":{"hz":145010000},"url":"ax25:///W1BBB-10?freq=145010"},
		{"callsign":"W1CCC-10","distance":5,"azimuth":10,"modes":"Packet 1200","freq":{"hz":145050000},"url":"ax25:///W1CCC-10?freq=145050"},
		{"callsign":"W1DDD-10","distance":5,"azimuth":10,"modes":"Packet 9600","freq":{"hz":440950000},"url":"ax25:///W1DDD-10?freq=440950"},
		{"callsign":"W1EEE","distance":5,"azimuth":10,"modes":"Robust Packet","freq":{"hz":10147300},"url":"ax25:///W1EEE?freq=10147.3"}])";
	Settings s;
	s.locator = "FN31";
	s.modem = Settings::Modem::Packet;
	const QList<Gateway> slow = Gateway::listFromPat(list, s);
	CHECK(slow.size() == 3);
	CHECK(slow[0].url(3) == "ax25:///W1AAA-10" && slow[0].band() == "2" && slow[0].bandwidth == 1200);
	CHECK(slow[0].label() == "W1AAA-10 on 145.010.000, 1200 baud");
	/* Nobody is there to tune the radio, so only those on the same frequency. */
	int closed = 0;
	s.anyBand = true;
	const QList<Gateway> next = gatewaysToTry(slow, slow[0], s, GatewayLog(), QDateTime::currentDateTime(), &closed);
	CHECK(next.size() == 1 && next[0].call == "W1BBB-10");
	s.packetBaud = 9600;
	const QList<Gateway> fast = Gateway::listFromPat(list, s);
	CHECK(fast.size() == 1 && fast[0].band() == "70cm");
}

static void testAlsaDevices()
{
	const Devices::Audio a = Devices::parseAlsa(
		" 0 [PCH            ]: HDA-Intel - HDA Intel PCH\n"
		"                      HDA Intel PCH at 0xf7210000 irq 130\n"
		" 2 [CODEC          ]: USB-Audio - USB Audio CODEC\n"
		"                      Burr-Brown from TI USB Audio CODEC at usb-0000:00:14.0-2, full speed\n",
		"00-00: ALC892 Analog : ALC892 Analog : playback 1 : capture 1\n"
		"00-03: HDMI 0 : HDMI 0 : playback 1\n"
		"02-00: USB Audio : USB Audio : playback 1 : capture 1\n");
	CHECK(a.inputs.size() == 3 && a.outputs.size() == 4);
	CHECK(a.inputs[1].id == "plughw:CARD=CODEC,DEV=0" && a.inputs[1].name == "USB Audio CODEC");
	CHECK(a.outputs[1].id == "plughw:CARD=PCH,DEV=3" && a.outputs[1].name == "HDA Intel PCH, HDMI 0");
	CHECK(a.inputs.last().id == "default" && Devices::parseAlsa({}, {}).inputs.size() == 1);
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	QTemporaryDir tmp;
	Files::setDataDir(tmp.path());

	testHeaders();
	testFolders(tmp.path());
	testAddressBook();
	testPlaces();
	testCoordinates();
	testPositionReports(tmp.path());
	testGribRequests();
	testRedaction();
	testSignalReport();
	testHeard();
	testReasons();
	testGridSquares();
	testMap();
	testGrib();
	testVersion();
	testUpdates();
	testListening();
	testPacketSettings();
	testModems();
	testPacketGateways();
	testAlsaDevices();

	std::printf(failures ? "%d checks failed\n" : "all checks passed\n", failures);
	return failures != 0;
}
