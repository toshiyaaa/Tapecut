// SPDX-License-Identifier: GPL-3.0-only
#include "Project.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUndoCommand>

#include <cmath>
#include <cstring>

namespace tc {

class StateCommand : public QUndoCommand {
public:
    StateCommand(Project* p, const QString& text, EditState before, EditState after, int mergeKey)
        : QUndoCommand(text), m_project(p), m_before(std::move(before)), m_after(std::move(after)), m_key(mergeKey) {}
    void undo() override { m_project->setState(m_before); }
    void redo() override { m_project->setState(m_after); }
    int id() const override { return m_key; }
    bool mergeWith(const QUndoCommand* other) override
    {
        if (other->id() != m_key || m_key < 0)
            return false;
        m_after = static_cast<const StateCommand*>(other)->m_after;
        return true;
    }

private:
    Project* m_project;
    EditState m_before, m_after;
    int m_key;
};

Project::Project(QObject* parent) : QObject(parent)
{
    connect(&m_undo, &QUndoStack::cleanChanged, this, &Project::modifiedChanged);
    rebuild();
}

void Project::setFormat(int rate, SampleFormat f, int channels)
{
    m_rate = rate;
    m_format = f;
    m_state.params.outChannels = channels == 1 ? 1 : 2;
    rebuild();
    emit formatChanged();
    emit changed();
}

void Project::reset(int rate, SampleFormat f, int channels)
{
    m_undo.clear();
    m_sources.clear();
    m_nextId = 1;
    m_state = EditState{};
    m_state.params.outChannels = channels == 1 ? 1 : 2;
    m_rate = rate;
    m_format = f;
    m_path.clear();
    m_forcedModified = false;
    m_undo.setClean();
    rebuild();
    emit formatChanged();
    emit changed();
    emit modifiedChanged();
}

void Project::setSampleFormat(SampleFormat f)
{
    if (f == m_format)
        return;
    m_format = f;
    m_forcedModified = true;
    emit formatChanged();
    emit modifiedChanged();
}

int Project::addSource(SourcePtr s)
{
    const int id = m_nextId++;
    auto copy = std::const_pointer_cast<Source>(s);
    copy->id = id;
    m_sources[id] = s;
    return id;
}

void Project::replaceSources(const SourceMap& s)
{
    m_sources = s;
    for (const auto& [id, src] : m_sources)
        m_nextId = std::max(m_nextId, id + 1);
    // Repairs from a project file fit only the same audio
    if (m_state.repairs && !m_repairFrames.empty()) {
        auto map = std::make_shared<RepairMap>(*m_state.repairs);
        for (const auto& [id, frames] : m_repairFrames)
            if (const SourcePtr src = source(id); src && src->frames != frames)
                m_repairsDropped = map->erase(id) > 0 || m_repairsDropped;
        m_state.repairs = map->empty() ? nullptr : RepairsPtr(map);
        m_repairFrames.clear();
    }
    m_state.repairs = withPeaks(m_state.repairs, m_sources);
    if (m_hadNotch) { // up to 1.3.0 the offset was an effect: now it is taken off the waveform
        double offset[2];
        int done = 0;
        m_state.repairs = removeDcOffset(m_state.repairs, m_sources, offset, &done);
        m_hadNotch = false;
    }
    rebuild();
    emit changed();
}

SourcePtr Project::source(int id) const
{
    auto it = m_sources.find(id);
    return it == m_sources.end() ? nullptr : it->second;
}

static void sortMarkers(MarkerList& m)
{
    std::stable_sort(m.begin(), m.end(), [](const Marker& a, const Marker& b) { return a.at < b.at; });
}

void Project::apply(const QString& text, const ClipList& clips, const ChainParams& params, int mergeKey)
{
    EditState after{clips, params, m_state.markers, m_state.repairs};
    if (clips != m_state.clips) {
        for (Marker& m : after.markers)
            m.at = remapPosition(m_state.clips, clips, m.at);
        sortMarkers(after.markers);
    }
    m_undo.push(new StateCommand(this, text, m_state, std::move(after), mergeKey));
}

void Project::applyClips(const QString& text, const ClipList& clips)
{
    apply(text, clips, m_state.params);
}

void Project::applyParams(const QString& text, const ChainParams& params, int mergeKey)
{
    apply(text, m_state.clips, params, mergeKey);
}

void Project::applyMarkers(const QString& text, MarkerList markers, int mergeKey)
{
    const int64_t len = length();
    for (Marker& m : markers)
        m.at = std::clamp<int64_t>(m.at, 0, len);
    sortMarkers(markers);
    if (markers == m_state.markers)
        return;
    EditState after = m_state;
    after.markers = std::move(markers);
    m_undo.push(new StateCommand(this, text, m_state, std::move(after), mergeKey));
}

void Project::applyRepairs(const QString& text, const RepairsPtr& repairs)
{
    EditState after = m_state;
    after.repairs = repairs;
    m_undo.push(new StateCommand(this, text, m_state, std::move(after), -1));
}

void Project::setState(const EditState& s)
{
    const bool channelsChanged = s.params.outChannels != m_state.params.outChannels;
    m_state = s;
    rebuild();
    if (channelsChanged)
        emit formatChanged();
    emit changed();
}

void Project::setCrossfadeShape(FadeShape s)
{
    if (s == m_xShape)
        return;
    m_xShape = s;
    rebuild();
    emit changed();
}

void Project::rebuild()
{
    m_plan = std::make_shared<RenderPlan>(m_state.clips, m_sources, m_xShape, m_state.repairs);
    m_paramsPtr = std::make_shared<ChainParams>(m_state.params);
}

// ---------------------------------------------------------------- JSON

QJsonObject chainParamsToJson(const ChainParams& p)
{
    QJsonObject o;
    o[u"outChannels"] = p.outChannels;
    o[u"monoMode"] = int(p.monoMode);
    o[u"invertL"] = p.invertL;
    o[u"invertR"] = p.invertR;
    o[u"invertMono"] = p.invertMono;
    o[u"trimLDb"] = p.trimLDb;
    o[u"trimRDb"] = p.trimRDb;
    o[u"panL"] = p.panL;
    o[u"panR"] = p.panR;
    o[u"drOn"] = p.drOn;
    o[u"drThresholdDb"] = p.drThresholdDb;
    o[u"deOn"] = p.deOn;
    o[u"deFreqHz"] = p.deFreqHz;
    o[u"deThresholdDb"] = p.deThresholdDb;
    o[u"deRangeDb"] = p.deRangeDb;
    o[u"nrOn"] = p.nrOn;
    o[u"nrReductionDb"] = p.nrReductionDb;
    o[u"nrSensitivityDb"] = p.nrSensitivityDb;
    o[u"nrFftSize"] = p.nrFftSize;
    QJsonArray prof;
    for (float v : p.nrProfile)
        prof.append(double(v));
    o[u"nrProfile"] = prof;
    o[u"gateOn"] = p.gateOn;
    o[u"gateThresholdDb"] = p.gateThresholdDb;
    o[u"gateRangeDb"] = p.gateRangeDb;
    o[u"gateAttackMs"] = p.gateAttackMs;
    o[u"gateHoldMs"] = p.gateHoldMs;
    o[u"gateReleaseMs"] = p.gateReleaseMs;
    o[u"eqOn"] = p.eqOn;
    QJsonArray eq;
    for (const EqBand& b : p.eq) {
        QJsonObject e;
        e[u"on"] = b.on;
        e[u"type"] = int(b.type);
        e[u"freq"] = b.freq;
        e[u"gainDb"] = b.gainDb;
        e[u"q"] = b.q;
        e[u"slope"] = b.slope;
        eq.append(e);
    }
    o[u"eq"] = eq;
    o[u"compOn"] = p.compOn;
    o[u"compThresholdDb"] = p.compThresholdDb;
    o[u"compRatio"] = p.compRatio;
    o[u"compAttackMs"] = p.compAttackMs;
    o[u"compReleaseMs"] = p.compReleaseMs;
    o[u"compKneeDb"] = p.compKneeDb;
    o[u"compMakeupDb"] = p.compMakeupDb;
    o[u"compAutoMakeup"] = p.compAutoMakeup;
    o[u"masterGainDb"] = p.masterGainDb;
    o[u"limOn"] = p.limOn;
    o[u"limCeilingDb"] = p.limCeilingDb;
    o[u"limReleaseMs"] = p.limReleaseMs;
    return o;
}

ChainParams chainParamsFromJson(const QJsonObject& o)
{
    ChainParams p;
    const auto d = [&o](const char16_t* k, double def) { return o.value(QStringView(k)).toDouble(def); };
    const auto b = [&o](const char16_t* k, bool def) { return o.value(QStringView(k)).toBool(def); };
    p.outChannels = o.value(u"outChannels").toInt(2) == 1 ? 1 : 2;
    p.monoMode = MonoMode(std::clamp(o.value(u"monoMode").toInt(0), 0, 2));
    p.invertL = b(u"invertL", false);
    p.invertR = b(u"invertR", false);
    p.invertMono = b(u"invertMono", false);
    p.trimLDb = std::clamp(d(u"trimLDb", 0.0), -12.0, 12.0);
    p.trimRDb = std::clamp(d(u"trimRDb", 0.0), -12.0, 12.0);
    p.panL = std::clamp(d(u"panL", -100.0), -100.0, 100.0);
    p.panR = std::clamp(d(u"panR", 100.0), -100.0, 100.0);
    p.drOn = b(u"drOn", false);
    p.drThresholdDb = std::clamp(d(u"drThresholdDb", p.drThresholdDb), -120.0, -50.0);
    p.deOn = b(u"deOn", false);
    p.deFreqHz = std::clamp(d(u"deFreqHz", p.deFreqHz), 2000.0, 12000.0);
    p.deThresholdDb = std::clamp(d(u"deThresholdDb", p.deThresholdDb), -60.0, 0.0);
    p.deRangeDb = std::clamp(d(u"deRangeDb", p.deRangeDb), 0.0, 24.0);
    p.nrOn = b(u"nrOn", false);
    p.nrReductionDb = d(u"nrReductionDb", p.nrReductionDb);
    p.nrSensitivityDb = d(u"nrSensitivityDb", p.nrSensitivityDb);
    p.nrFftSize = o.value(u"nrFftSize").toInt(0);
    for (const QJsonValue& v : o.value(u"nrProfile").toArray())
        p.nrProfile.push_back(float(v.toDouble()));
    p.gateOn = b(u"gateOn", false);
    p.gateThresholdDb = d(u"gateThresholdDb", p.gateThresholdDb);
    p.gateRangeDb = d(u"gateRangeDb", p.gateRangeDb);
    p.gateAttackMs = d(u"gateAttackMs", p.gateAttackMs);
    p.gateHoldMs = d(u"gateHoldMs", p.gateHoldMs);
    p.gateReleaseMs = d(u"gateReleaseMs", p.gateReleaseMs);
    p.eqOn = b(u"eqOn", false);
    const QJsonArray eq = o.value(u"eq").toArray();
    for (int i = 0; i < kEqBands && i < eq.size(); ++i) {
        const QJsonObject e = eq[i].toObject();
        EqBand& band = p.eq[size_t(i)];
        band.on = e.value(u"on").toBool(false);
        band.type = EqType(std::clamp(e.value(u"type").toInt(int(band.type)), 0, 4));
        band.freq = e.value(u"freq").toDouble(band.freq);
        band.gainDb = e.value(u"gainDb").toDouble(band.gainDb);
        band.q = e.value(u"q").toDouble(band.q);
        band.slope = e.value(u"slope").toInt(12) >= 24 ? 24 : 12;
    }
    p.compOn = b(u"compOn", false);
    p.compThresholdDb = d(u"compThresholdDb", p.compThresholdDb);
    p.compRatio = d(u"compRatio", p.compRatio);
    p.compAttackMs = d(u"compAttackMs", p.compAttackMs);
    p.compReleaseMs = d(u"compReleaseMs", p.compReleaseMs);
    p.compKneeDb = d(u"compKneeDb", p.compKneeDb);
    p.compMakeupDb = d(u"compMakeupDb", p.compMakeupDb);
    p.compAutoMakeup = b(u"compAutoMakeup", true);
    p.masterGainDb = d(u"masterGainDb", 0.0);
    p.limOn = b(u"limOn", false);
    p.limCeilingDb = d(u"limCeilingDb", p.limCeilingDb);
    p.limReleaseMs = d(u"limReleaseMs", p.limReleaseMs);
    return p;
}

bool Project::save(const QString& path, QString* error)
{
    QJsonObject root;
    root[u"app"] = QStringLiteral("Tapecut");
    root[u"version"] = 1;
    root[u"sampleRate"] = m_rate;
    root[u"sampleFormat"] = int(m_format);
    const QDir base = QFileInfo(path).absoluteDir();
    QJsonArray sources;
    for (const auto& [id, s] : m_sources) {
        QJsonObject o;
        o[u"id"] = id;
        o[u"path"] = QDir::toNativeSeparators(s->path);
        o[u"relativePath"] = base.relativeFilePath(s->path);
        sources.append(o);
    }
    root[u"sources"] = sources;
    QJsonArray clips;
    for (const Clip& c : m_state.clips) {
        QJsonObject o;
        o[u"source"] = c.source;
        o[u"srcStart"] = qint64(c.srcStart);
        o[u"length"] = qint64(c.length);
        o[u"fadeIn"] = qint64(c.fadeIn);
        o[u"fadeInOffset"] = qint64(c.fadeInOffset);
        o[u"fadeOut"] = qint64(c.fadeOut);
        o[u"fadeOutOffset"] = qint64(c.fadeOutOffset);
        o[u"fadeInShape"] = int(c.fadeInShape);
        o[u"fadeOutShape"] = int(c.fadeOutShape);
        o[u"gainDb"] = c.gainDb;
        o[u"xfade"] = qint64(c.xfade);
        clips.append(o);
    }
    root[u"clips"] = clips;
    QJsonArray markers;
    for (const Marker& m : m_state.markers) {
        QJsonObject o;
        o[u"at"] = qint64(m.at);
        o[u"name"] = m.name;
        markers.append(o);
    }
    root[u"markers"] = markers;
    if (m_state.repairs) {
        QJsonArray repairs;
        for (const auto& [id, r] : *m_state.repairs) {
            const SourcePtr src = source(id);
            QJsonObject o;
            o[u"source"] = id;
            o[u"frames"] = qint64(src ? src->frames : 0);
            QJsonArray list;
            for (int c = 0; c < 2; ++c)
                for (const RepairPatch& p : r->ch[c]) {
                    QJsonObject q;
                    q[u"channel"] = c;
                    q[u"start"] = qint64(p.start);
                    q[u"samples"] = QString::fromLatin1( // 32-bit float, little-endian
                        QByteArray(reinterpret_cast<const char*>(p.samples.data()), qsizetype(p.samples.size() * 4)).toBase64());
                    list.append(q);
                }
            o[u"patches"] = list;
            if (r->hasDc()) {
                QJsonArray dc;
                for (const auto& v : r->dc)
                    dc.append(QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(v.data()), qsizetype(v.size() * 4)).toBase64()));
                o[u"dc"] = dc;
                o[u"dcStep"] = qint64(r->dcStep);
            }
            repairs.append(o);
        }
        root[u"repairs"] = repairs;
    }
    root[u"effects"] = chainParamsToJson(m_state.params);

    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        *error = tr("The project cannot be saved: %1").arg(f.errorString());
        return false;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        *error = tr("The project cannot be saved: %1").arg(f.errorString());
        return false;
    }
    m_path = QFileInfo(path).absoluteFilePath();
    m_forcedModified = false;
    m_undo.setClean();
    emit modifiedChanged();
    return true;
}

bool Project::load(const QString& path, std::vector<FileSource>* files, QString* error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        *error = tr("The project cannot be opened: %1").arg(f.errorString());
        return false;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    const QJsonObject root = doc.object();
    if (pe.error != QJsonParseError::NoError || root.value(u"app").toString() != u"Tapecut") {
        *error = tr("This is not a Tapecut project file.");
        return false;
    }
    if (root.value(u"version").toInt() > 1) {
        *error = tr("This project was saved by a newer version of Tapecut.");
        return false;
    }
    const int rate = root.value(u"sampleRate").toInt(48000);
    if (!isProjectRate(rate)) {
        *error = tr("The project has an unsupported sample rate.");
        return false;
    }
    m_rate = rate;
    m_format = SampleFormat(std::clamp(root.value(u"sampleFormat").toInt(1), 0, 3));
    files->clear();
    for (const QJsonValue& v : root.value(u"sources").toArray()) {
        const QJsonObject o = v.toObject();
        files->push_back({o.value(u"id").toInt(), o.value(u"path").toString(), o.value(u"relativePath").toString()});
    }
    m_state.clips.clear();
    for (const QJsonValue& v : root.value(u"clips").toArray()) {
        const QJsonObject o = v.toObject();
        Clip c;
        c.source = o.value(u"source").toInt(-1);
        c.srcStart = o.value(u"srcStart").toInteger();
        c.length = o.value(u"length").toInteger();
        c.fadeIn = o.value(u"fadeIn").toInteger();
        c.fadeInOffset = o.value(u"fadeInOffset").toInteger();
        c.fadeOut = o.value(u"fadeOut").toInteger();
        c.fadeOutOffset = o.value(u"fadeOutOffset").toInteger();
        c.fadeInShape = FadeShape(std::clamp(o.value(u"fadeInShape").toInt(1), 0, kFadeShapeCount - 1));
        c.fadeOutShape = FadeShape(std::clamp(o.value(u"fadeOutShape").toInt(1), 0, kFadeShapeCount - 1));
        c.gainDb = o.value(u"gainDb").toDouble();
        c.xfade = o.value(u"xfade").toInteger();
        if (c.length > 0)
            m_state.clips.push_back(c);
    }
    m_state.markers.clear();
    for (const QJsonValue& v : root.value(u"markers").toArray()) {
        const QJsonObject o = v.toObject();
        m_state.markers.push_back({std::max<int64_t>(0, o.value(u"at").toInteger()), o.value(u"name").toString()});
    }
    sortMarkers(m_state.markers);
    m_state.repairs = nullptr;
    m_repairFrames.clear();
    m_repairsDropped = false;
    auto repairs = std::make_shared<RepairMap>();
    for (const QJsonValue& v : root.value(u"repairs").toArray()) {
        const QJsonObject o = v.toObject();
        std::map<int, std::vector<RepairPatch>> one;
        const int id = o.value(u"source").toInt();
        for (const QJsonValue& w : o.value(u"patches").toArray()) {
            const QJsonObject q = w.toObject();
            const QByteArray data = QByteArray::fromBase64(q.value(u"samples").toString().toLatin1());
            RepairPatch p;
            p.channel = q.value(u"channel").toInt() == 1 ? 1 : 0;
            p.start = q.value(u"start").toInteger();
            p.samples.resize(size_t(data.size() / 4));
            std::memcpy(p.samples.data(), data.constData(), p.samples.size() * 4);
            const bool sane = std::all_of(p.samples.begin(), p.samples.end(), [](float x) { return std::isfinite(x); });
            if (p.start >= 0 && !p.samples.empty() && sane)
                one[id].push_back(std::move(p));
        }
        auto rep = std::make_shared<SourceRepairs>();
        if (!one.empty())
            *rep = *addRepairs(nullptr, {}, one)->at(id); // sorted and joined; the peaks come with the source
        rep->dcStep = o.value(u"dcStep").toInteger();
        const QJsonArray dc = o.value(u"dc").toArray();
        for (int c = 0; c < 2 && c < dc.size() && rep->dcStep > 0; ++c) {
            const QByteArray data = QByteArray::fromBase64(dc[c].toString().toLatin1());
            std::vector<float> x(size_t(data.size() / 4));
            std::memcpy(x.data(), data.constData(), x.size() * 4);
            if (std::all_of(x.begin(), x.end(), [](float y) { return std::abs(y) <= 4.0f; }))
                rep->dc[c] = std::move(x);
        }
        if (rep->count() == 0 && !rep->hasDc())
            continue;
        (*repairs)[id] = rep;
        if (const int64_t frames = o.value(u"frames").toInteger(); frames > 0)
            m_repairFrames[id] = frames;
    }
    if (!repairs->empty())
        m_state.repairs = repairs;
    m_state.params = chainParamsFromJson(root.value(u"effects").toObject());
    m_hadNotch = root.value(u"effects").toObject().value(u"dcOn").toBool();
    m_sources.clear();
    m_path = QFileInfo(path).absoluteFilePath();
    return true;
}

void Project::markLoaded()
{
    for (const auto& [id, s] : m_sources)
        m_nextId = std::max(m_nextId, id + 1);
    m_undo.clear();
    m_undo.setClean();
    m_forcedModified = false;
    rebuild();
    emit formatChanged();
    emit changed();
    emit modifiedChanged();
}

} // namespace tc
