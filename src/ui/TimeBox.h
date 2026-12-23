// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// A number box for a time, shown and typed as h:mm:ss.sss (value in seconds).

#include "../core/Project.h"

#include <QDoubleSpinBox>
#include <QRegularExpression>

#include <cmath>

namespace tc {

class TimeBox : public QDoubleSpinBox {
public:
    using QDoubleSpinBox::QDoubleSpinBox;
    QString textFromValue(double v) const override { return timeText(int64_t(std::llround(v * 1000)), 1000); }
    double valueFromText(const QString& text) const override
    {
        double v = 0;
        for (const QString& part : text.trimmed().split(QLatin1Char(':')))
            v = v * 60 + part.toDouble();
        return v;
    }
    QValidator::State validate(QString& text, int&) const override
    {
        static const QRegularExpression ok(QStringLiteral("^\\s*(\\d+:){0,2}\\d+(\\.\\d*)?\\s*$")), part(QStringLiteral("^[\\d:.\\s]*$"));
        if (!ok.match(text).hasMatch())
            return part.match(text).hasMatch() ? QValidator::Intermediate : QValidator::Invalid;
        const double v = valueFromText(text);
        return v >= minimum() - 0.0005 && v <= maximum() + 0.0005 ? QValidator::Acceptable : QValidator::Intermediate;
    }
};

} // namespace tc
