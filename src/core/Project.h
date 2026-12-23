// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// A Tapecut project: format, the imported sources, the edit list and the effect settings.
// Saved as a small JSON file (.tapecut) that refers to the original audio files.

#include "../dsp/ChainParams.h"
#include "AudioFormat.h"
#include "Timeline.h"

#include <QObject>
#include <QString>
#include <QUndoStack>

class QJsonObject;

namespace tc {

// A named point in the program, for finding places while editing. It stays on its sound when
// parts before it are cut or pasted.
struct Marker {
    int64_t at = 0;
    QString name;
    bool operator==(const Marker&) const = default;
};
using MarkerList = std::vector<Marker>;

struct EditState {
    ClipList clips;
    ChainParams params;
    MarkerList markers; // sorted by position
    RepairsPtr repairs; // peaks and DC offset taken out of the sources (null: none)
};

// Effect settings as JSON (project files and presets).
QJsonObject chainParamsToJson(const ChainParams& p);
ChainParams chainParamsFromJson(const QJsonObject& o);

class Project : public QObject {
    Q_OBJECT
public:
    explicit Project(QObject* parent = nullptr);

    // Format (chosen when the project is created)
    int rate() const { return m_rate; }
    SampleFormat sampleFormat() const { return m_format; }
    int channels() const { return m_state.params.outChannels; }
    void setFormat(int rate, SampleFormat f, int channels); // only for a new, empty project
    // Empties the project (new project): no sources, no clips, default effects, no file.
    void reset(int rate, SampleFormat f, int channels);
    void setSampleFormat(SampleFormat f);
    bool isEmpty() const { return m_state.clips.empty(); }

    // Sources
    const SourceMap& sources() const { return m_sources; }
    int addSource(SourcePtr s);       // returns its id
    void replaceSources(const SourceMap& s);
    SourcePtr source(int id) const;

    // Edit state
    const ClipList& clips() const { return m_state.clips; }
    const ChainParams& params() const { return m_state.params; }
    int64_t length() const { return totalLength(m_state.clips); }
    // Changes go through the undo stack. `mergeKey` lets repeated changes of one control
    // (dragging a knob) become a single undo step.
    void apply(const QString& text, const ClipList& clips, const ChainParams& params, int mergeKey = -1);
    void applyClips(const QString& text, const ClipList& clips);
    void applyParams(const QString& text, const ChainParams& params, int mergeKey = -1);
    const MarkerList& markers() const { return m_state.markers; }
    void applyMarkers(const QString& text, MarkerList markers, int mergeKey = -1);
    // Repairs (momentary peaks, DC offset): replaces all of them, one undo step
    const RepairsPtr& repairs() const { return m_state.repairs; }
    void applyRepairs(const QString& text, const RepairsPtr& repairs);
    // The project was opened with an audio file of another length: its repairs were left out.
    bool repairsDropped() const { return m_repairsDropped; }
    QUndoStack* undoStack() { return &m_undo; }

    // Ready-made data for playback and export (rebuilt after each change).
    RenderPlanPtr plan() const { return m_plan; }
    ChainParamsPtr paramsPtr() const { return m_paramsPtr; }
    void setCrossfadeShape(FadeShape s);

    // File
    QString path() const { return m_path; }
    bool isModified() const { return !m_undo.isClean() || m_forcedModified; }
    bool save(const QString& path, QString* error);
    // Reads the file; the sources are listed in `missing` / `files` for the caller to load.
    struct FileSource { int id; QString path; QString relativePath; };
    bool load(const QString& path, std::vector<FileSource>* files, QString* error);
    void markLoaded(); // after the sources were loaded: clean undo state

signals:
    void changed();          // clips or params
    void formatChanged();
    void modifiedChanged();

private:
    friend class StateCommand;
    void setState(const EditState& s);
    void rebuild();

    int m_rate = 48000;
    SampleFormat m_format = SampleFormat::Int24;
    SourceMap m_sources;
    int m_nextId = 1;
    EditState m_state;
    QUndoStack m_undo;
    RenderPlanPtr m_plan;
    ChainParamsPtr m_paramsPtr;
    FadeShape m_xShape = FadeShape::EqualPower;
    QString m_path;
    bool m_forcedModified = false;
    std::map<int, int64_t> m_repairFrames; // length of each repaired source, from the project file
    bool m_repairsDropped = false;
    bool m_hadNotch = false; // opened from a version with the DC notch effect turned on
};

} // namespace tc
