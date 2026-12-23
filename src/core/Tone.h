// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Test signals made by Tapecut: a sine, white noise and pink noise. The project keeps only the recipe
// and makes the same samples again when it is opened.

#include "Source.h"

#include <QJsonObject>

namespace tc {

enum class ToneKind { Sine = 0, White = 1, Pink = 2 };

struct Tone {
    ToneKind kind = ToneKind::Sine;
    double hz = 1000;     // sine only
    double levelDb = -18; // dBFS: the peak of a sine, the RMS of noise
    int channels = 2;     // 2: a sine is the same on both, noise is independent
    int64_t frames = 0;

    static double highestDb(ToneKind k) { return k == ToneKind::Sine ? 0 : -12; } // noise peaks up to 12 dB above its RMS
    QString name() const;
};
using TonePtr = std::shared_ptr<const Tone>;

QJsonObject toneToJson(const Tone& t);
TonePtr toneFromJson(const QJsonObject& o); // null: makes no sense

void renderTone(const Tone& t, int rate, float* out); // interleaved
std::shared_ptr<Source> makeTone(const TonePtr& t, int rate, const QString& cacheDir, QString* error);

} // namespace tc
