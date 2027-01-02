/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "station.h"
#include "devices.h"
#include "redact.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QNetworkProxy>
#include <QRandomGenerator>
#include <QSettings>
#include <QStandardPaths>
#include <QTcpServer>
#include <utility>

#ifdef Q_OS_WIN
#include <windows.h>
#elif defined(Q_OS_LINUX)
#include <csignal>
#include <sys/prctl.h>
#endif

namespace {
constexpr int kModemRetryMs = 4000;
constexpr int kExternalRetryMs = 5000;
constexpr int kListenRetryMs = 10000;
constexpr int kLookMs = 2000;
constexpr int kTuneMs = 8000;
constexpr int kSettleMs = 2500;
constexpr int kModemSilentMs = 20000;
constexpr int kModemStopMs = 6000;   /* It may be waiting for the radio to confirm unkeying. */

/* Pat must not outlive the app: nobody would know it was there. The modem gets
 * --parent instead, because it has a radio to unkey first. */
void tieToThisProcess(QProcess *p)
{
#ifdef Q_OS_WIN
	QObject::connect(p, &QProcess::started, p, [p] {
		static HANDLE job = [] {
			HANDLE j = CreateJobObjectW(nullptr, nullptr);
			JOBOBJECT_EXTENDED_LIMIT_INFORMATION i = {};
			i.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
			SetInformationJobObject(j, JobObjectExtendedLimitInformation, &i, sizeof i);
			return j;
		}();
		HANDLE h = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE,
				       DWORD(p->processId()));
		if (h) {
			AssignProcessToJobObject(job, h);
			CloseHandle(h);
		}
	});
#elif defined(Q_OS_LINUX)
	p->setChildProcessModifier([] { prctl(PR_SET_PDEATHSIG, SIGTERM); });
#else
	Q_UNUSED(p);
#endif
}

QString patDefaultConfig()
{
#ifdef Q_OS_WIN
	return qEnvironmentVariable("LOCALAPPDATA") + "/pat/config.json";
#else
	return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
	       + "/pat/config.json";
#endif
}

/* The same folder a separate copy of Pat uses, so its mail shows up here. */
QString patDefaultMailbox()
{
	return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
	       + "/pat/mailbox";
}
}

Station::Station(QObject *parent) : QObject(parent), m_log(Files::path("modem.log")),
	m_mercuryLog(Files::path("mercury.log"))
{
	m_mailbox = Files::isolated() ? Files::path("mailbox") : patDefaultMailbox();

	connectModem();
	connectPat();
	connectExternal();
	connectLook();
	connectRig();
	connectListener();
}

void Station::connectModem()
{
	m_modem.setProcessChannelMode(QProcess::MergedChannels);
	connect(&m_modem, &QProcess::readyRead, this, &Station::readModem);
	connect(&m_modem, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
		if (e == QProcess::FailedToStart) {
			m_problem = tr("The modem program (ardopb) is missing. Reinstall Post73");
			emit modemDown(m_problem);
		}
	});
	connect(&m_modem, &QProcess::finished, this, [this] {
		readModem();
		m_up = false;
		m_radioUp = false;
		m_rig.abort();
		m_rigTimer.stop();
		emit frequency(0);
		if (!m_wanted)
			return;              /* Stopped on purpose. */
		if (m_problem.isEmpty())
			m_problem = tr("The modem stopped");
		emit modemDown(m_problem);
		m_modemRetry.start();
	});
	m_modemRetry.setSingleShot(true);
	m_modemRetry.setInterval(kModemRetryMs);
	connect(&m_modemRetry, &QTimer::timeout, this, &Station::startModem);
}

void Station::connectPat()
{
	tieToThisProcess(&m_pat);
	m_pat.setProcessChannelMode(QProcess::MergedChannels);
	connect(&m_pat, &QProcess::readyRead, this, &Station::readPat);
	connect(&m_pat, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
		if (e == QProcess::FailedToStart)
			emit patFailed(tr("Can't find the mail program (pat). Reinstall Post73."));
	});
	connect(&m_pat, &QProcess::finished, this, [this] {
		const bool again = std::exchange(m_patAgain, false);
		if (!m_wanted)
			return;
		if (again) {
			startPat();
			return;
		}
		if (++m_patFailures == 3)
			emit patFailed(tr("Pat keeps stopping. Check the log at %1")
					       .arg(QDir::toNativeSeparators(Files::path("pat.log"))));
		m_patRetry.start();
	});
	m_patRetry.setSingleShot(true);
	m_patRetry.setInterval(3000);
	connect(&m_patRetry, &QTimer::timeout, this, &Station::startPat);
}

void Station::readPat()
{
	m_patLine += m_pat.readAll();
	/* It passes on what the far end sends, whose lines end in CR. */
	m_patLine.replace('\r', '\n');
	for (qsizetype n; (n = m_patLine.indexOf('\n')) >= 0; m_patLine.remove(0, n + 1)) {
		QString line = QString::fromUtf8(m_patLine.left(n)).trimmed();
		static const QRegularExpression time("^\\d{4}/\\d\\d/\\d\\d \\d\\d:\\d\\d:\\d\\d ");
		line.remove(time);
		if (!line.isEmpty())
			emit logged(QStringLiteral("Pat"), redacted(line, m_secrets));   /* It keeps pat.log itself. */
	}
}

void Station::connectExternal()
{
	tieToThisProcess(&m_external);
	m_external.setProcessChannelMode(QProcess::MergedChannels);
	connect(&m_external, &QProcess::readyRead, this, &Station::readExternal);
	connect(&m_external, &QProcess::finished, this, [this] {
		if (!m_wanted)
			return;
		m_up = false;
		m_externalUp = false;
		stopListener();
		emit modemDown(m_problem.isEmpty() ? tr("%1 stopped").arg(m_settings.modemName()) : m_problem);
		m_externalRetry.start();
	});
	m_externalRetry.setSingleShot(true);
	m_externalRetry.setInterval(kExternalRetryMs);
	connect(&m_externalRetry, &QTimer::timeout, this, &Station::startExternal);
}

void Station::readExternal()
{
	while (m_external.canReadLine()) {
		const QByteArray line = m_external.readLine();
		if (m_settings.packet()) {
			readDirewolf(QString::fromLocal8Bit(line).trimmed());
			continue;
		}
		m_mercuryLog.write(line);
		emit logged(QStringLiteral("Mercury"), redacted(QString::fromLocal8Bit(line).trimmed(), m_secrets));
		if (line.contains("Audio failed to start"))
			m_problem = tr("Mercury couldn't open the radio's sound device. Check your audio settings");
	}
	m_mercuryLog.flush();
}

void Station::connectLook()
{
	/* All but Dire Wolf take one client, which is Pat. So this only connects
	 * until it has found one of them, and then leaves its port alone. */
	m_look.setProxy(QNetworkProxy::NoProxy);
	m_lookTimer.setInterval(kLookMs);
	connect(&m_lookTimer, &QTimer::timeout, this, &Station::lookForModem);
	connect(&m_look, &QTcpSocket::connected, this, [this] {
		m_look.abort();
		m_lookTimer.stop();
		m_externalUp = true;
		checkUp();
	});
	connect(&m_look, &QTcpSocket::errorOccurred, this, [this] {
		if (m_wanted && m_radioUp && !startsExternal())
			emit modemDown(tr("Couldn't reach %1 at %2:%3. Check that it's running").arg(m_settings.modemName(), externalHost())
					       .arg(modemPort()));
	});
}

void Station::connectRig()
{
	m_tuneTimer.setInterval(500);
	connect(&m_tuneTimer, &QTimer::timeout, this, &Station::tryTune);

	m_rigTimer.setInterval(1000);
	connect(&m_rigTimer, &QTimer::timeout, this, [this] {
		if (!m_radioUp)
			checkSilence();
		pollRig();
	});
	connect(&m_rig, &QTcpSocket::readyRead, this, &Station::readRig);
}

void Station::readRig()
{
	m_rigBuf += m_rig.readAll();
	int nl;
	while ((nl = m_rigBuf.indexOf('\n')) >= 0) {
		bool ok = false;
		const QByteArray line = m_rigBuf.left(nl).trimmed();
		const quint64 hz = line.toULongLong(&ok);
		m_rigBuf.remove(0, nl + 1);
		if (!ok)
			continue;
		if (hz > 0)
			rigIsUp();
		if (hz == m_tuneTo)
			m_tuneTo = 0;
		emit frequency(hz);
		if (m_tuned && hz == m_tuneHz) {
			m_tuneTimer.stop();
			/* Time for the modem to hear whether the new channel is in use. */
			QTimer::singleShot(kSettleMs, this, [done = std::exchange(m_tuned, nullptr)] { done(true); });
		}
	}
}

Station::~Station() { stop(); }

QString Station::program(const QString &name)
{
	const QDir dir(QCoreApplication::applicationDirPath());
#ifdef Q_OS_WIN
	const QString exe = name + ".exe";
#else
	const QString exe = name;
#endif
	if (QFileInfo::exists(dir.filePath(exe)))
		return dir.filePath(exe);
	/* Running from the build tree. */
	for (const char *up : {"../..", "../../.."})
		if (name == "ardopb" && QFileInfo(dir.filePath(QString(up) + '/' + exe)).isFile())
			return dir.filePath(QString(up) + '/' + exe);
	return QStandardPaths::findExecutable(name);
}

QString Station::mercury()
{
#ifdef Q_OS_WIN
	/* Where its installer says it is, or where it goes by default. */
	const QSettings installed("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
				  "{D3B073A1-C8A5-42E1-BC9B-5A3445C555DF}_is1", QSettings::Registry64Format);
	for (const QString &dir : {installed.value("InstallLocation").toString(),
				   qEnvironmentVariable("ProgramFiles") + "/MercuryHF"})
		for (const char *exe : {"mercury-ui.exe", "mercury.exe"})
			if (!dir.isEmpty() && QFileInfo::exists(QDir(dir).filePath(exe)))
				return QDir(dir).filePath(exe);
#endif
	const QString ui = QStandardPaths::findExecutable("mercury-ui");
	return ui.isEmpty() ? QStandardPaths::findExecutable("mercury") : ui;
}

QString Station::direwolf(const Settings &s)
{
	if (!s.direwolfPath.isEmpty())
		return QFileInfo(s.direwolfPath).isFile() ? s.direwolfPath : QString();
	if (const QString found = QStandardPaths::findExecutable("direwolf"); !found.isEmpty())
		return found;
#ifdef Q_OS_WIN
	/* It comes as a zip file, so it is wherever that was unpacked, often in a folder in a folder. */
	const QString home = QDir::homePath();
	for (const QString &place : {home, home + "/Downloads", home + "/Desktop", home + "/Documents",
				     QStringLiteral("C:/"), qEnvironmentVariable("ProgramFiles")})
		for (const QFileInfo &outer : QDir(place).entryInfoList({"direwolf*"}, QDir::Dirs, QDir::Name | QDir::Reversed)) {
			const QDir dir(outer.filePath());
			if (dir.exists("direwolf.exe"))
				return dir.filePath("direwolf.exe");
			for (const QString &inner : dir.entryList({"direwolf*"}, QDir::Dirs))
				if (dir.exists(inner + "/direwolf.exe"))
					return dir.filePath(inner + "/direwolf.exe");
		}
#endif
	return {};
}

QString Station::externalHost() const
{
	if (startsExternal())
		return QStringLiteral("127.0.0.1");
	return m_settings.modemAddress().host;
}

quint16 Station::modemPort() const
{
	if (startsExternal())
		return quint16(m_basePort + 5);
	return quint16(m_settings.modemAddress().port);
}

void Station::tune(quint64 hz, std::function<void(bool)> done)
{
	m_tuneTo = 0;
	m_tuneHz = hz;
	m_tuned = std::move(done);
	m_tuneUntil.setRemainingTime(kTuneMs + qMax<qint64>(0, m_idUntil.remainingTime()));
	m_tuneTimer.start();
	tryTune();
}

/* The radio refuses while it transmits, so this asks until it reads back right. */
void Station::tryTune()
{
	if (!m_tuned)
		return;
	if (m_tuneUntil.hasExpired() || !m_wanted) {
		m_tuneTimer.stop();
		std::exchange(m_tuned, nullptr)(false);
		return;
	}
	if (m_idUntil.hasExpired() && m_rig.state() == QAbstractSocket::ConnectedState)
		m_rig.write("\\set_freq " + QByteArray::number(m_tuneHz) + "\n\\get_freq\n");
}

bool Station::importFromPat(Settings *s) const
{
	if (Files::isolated())
		return false;
	const QJsonObject o = Files::read(patDefaultConfig()).object();
	const QString call = o["mycall"].toString().toUpper();
	if (!Settings::validCallsign(call))
		return false;
	s->callsign = call;
	s->locator = o["locator"].toString();
	return true;
}

bool Station::writePatConfig(const Settings &s)
{
	const QString file = Files::path("pat.json");
	QJsonObject o = Files::read(file).object();
	if (o.isEmpty() && !Files::isolated())
		o = Files::read(patDefaultConfig()).object();

	o["mycall"] = s.callsign;
	o["locator"] = s.locator;
	o["http_addr"] = QStringLiteral("127.0.0.1:%1").arg(m_patPort);
	o["auto_download_size_limit"] = s.headersFirst ? 0 : -1;
	/* A Pat set up by hand may answer calls or connect on a timer. Nothing
	 * may transmit from here unless the person pressed Connect, or turned
	 * answering on since the app started. */
	QString method = "varahf";
	if (s.modem == Settings::Modem::Ardop)
		method = "ardop";
	else if (s.packet())
		method = "ax25";
	o["listen"] = m_answering ? QJsonArray {method} : QJsonArray();
	o["schedule"] = QJsonObject();
	o["hamlib_rigs"] = QJsonObject {
		{"radio", QJsonObject {{"address", QStringLiteral("127.0.0.1:%1").arg(m_basePort + 3)},
				       {"network", "tcp"}}}};
	if (s.packet()) {
		o["hamlib_rigs"] = QJsonObject();      /* It is tuned by hand. */
		o["ax25"] = QJsonObject {{"engine", "agwpe"}, {"rig", ""}, {"beacon", QJsonObject {{"every", 0}}}};
		o["agwpe"] = QJsonObject {{"addr", QStringLiteral("%1:%2").arg(externalHost()).arg(modemPort())},
					  {"radio_port", 0}};
	}
	QJsonObject a = o["ardop"].toObject();
	a["addr"] = QStringLiteral("127.0.0.1:%1").arg(m_basePort);
	a["rig"] = "radio";
	a["ptt_ctrl"] = false;     /* The modem keys the radio itself. */
	a["beacon_interval"] = 0;
	if (!a.contains("arq_bandwidth"))
		a["arq_bandwidth"] = QJsonObject {{"Forced", false}, {"Max", 500}};
	if (a["connect_requests"].toInt() < 1)
		a["connect_requests"] = 10;
	o["ardop"] = a;
	if (s.modem != Settings::Modem::Ardop && !s.packet()) {
		o["varahf"] = QJsonObject {
			{"addr", QStringLiteral("%1:%2").arg(externalHost()).arg(modemPort())},
			{"bandwidth", 2300},
			{"rig", "radio"},
			{"ptt_ctrl", true}};
	}
	if (s.modem == Settings::Modem::Mercury) {
		/* Mercury gateways are listed apart from the others. */
		QJsonArray codes = o["service_codes"].toArray();
		if (codes.isEmpty())
			codes << "PUBLIC";
		if (!codes.contains("MERCURY"))
			codes << "MERCURY";
		o["service_codes"] = codes;
	}
	keepSecret(o["secure_login_password"].toString());
	return Files::write(file, QJsonDocument(o));
}

void Station::setPassword(const QString &password)
{
	const QString file = Files::path("pat.json");
	QJsonObject o = Files::read(file).object();
	o["secure_login_password"] = password;
	keepSecret(password);
	Files::write(file, QJsonDocument(o));
}

bool Station::hasPassword() const
{
	QJsonObject o = Files::read(Files::path("pat.json")).object();
	if (o.isEmpty() && !Files::isolated())
		o = Files::read(patDefaultConfig()).object();
	return !o["secure_login_password"].toString().isEmpty();
}

/* Four in a row for the modem (commands, data, telemetry, frequency), one for
 * Pat, and three for Mercury (commands, data, broadcast) or the first for Dire Wolf. */
bool Station::pickPorts()
{
	for (int tries = 0; tries < 60; tries++) {
		/* Not ARDOP's usual 8515: other programs look for things there, and the
		 * modem takes only one visitor at a time. Never ending in 9 either: Pat
		 * finds the data port by adding one to the last digit alone. */
		const int base = 10 * QRandomGenerator::global()->bounded(2000, 3200)
			+ QRandomGenerator::global()->bounded(9);
		QTcpServer s[8];
		bool ok = true;
		for (int i = 0; ok && i < 8; i++)
			ok = s[i].listen(QHostAddress::LocalHost, quint16(base + i));
		if (ok) {
			m_basePort = quint16(base);
			m_patPort = quint16(base + 4);
			return true;
		}
	}
	return false;
}

void Station::start(const Settings &s)
{
	stop();
	m_settings = s;
	m_radioUp = s.packet();                  /* Nothing to ask it. */
	emit frequency(0);
	m_externalUp = s.modem == Settings::Modem::Ardop;
	m_patFailures = 0;
	if (!pickPorts()) {
		emit patFailed(tr("Couldn't find enough free network ports on this computer. Try starting Post73 again."));
		return;
	}
	if (!writePatConfig(s)) {
		emit patFailed(tr("Couldn't save Pat's settings. Check that you can write to %1")
				       .arg(QDir::toNativeSeparators(Files::path(QString()))));
		return;
	}
	m_wanted = true;
	if (!m_log.isOpen())
		(void)m_log.open(QIODevice::WriteOnly | QIODevice::Truncate);
	if (!s.packet())
		startModem();
	startPat();
	if (s.modem != Settings::Modem::Ardop) {
		if (startsExternal())
			startExternal();
		else
			m_lookTimer.start();
	}
	emit started();
}

void Station::startModem()
{
	if (!m_wanted || m_modem.state() != QProcess::NotRunning)
		return;

	m_problem.clear();
	const bool ardop = m_settings.modem == Settings::Modem::Ardop;
	QStringList args {m_settings.callsign, "--rigctl", QString::number(m_basePort + 3), "--parent"};
	if (ardop)
		args << "--host" << QString::number(m_basePort)
		     << "--telemetry" << QString::number(m_basePort + 2)
		     << "--drive" << QString::number(m_settings.drive);
	else
		args << "--rig-only";
	args += m_settings.radioArgs();
	if (ardop && m_settings.record)
		args << "--log" << QDir::toNativeSeparators(Files::path("recordings"));
	if (ardop && m_settings.debugLog)
		args << "--trace";
	m_modemHeard = false;
	m_modemSince.start();
	m_modem.start(program("ardopb"), args);
	m_rigTimer.start();
}

/* The modem says when it is ready. It is also asked for the frequency, and an
 * answer counts as well, so that a lost line cannot leave the app waiting. */
void Station::rigIsUp()
{
	if (m_radioUp || m_modem.state() != QProcess::Running)
		return;
	m_radioUp = true;
	if (!m_modemHeard)
		note("The modem responded, but Post73 hasn't received any log messages from it");
	checkUp();
}

void Station::checkSilence()
{
	if (m_modemHeard || m_modem.state() != QProcess::Running)
		return;
	(void)m_modem.waitForReadyRead(0);       /* Looks in the pipe itself. */
	if (m_modemHeard || m_radioUp || m_modemSince.elapsed() < kModemSilentMs)
		return;
	note("No log messages or replies from the modem. Post73 is restarting it");
	m_problem = tr("The modem didn't start properly");
	stopModem();                             /* finished() starts it again. */
}

void Station::readModem()
{
	while (m_modem.canReadLine() || (m_modem.state() == QProcess::NotRunning
					 && m_modem.bytesAvailable())) {
		const QByteArray raw = m_modem.readLine();
		m_modemHeard = true;
		const QString line = QString::fromLocal8Bit(raw).trimmed();
		log(QStringLiteral("Modem"), line);
		if (line.startsWith("ptt: no answer from flrig"))
			m_problem = tr("flrig isn't responding at %1:%2. Check that it's running")
					    .arg(m_settings.flrigHost).arg(m_settings.flrigPort);
		else if (line.startsWith("ptt: flrig is running but"))
			m_problem = tr("flrig is running but isn't connected to your radio. Check the connection");
		else if (line.contains("cannot reach") || line.contains("not a TCI server"))
			m_problem = tr("Thetis isn't responding at %1:%2. Check the TCI server settings")
					    .arg(m_settings.tciHost).arg(m_settings.tciPort);
		else if (line.contains("never said it was"))
			m_problem = tr("Thetis responded, but the radio isn't ready");
		else if (line.startsWith("ptt: open") && line.contains("Permission denied"))
			m_problem = tr("You don't have permission to use %1. Add your account to the dialout group, then sign in again")
					    .arg(m_settings.serialPort);
		else if (line.startsWith("ptt: open"))
			m_problem = tr("Couldn't open %1. Check whether another program is using it")
					    .arg(m_settings.serialPort);
		else if (line.startsWith("ptt: no answer from") || line.startsWith("ptt: the radio did not answer"))
			m_problem = tr("The radio isn't responding. Make sure it's on and check the CAT port and speed");
		else if (line.startsWith("audio: no device called"))
			m_problem = tr("The radio's sound device isn't plugged in. Check the connection");
		else if (line.startsWith("audio: cannot") && line.contains("in use by another program"))
			m_problem = tr("Another program is using the radio's sound device. Close it, and Post73 will try again");
		else if (line.startsWith("audio: cannot"))
			m_problem = tr("Couldn't open the radio's sound device. Check whether another program is using it");
		else if (line.startsWith("fault:"))
			m_problem = tr("Post73 lost contact with the radio. Check the connection");

		if (line.contains("[host] STATUS POOR LINK"))
			emit poorLink();
		if (line.startsWith("host: listening") || line.startsWith("radio: ready"))
			rigIsUp();
	}
}

void Station::log(const QString &source, const QString &line)
{
	if (line.isEmpty())
		return;
	const QString safe = redacted(line, m_secrets);
	if (m_log.isOpen()) {
		m_log.write((QTime::currentTime().toString("HH:mm:ss ") + source.toLower() + ": " + safe + '\n').toUtf8());
		m_log.flush();
	}
	emit logged(source, safe);
}

void Station::keepSecret(const QString &password)
{
	if (!password.isEmpty() && !m_secrets.contains(password))
		m_secrets << password;
}

void Station::checkUp()
{
	if (m_up || !m_wanted || !m_radioUp || !m_externalUp)
		return;
	m_up = true;
	note(m_settings.packet() ? "Dire Wolf is running" : "The radio is connected");
	emit modemUp();
	startListener();
}

void Station::connectListener()
{
	tieToThisProcess(&m_listener);
	m_listener.setProcessChannelMode(QProcess::MergedChannels);
	connect(&m_listener, &QProcess::readyRead, this, &Station::readListener);
	connect(&m_listener, &QProcess::finished, this, [this] {
		readListener();
		if (!m_up)
			return;
		emit notListening(m_listenProblem.isEmpty() ? tr("No waterfall right now. Post73 will try again") : m_listenProblem);
		m_listenRetry.start();
	});
	m_listenRetry.setSingleShot(true);
	m_listenRetry.setInterval(kListenRetryMs);
	connect(&m_listenRetry, &QTimer::timeout, this, &Station::startListener);
}

void Station::startListener()
{
	if (!m_up || !m_settings.listens() || m_listener.state() != QProcess::NotRunning)
		return;
	const QString device = m_settings.listenDevice();
	if (device.isEmpty()) {
		emit notListening(tr("To see a waterfall, choose the radio's sound device in File > Settings"));
		return;
	}
	if (!Settings::canShare(device)) {
		/* Trying could take it from the modem while that starts again. */
		emit notListening(tr("No waterfall, because only %1 can use this sound device").arg(m_settings.modemName()));
		return;
	}
	m_listenProblem.clear();
	m_listener.start(program("ardopb"), {m_settings.callsign, "--monitor", device, "--telemetry",
					     QString::number(m_basePort + 2), "--parent"});
}

void Station::readListener()
{
	while (m_listener.canReadLine()) {
		const QString line = QString::fromLocal8Bit(m_listener.readLine()).trimmed();
		log(QStringLiteral("Waterfall"), line);
		if (line.startsWith("audio: no device called"))
			m_listenProblem = tr("No waterfall, because the radio's sound device isn't plugged in");
		else if (line.startsWith("audio: cannot"))
			m_listenProblem = tr("No waterfall, because Post73 couldn't open the radio's sound device");
	}
}

/* It has no radio to unkey, so it isn't asked first. */
void Station::stopListener()
{
	m_listenRetry.stop();
	if (m_listener.state() == QProcess::NotRunning)
		return;
	const QSignalBlocker quiet(&m_listener);
	m_listener.kill();
	m_listener.waitForFinished(1000);
}

void Station::startExternal()
{
	if (m_settings.packet())
		startDirewolf();
	else
		startMercury();
}

void Station::startDirewolf()
{
	if (!m_wanted || m_external.state() != QProcess::NotRunning)
		return;
	const QString exe = direwolf(m_settings);
	const QString file = Files::path("direwolf.conf");
	m_problem.clear();
	if (exe.isEmpty())
		m_problem = tr("Couldn't find Dire Wolf. Install it, or choose where it is in File > Settings");
	else if (m_settings.packetIn.isEmpty() || m_settings.packetOut.isEmpty())
		m_problem = tr("Choose the radio's sound devices in File > Settings");
	else if (!Devices::direwolfFinds(m_settings.packetIn, m_settings.packetOut))
		m_problem = tr("Couldn't find the radio's sound device. Check that it's plugged in");
	else if (m_settings.packetSerialPtt() && !Devices::isPort(m_settings.packetSerial))
		/* Dire Wolf would go on without keying the radio. */
		m_problem = tr("Couldn't find %1, the port that keys the radio. Check the connection").arg(m_settings.packetSerial);
	QFile f(file);
	if (m_problem.isEmpty()
	    && (!f.open(QIODevice::WriteOnly) || f.write(m_settings.direwolfConfig(modemPort()).toLocal8Bit()) < 0))
		m_problem = tr("Couldn't save Dire Wolf's settings. Check that you can write to %1")
				    .arg(QDir::toNativeSeparators(Files::path(QString())));
	f.close();
	if (!m_problem.isEmpty()) {
		emit modemDown(m_problem);
		m_externalRetry.start();
		return;
	}
	m_lookTimer.start();
	m_external.setWorkingDirectory(QFileInfo(exe).path());     /* Its zip file has its tables beside it. */
	/* No colors, and no explanations of APRS packets it happens to hear. */
	QStringList args {"-t", "0", "-q", "d", "-c", QDir::toNativeSeparators(file)};
	/* Into a pipe, it prints only once it has a few thousand letters. */
	const QString stdbuf = QStandardPaths::findExecutable("stdbuf");
	if (stdbuf.isEmpty())
		m_external.start(exe, args);
	else
		m_external.start(stdbuf, QStringList {"-oL", exe} + args);
}

void Station::restartDirewolf()
{
	if (!m_settings.startsDirewolf())
		return;
	m_problem = tr("Restarting Dire Wolf");
	stopExternal();
}

void Station::readDirewolf(const QString &line)
{
	log(QStringLiteral("Dire Wolf"), line);
	static const QRegularExpression version("^Dire Wolf .*version (\\d+)\\.(\\d+)");
	if (const auto m = version.match(line); m.hasMatch())
		m_oldDirewolf = m.captured(1).toInt() * 100 + m.captured(2).toInt() < 108;
	static const QRegularExpression level("audio level = (\\d+)\\(");
	if (const auto m = level.match(line); m.hasMatch())
		emit packetLevel(m.captured(1).toInt());
	bool keying = false;
	if (line.startsWith("ERROR can't open device")) {
		m_problem = tr("Dire Wolf couldn't open %1 to key the radio. Check whether another program is using it")
				    .arg(m_settings.packetSerial);
#ifdef Q_OS_LINUX
		if (QFileInfo port(m_settings.packetSerial); port.exists() && !port.isWritable())
			m_problem = tr("You don't have permission to use %1. Add your account to the dialout group, then sign in again")
					    .arg(m_settings.packetSerial);
#endif
		keying = true;
	} else if (line.contains("Could not determine USB Audio GPIO PTT device")) {
		m_problem = tr("Dire Wolf can't key the radio through this sound device. Choose another way to key it in File > Settings");
		keying = true;
	} else if (line.contains("Could not open audio device") || line.contains("doesn't match any of the")) {
		m_problem = tr("Dire Wolf couldn't open the radio's sound device. Check that it's plugged in and that no other program is using it");
	}
	/* It would go on and send, but nobody would hear it. */
	if (keying)
		stopExternal();                  /* finished() starts it again. */
}

void Station::startMercury()
{
	if (!m_wanted || m_external.state() != QProcess::NotRunning)
		return;
	const QString exe = mercury();
	if (exe.isEmpty()) {
		m_problem = tr("Mercury isn't installed. Install it or choose ARDOP");
		emit modemDown(m_problem);
		m_externalRetry.start();
		return;
	}
	if (!m_mercuryLog.isOpen())
		(void)m_mercuryLog.open(QIODevice::WriteOnly | QIODevice::Truncate);
	m_problem.clear();

	/* A file of our own, so that a Mercury the person has set up for
	 * something else keeps its settings. Written once, because changes made in
	 * Mercury's window are saved here. What is on the command line wins. */
	const QString ini = Files::path("mercury.ini");
	QFile f(ini);
	if (!f.exists() && f.open(QIODevice::WriteOnly))
		f.write("; Made by Post73 the first time it started Mercury.\n"
			"[main]\n"
			"log_max_mb = 5\n"
			"[audio]\n"
			"; Pat passes keying on to the radio, which takes a moment.\n"
			"tx_delay_ms = 150\n"
			"[arq]\n"
			"; Winlink gateways often scan several frequencies.\n"
			"call_scanning = true\n"
			"call_max_s = 90\n"
			"[channel]\n"
			"; Pat waits for a clear channel before it calls.\n"
			"busy_detect = true\n");
	f.close();
#ifdef Q_OS_WIN
	const QString sound = "wasapi";
#else
	const QString sound = m_settings.audioIn.contains(':') ? "alsa" : "pulse";
#endif
	m_lookTimer.start();
	m_external.setWorkingDirectory(Files::path(QString()));
	m_external.start(exe, {"-C", ini, "-x", sound, "-i", m_settings.audioIn, "-o", m_settings.audioOut,
			      "-P", "none", "-p", QString::number(modemPort()),
			      "-b", QString::number(modemPort() + 2)});
}

void Station::lookForModem()
{
	if (!m_wanted || m_externalUp || (startsExternal() && m_external.state() != QProcess::Running))
		return;
	m_look.abort();
	m_look.connectToHost(externalHost(), modemPort());
}

void Station::recheckModem()
{
	if (!m_wanted || m_settings.modem == Settings::Modem::Ardop || !m_externalUp)
		return;
	m_externalUp = false;
	m_up = false;
	emit modemDown(tr("Looking for %1").arg(m_settings.modemName()));
	m_lookTimer.start();
	lookForModem();
}

void Station::tune(quint64 hz)
{
	if (m_settings.packet())
		return;
	m_tuneTo = hz;
	m_tuneTries = 5;
	pollRig();
}

void Station::pollRig()
{
	if (m_rig.state() == QAbstractSocket::UnconnectedState) {
		m_rigBuf.clear();
		m_rig.connectToHost(QHostAddress(QHostAddress::LocalHost), quint16(m_basePort + 3));
	} else if (m_rig.state() == QAbstractSocket::ConnectedState) {
		if (m_tuneTo && !m_idUntil.hasExpired()) {
			/* Not yet, or the ID goes out on the wrong frequency. */
		} else if (m_tuneTo && m_tuneTries > 0) {
			m_tuneTries--;
			m_rig.write("\\set_freq " + QByteArray::number(m_tuneTo) + '\n');
		} else {
			m_tuneTo = 0;
		}
		m_rig.write("\\get_freq\n");
	}
}

void Station::startPat()
{
	if (!m_wanted || m_pat.state() != QProcess::NotRunning)
		return;
	m_pat.start(program("pat"),
		    {"--config", Files::path("pat.json"), "--mbox", m_mailbox,
		     "--log", Files::path("pat.log"), "--event-log", Files::path("pat-events.json"),
		     "http"});
}

void Station::restartPat()
{
	if (!m_wanted)
		return;
	m_patRetry.stop();
	if (m_pat.state() == QProcess::NotRunning) {
		startPat();
		return;
	}
	m_patAgain = true;
	m_pat.kill();              /* finished() starts it again. */
}

void Station::stopModem()
{
	if (m_modem.state() == QProcess::NotRunning)
		return;
	m_modem.closeWriteChannel();
	if (!m_modem.waitForFinished(kModemStopMs)) {
		m_modem.kill();
		m_modem.waitForFinished(1000);
	}
}

void Station::stop()
{
	m_wanted = false;
	m_modemRetry.stop();
	m_patRetry.stop();
	m_externalRetry.stop();
	m_lookTimer.stop();
	m_look.abort();
	stopListener();
	stopModem();             /* First, because it unkeys the radio. */
	stopExternal();
	m_up = false;
	m_externalUp = false;
	if (m_pat.state() != QProcess::NotRunning) {
#ifdef Q_OS_WIN
		m_pat.kill();      /* It has no console to be asked through. */
#else
		m_pat.terminate();
#endif
		if (!m_pat.waitForFinished(2000)) {
			m_pat.kill();
			m_pat.waitForFinished(1000);
		}
	}
}

void Station::stopExternal()
{
	if (m_external.state() == QProcess::NotRunning)
		return;
#ifdef Q_OS_WIN
	if (m_external.program().endsWith("mercury-ui.exe"))
		m_external.terminate();   /* Closes its window, so that it remembers where that was. */
	else
		m_external.kill();        /* It has no window to close. Windows lets go of its serial port. */
#else
	m_external.terminate();
#endif
	if (!m_external.waitForFinished(2000)) {
		m_external.kill();
		m_external.waitForFinished(1000);
	}
}
