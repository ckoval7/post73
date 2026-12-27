#include "station.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QTcpServer>

#ifdef Q_OS_WIN
#include <windows.h>
#elif defined(Q_OS_LINUX)
#include <csignal>
#include <sys/prctl.h>
#endif

namespace {
constexpr int kModemRetryMs = 4000;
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

Station::Station(QObject *parent) : QObject(parent), m_log(Files::path("modem.log"))
{
	m_mailbox = Files::isolated() ? Files::path("mailbox") : patDefaultMailbox();

	tieToThisProcess(&m_pat);
	m_modem.setProcessChannelMode(QProcess::MergedChannels);
	connect(&m_modem, &QProcess::readyRead, this, &Station::readModem);
	connect(&m_modem, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
		if (e == QProcess::FailedToStart) {
			m_problem = tr("The modem program (ardopb) is missing");
			emit modemDown(m_problem);
		}
	});
	connect(&m_modem, &QProcess::finished, this, [this] {
		readModem();
		m_up = false;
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

	m_pat.setProcessChannelMode(QProcess::MergedChannels);
	/* Pat keeps its own log file; this only stops the pipe from filling. */
	connect(&m_pat, &QProcess::readyRead, this, [this] { m_pat.readAll(); });
	connect(&m_pat, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
		if (e == QProcess::FailedToStart)
			emit patFailed(tr("The mail program (pat) is missing. Reinstall Better ARDOP."));
	});
	connect(&m_pat, &QProcess::finished, this, [this] {
		if (!m_wanted)
			return;
		if (++m_patFailures == 3)
			emit patFailed(tr("The mail program keeps stopping. Its log is %1")
					       .arg(QDir::toNativeSeparators(Files::path("pat.log"))));
		m_patRetry.start();
	});
	m_patRetry.setSingleShot(true);
	m_patRetry.setInterval(3000);
	connect(&m_patRetry, &QTimer::timeout, this, &Station::startPat);

	m_rigTimer.setInterval(1000);
	connect(&m_rigTimer, &QTimer::timeout, this, &Station::pollRig);
	connect(&m_rig, &QTcpSocket::readyRead, this, [this] {
		m_rigBuf += m_rig.readAll();
		int nl;
		while ((nl = m_rigBuf.indexOf('\n')) >= 0) {
			bool ok = false;
			const quint64 hz = m_rigBuf.left(nl).trimmed().toULongLong(&ok);
			m_rigBuf.remove(0, nl + 1);
			if (!ok)
				continue;
			if (hz == m_tuneTo)
				m_tuneTo = 0;
			emit frequency(hz);
		}
	});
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
	 * may transmit from here unless the person pressed Connect. */
	o["listen"] = QJsonArray();
	o["schedule"] = QJsonObject();
	o["hamlib_rigs"] = QJsonObject {
		{"radio", QJsonObject {{"address", QStringLiteral("127.0.0.1:%1").arg(m_basePort + 3)},
				       {"network", "tcp"}}}};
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
	return Files::write(file, QJsonDocument(o));
}

void Station::setPassword(const QString &password)
{
	const QString file = Files::path("pat.json");
	QJsonObject o = Files::read(file).object();
	o["secure_login_password"] = password;
	Files::write(file, QJsonDocument(o));
}

bool Station::hasPassword() const
{
	QJsonObject o = Files::read(Files::path("pat.json")).object();
	if (o.isEmpty() && !Files::isolated())
		o = Files::read(patDefaultConfig()).object();
	return !o["secure_login_password"].toString().isEmpty();
}

/* Four in a row for the modem (commands, data, telemetry, frequency) and one
 * for Pat. */
bool Station::pickPorts()
{
	for (int tries = 0; tries < 60; tries++) {
		const int base = tries == 0 ? 8515 : QRandomGenerator::global()->bounded(20000, 32000);
		QTcpServer s[5];
		bool ok = true;
		for (int i = 0; ok && i < 5; i++)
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
	m_patFailures = 0;
	if (!pickPorts()) {
		emit patFailed(tr("No free network ports were found on this computer."));
		return;
	}
	if (!writePatConfig(s)) {
		emit patFailed(tr("Settings could not be saved in %1")
				       .arg(QDir::toNativeSeparators(Files::path(QString()))));
		return;
	}
	m_wanted = true;
	startModem();
	startPat();
	emit started();
}

void Station::startModem()
{
	if (!m_wanted || m_modem.state() != QProcess::NotRunning)
		return;
	if (!m_log.isOpen())
		(void)m_log.open(QIODevice::WriteOnly | QIODevice::Truncate);

	m_problem.clear();
	QStringList args {m_settings.callsign,
			  "--host", QString::number(m_basePort),
			  "--telemetry", QString::number(m_basePort + 2),
			  "--rigctl", QString::number(m_basePort + 3),
			  "--drive", QString::number(m_settings.drive),
			  "--parent"};
	args += m_settings.radioArgs();
	if (m_settings.record)
		args << "--log" << QDir::toNativeSeparators(Files::path("recordings"));
	m_modem.start(program("ardopb"), args);
}

void Station::readModem()
{
	while (m_modem.canReadLine() || (m_modem.state() == QProcess::NotRunning
					 && m_modem.bytesAvailable())) {
		const QByteArray raw = m_modem.readLine();
		m_log.write(raw);
		m_log.flush();
		const QString line = QString::fromLocal8Bit(raw).trimmed();
		if (line.startsWith("ptt: no answer from flrig"))
			m_problem = tr("flrig is not answering at %1:%2")
					    .arg(m_settings.flrigHost).arg(m_settings.flrigPort);
		else if (line.startsWith("ptt: flrig is running but"))
			m_problem = tr("flrig is running, but its radio is not connected");
		else if (line.contains("cannot reach") || line.contains("not a TCI server"))
			m_problem = tr("Thetis is not answering at %1:%2")
					    .arg(m_settings.tciHost).arg(m_settings.tciPort);
		else if (line.contains("never said it was"))
			m_problem = tr("Thetis answered, but the radio is not ready");
		else if (line.startsWith("ptt: open") && line.contains("Permission denied"))
			m_problem = tr("This account may not use %1. Add it to the dialout group, then sign in again")
					    .arg(m_settings.serialPort);
		else if (line.startsWith("ptt: open"))
			m_problem = tr("%1 could not be opened. Another program may be using it")
					    .arg(m_settings.serialPort);
		else if (line.startsWith("ptt: no answer from") || line.startsWith("ptt: the radio did not answer"))
			m_problem = tr("The radio is not answering. Check that it is on, and its port and speed");
		else if (line.startsWith("audio: no device called"))
			m_problem = tr("The radio's sound device is not plugged in");
		else if (line.startsWith("audio: this device runs at"))
			m_problem = tr("Set the radio's sound devices to 48000 Hz in the system's sound settings");
		else if (line.startsWith("audio: cannot"))
			m_problem = tr("The radio's sound device could not be opened");
		else if (line.startsWith("fault:"))
			m_problem = tr("The connection to the radio was lost");

		if (!m_up && line.startsWith("host: listening")) {
			m_up = true;
			m_rigTimer.start();
			emit modemUp();
		}
	}
}

void Station::tune(quint64 hz)
{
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
		if (m_tuneTo && m_tuneTries-- > 0)
			m_rig.write("\\set_freq " + QByteArray::number(m_tuneTo) + '\n');
		else
			m_tuneTo = 0;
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
	stopModem();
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
