// SPDX-License-Identifier: GPL-3.0-only
#include "Tone.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QJsonDocument>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace tc {

static QString tr(const char* s) { return QCoreApplication::translate("tc::Source", s); }

QString Tone::name() const
{
    const QString what = kind == ToneKind::White ? tr("White noise") : kind == ToneKind::Pink ? tr("Pink noise") : QStringLiteral("%1 Hz").arg(hz);
    return QStringLiteral("%1 %2 dB").arg(what).arg(levelDb).replace(QLatin1Char('-'), QChar(0x2212));
}

QJsonObject toneToJson(const Tone& t)
{
    return {{QStringLiteral("kind"), int(t.kind)}, {QStringLiteral("hz"), t.hz}, {QStringLiteral("level"), t.levelDb},
            {QStringLiteral("channels"), t.channels}, {QStringLiteral("frames"), qint64(t.frames)}};
}

TonePtr toneFromJson(const QJsonObject& o)
{
    auto t = std::make_shared<Tone>();
    const int kind = o.value(u"kind").toInt(-1);
    t->hz = o.value(u"hz").toDouble();
    t->levelDb = o.value(u"level").toDouble();
    t->channels = o.value(u"channels").toInt();
    t->frames = o.value(u"frames").toInteger();
    if (kind < 0 || kind > 2 || !(t->hz > 0 && t->hz < 96000) || !(t->levelDb <= 0 && t->levelDb > -200) || t->channels < 1 || t->channels > 2 ||
        t->frames < 1 || t->frames > int64_t(192000) * 3600)
        return nullptr;
    t->kind = ToneKind(kind);
    return t;
}

namespace {

// The same numbers on every computer (the standard library's distributions differ)
class Gauss {
public:
    explicit Gauss(uint64_t seed) : m_state(seed) {}
    double next()
    {
        for (;;) { // polar method
            const double u = uniform() * 2 - 1, v = uniform() * 2 - 1, s = u * u + v * v;
            if (s >= 1 || s == 0)
                continue;
            if (const double x = u * std::sqrt(-2 * std::log(s) / s); std::abs(x) < 3.9)
                return x;
        }
    }

private:
    double uniform() // splitmix64
    {
        uint64_t z = (m_state += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return double((z ^ (z >> 31)) >> 11) * 0x1.0p-53;
    }
    uint64_t m_state;
};

// -3 dB per octave: poles and zeros in turn, half an octave apart, from 5 Hz up
class Pink {
public:
    explicit Pink(int rate)
    {
        for (double f = 5; f < rate * 0.45; f *= 2) {
            Stage s;
            s.pole = std::exp(-2 * std::numbers::pi * f / rate);
            s.zero = std::exp(-2 * std::numbers::pi * f * std::numbers::sqrt2 / rate);
            m_stages.push_back(s);
        }
    }
    double next(double x)
    {
        for (Stage& s : m_stages) {
            const double y = x - s.zero * s.x1 + s.pole * s.y1;
            s.x1 = x;
            s.y1 = y;
            x = y;
        }
        return x;
    }

private:
    struct Stage { double pole = 0, zero = 0, x1 = 0, y1 = 0; };
    std::vector<Stage> m_stages;
};

} // namespace

void renderTone(const Tone& t, int rate, float* out)
{
    const double level = std::pow(10.0, t.levelDb / 20.0);
    const int nc = t.channels;
    if (t.kind == ToneKind::Sine) {
        const double step = t.hz / rate;
        for (int64_t i = 0; i < t.frames; ++i) {
            const double turns = double(i) * step;
            const float v = float(level * std::sin(2 * std::numbers::pi * (turns - std::floor(turns))));
            for (int c = 0; c < nc; ++c)
                out[i * nc + c] = v;
        }
        return;
    }
    for (int c = 0; c < nc; ++c) {
        Gauss gauss(c == 0 ? 20261223 : 5150);
        Pink pink(rate);
        const bool isPink = t.kind == ToneKind::Pink;
        if (isPink)
            for (int i = 0; i < rate * 2; ++i) // the slow parts have settled
                pink.next(gauss.next());
        double sum = 0;
        for (int64_t i = 0; i < t.frames; ++i) {
            const double x = isPink ? pink.next(gauss.next()) : gauss.next();
            sum += x * x;
            out[i * nc + c] = float(x);
        }
        const double gain = sum > 0 ? level / std::sqrt(sum / double(t.frames)) : 0;
        for (int64_t i = 0; i < t.frames; ++i)
            out[i * nc + c] = float(std::clamp(out[i * nc + c] * gain, -1.0, 1.0));
    }
}

std::shared_ptr<Source> makeTone(const TonePtr& t, int rate, const QString& cacheDir, QString* error)
{
    QCryptographicHash h(QCryptographicHash::Sha1);
    h.addData("tone 1 ");
    h.addData(QByteArray::number(rate));
    h.addData(QJsonDocument(toneToJson(*t)).toJson(QJsonDocument::Compact));
    QDir().mkpath(cacheDir);
    const QString base = QDir(cacheDir).filePath(QString::fromLatin1(h.result().toHex().left(24)));
    const auto describe = [&](Source& s) {
        s.path = t->name() + QStringLiteral(".wav"); // a name only: there is no file
        s.tone = t;
        s.original.sampleRate = rate;
        s.original.channels = t->channels;
        s.original.frames = t->frames;
    };
    auto src = std::make_shared<Source>();
    if (reuseCache(*src, base) && src->rate == rate && src->frames == t->frames && src->channels == t->channels) {
        describe(*src);
        return src;
    }
    src = std::make_shared<Source>();
    describe(*src);
    src->rate = rate;
    src->channels = t->channels;
    src->frames = t->frames;
    QFile::remove(base + QStringLiteral(".f32"));
    QFile f(base + QStringLiteral(".part"));
    const qint64 bytes = t->frames * t->channels * 4;
    uchar* out = f.open(QIODevice::ReadWrite | QIODevice::Truncate) && f.resize(bytes) ? f.map(0, bytes) : nullptr;
    if (!out) {
        *error = tr("The cache file cannot be written: %1").arg(f.errorString());
        f.close();
        f.remove();
        return nullptr;
    }
    renderTone(*t, rate, reinterpret_cast<float*>(out));
    f.unmap(out);
    f.close();
    if (!f.rename(base + QStringLiteral(".f32"))) {
        f.remove();
        *error = tr("The cache file cannot be written.");
        return nullptr;
    }
    return finishCache(*src, base, error) ? src : nullptr;
}

} // namespace tc
