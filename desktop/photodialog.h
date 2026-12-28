/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QCoreApplication>

#include "patclient.h"

/** Offers to make a photo small enough to send by radio. */
class PhotoDialog {
	Q_DECLARE_TR_FUNCTIONS(PhotoDialog)
public:
	enum Result { AsIs, Shrunk, Cancelled };
	/** AsIs without asking if it is not a picture, or already small. */
	static Result shrink(const QString &path, Attachment *out, QWidget *parent);
};
