#pragma once
#include <QList>
#include <QString>

/** What is plugged in, for the lists in Settings. Each call may block briefly. */
namespace Devices {
struct Item {
	QString id;      /**< What the modem takes. */
	QString name;    /**< What the person recognises. */
	bool usable = true;
};
struct Audio {
	QList<Item> inputs, outputs;
};

QList<Item> serialPorts();
/** A port typed by hand, as the modem takes it. */
QString typedPort(const QString &text);
/** Reads what `ardopb --list-devices` prints. */
Audio parseAudio(const QString &listing);
}
