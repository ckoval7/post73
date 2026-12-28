/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QValidator>

/** Turns what is typed or pasted into capitals, for fields that hold only a callsign. */
class Uppercase : public QValidator {
public:
	using QValidator::QValidator;
	State validate(QString &text, int &) const override
	{
		/* One character at a time, so the length and the cursor stay put. */
		for (QChar &c : text)
			c = c.toUpper();
		return Acceptable;
	}
};
