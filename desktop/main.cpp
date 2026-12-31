/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include <QApplication>
#include <QCommandLineParser>
#include <QFile>
#include <QLockFile>
#include <QMessageBox>
#include <QStandardPaths>
#include <QStyleFactory>

#include "mainwindow.h"
#include "settings.h"

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	QCoreApplication::setApplicationName("post73");
	QGuiApplication::setDesktopFileName("post73");
	QApplication::setWindowIcon(QIcon(":/icons/app.svg"));
	QApplication::setQuitOnLastWindowClosed(false);   /* The main window decides. */

	QCommandLineParser args;
	args.addHelpOption();
	const QCommandLineOption dir("data-dir",
		"Store mail and settings in <folder> to keep them separate from other copies of Post73.", "folder");
	args.addOption(dir);
	args.process(app);

	Files::setIsolated(args.isSet(dir));
	Files::setDataDir(args.isSet(dir) ? args.value(dir)
		: QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/post73");

	/* The same look on Windows and Linux: Qt's own style, a light palette,
	 * and style.qss on top. */
	QApplication::setStyle(QStyleFactory::create("Fusion"));
	QPalette p;
	p.setColor(QPalette::Window, QColor(0xf4, 0xf6, 0xf8));
	p.setColor(QPalette::WindowText, QColor(0x1d, 0x23, 0x29));
	p.setColor(QPalette::Base, Qt::white);
	p.setColor(QPalette::AlternateBase, QColor(0xf4, 0xf6, 0xf8));
	p.setColor(QPalette::Text, QColor(0x1d, 0x23, 0x29));
	p.setColor(QPalette::PlaceholderText, QColor(0x5d, 0x69, 0x75));
	p.setColor(QPalette::Button, QColor(0xf4, 0xf6, 0xf8));
	p.setColor(QPalette::ButtonText, QColor(0x1d, 0x23, 0x29));
	p.setColor(QPalette::ToolTipBase, Qt::white);
	p.setColor(QPalette::ToolTipText, QColor(0x1d, 0x23, 0x29));
	p.setColor(QPalette::Highlight, QColor(0x1b, 0x5a, 0x9e));
	p.setColor(QPalette::HighlightedText, Qt::white);
	p.setColor(QPalette::Link, QColor(0x1b, 0x5a, 0x9e));
	QApplication::setPalette(p);
#ifdef Q_OS_WIN
	QApplication::setFont(QFont("Segoe UI", 10));
#endif
	QFile style(":/style.qss");
	if (style.open(QIODevice::ReadOnly))
		app.setStyleSheet(QString::fromUtf8(style.readAll()));

	/* Two copies would both try to run the same radio. */
	QLockFile lock(Files::path("running.lock"));
	lock.setStaleLockTime(0);
	bool alone = lock.tryLock(100);
	qint64 pid = 0;
	QString host, name;
	/* After a crash, Windows may give the next copy the same process number,
	 * which makes the old lock look alive. */
	if (!alone && lock.getLockInfo(&pid, &host, &name) && pid == QCoreApplication::applicationPid())
		alone = lock.removeStaleLockFile() || (QFile::remove(Files::path("running.lock")) && lock.tryLock(100));
	if (alone && !lock.isLocked())
		alone = lock.tryLock(100);
	if (!alone) {
		QMessageBox::information(nullptr, "Post73",
					 QObject::tr("Post73 is already running."));
		return 0;
	}

	MainWindow window;
	window.show();
	QMetaObject::invokeMethod(&window, &MainWindow::begin, Qt::QueuedConnection);
	return QApplication::exec();
}
