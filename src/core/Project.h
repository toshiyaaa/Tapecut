// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// A Tapecut project: format, the imported sources, the edit list and the effect settings.
// Saved as a small JSON file (.tapecut) that refers to the original audio files.

#include "../dsp/ChainParams.h"
#include "AudioFormat.h"
#include "Blocks.h"
#include "Program.h"
#include "TimeShift.h"
#include "Tone.h"
#include "Timeline.h"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QUndoStack>

#include <array>
#include <functional>

namespace tc {

// A named point in the program, for finding places while editing. It stays on its sound when
// parts before it are cut or pasted.
struct Marker {
    int64_t at = 0;
    QString name;
    bool operator==(const Marker&) const = default;
};
using MarkerList = std::vector<Marker>;

// One of the two decks of a sequence: a row of clips with its own effects
struct DeckState {
    ClipList clips;
    BlockData blocks;
    ChainParams params;
    bool mute = false, solo = false;
    AutoLanesPtr autom; // of the deck and of its blocks, in timeline time (null: none)
};
// A timeline. With two decks both run in the same time (the shorter one ends in empty space) and are mixed
// into the master.
struct Sequence {
    int id = 1;
    QString name;
    std::array<DeckState, 2> decks;
    int active = 0;        // the deck that is edited
    bool dual = false;     // the second deck is in use
    ChainParams master;    // with two decks
    AutoLanesPtr masterAutom; // stays in time when the decks are edited
    MarkerList markers;    // sorted by position
};
struct EditState {
    std::vector<Sequence> sequences{1};
    int current = 0;
    RepairsPtr repairs; // peaks and DC offset taken out of the sources (null: none)
    Sequence& seq() { return sequences[size_t(current)]; }
    const Sequence& seq() const { return sequences[size_t(current)]; }
    DeckState& deck() { return seq().decks[size_t(seq().active)]; }
    const DeckState& deck() const { return seq().decks[size_t(seq().active)]; }
};

// What plays when the simple way (one plan, one chain) is not enough; null: it is
ProgramPtr makeProgram(const Sequence& s, const SourceMap& sources, FadeShape crossfadeShape, const RepairsPtr& repairs);

// Effect settings as JSON (project files and presets).
QJsonObject chainParamsToJson(const ChainParams& p);
ChainParams chainParamsFromJson(const QJsonObject& o);

QJsonObject timeShiftToJson(const TimeShift& t, const SourceMap& sources);

class Project : public QObject {
    Q_OBJECT
public:
    explicit Project(QObject* parent = nullptr);

    // Format (chosen when the project is created)
    int rate() const { return m_rate; }
    SampleFormat sampleFormat() const { return m_format; }
    int channels() const { return (sequence().dual ? sequence().master : params()).outChannels; }
    void setFormat(int rate, SampleFormat f, int channels); // only for a new, empty project
    // Empties the project (new project): no sources, no clips, default effects, no file.
    void reset(int rate, SampleFormat f, int channels);
    void setSampleFormat(SampleFormat f);
    bool isEmpty() const; // no sound in any sequence

    // Sources
    const SourceMap& sources() const { return m_sources; }
    int addSource(SourcePtr s);       // returns its id
    void replaceSources(const SourceMap& s);
    SourcePtr source(int id) const;

    // Edit state
    const ClipList& clips() const { return m_state.deck().clips; } // of the active deck, like all edits below
    const ChainParams& params() const { return m_state.deck().params; }
    int64_t length() const { return totalLength(m_state.deck().clips); } // the same on both decks
    // Changes go through the undo stack. `mergeKey` lets repeated changes of one control
    // (dragging a knob) become a single undo step.
    void apply(const QString& text, const ClipList& clips, const ChainParams& params, int mergeKey = -1);
    void applyClips(const QString& text, const ClipList& clips);
    // Blocks: names, colours and groups of the parts of the program. Every edit keeps them in order (tidyBlocks).
    const BlockData& blocks() const { return m_state.deck().blocks; }
    void applyBlocks(const QString& text, const ClipList& clips, const BlockData& blocks, int mergeKey = -1);
    void applyTimeShift(const QString& text, const ClipList& clips, const std::function<int64_t(int64_t)>& place); // where the sound went: markers and automation go along
    void applyParams(const QString& text, const ChainParams& params, int mergeKey = -1);
    const MarkerList& markers() const { return m_state.seq().markers; }
    void applyMarkers(const QString& text, MarkerList markers, int mergeKey = -1);
    // Repairs (momentary peaks, DC offset): replaces all of them, one undo step
    const RepairsPtr& repairs() const { return m_state.repairs; }
    void applyRepairs(const QString& text, const RepairsPtr& repairs);
    // The project was opened with an audio file of another length: its repairs were left out.
    bool repairsDropped() const { return m_repairsDropped; }
    // Sequences and decks. Which one is shown is no edit, but undo goes back to where the edit was made.
    const std::vector<Sequence>& sequences() const { return m_state.sequences; }
    const Sequence& sequence() const { return m_state.seq(); }
    int currentSequence() const { return m_state.current; }
    void setCurrentSequence(int index);
    void setActiveDeck(int deck);
    void addSequence(const QString& name, bool copy); // after the current one, and goes there
    void removeSequence(int index);                   // not the last one
    void renameSequence(int index, const QString& name);
    void moveSequence(int from, int to);
    void applySequence(const QString& text, Sequence s, int mergeKey = -1); // the current one
    // Which effects the panel shows: 0: the end of the chain, 1: the active deck, 2: the block `fxBlock`
    enum class FxTarget { Master, Deck, Block };
    struct FxPlace { FxTarget target = FxTarget::Deck; int block = 0; bool operator==(const FxPlace&) const = default; };
    const ChainParams& paramsAt(const FxPlace& p) const;
    void applyParamsAt(const FxPlace& p, const QString& text, const ChainParams& params, int mergeKey, const std::vector<int>& blocks = {});
    const FxPlace& fxPlace() const { return m_fxPlace; }
    void setFxPlace(const FxPlace& p);
    void setFxBlocks(const std::vector<int>& ids); // the chosen ones; a change of the effects goes to all of them
    const std::vector<int>& fxBlocks() const { return m_fxBlocks; }
    int fxBlock() const { return m_fxBlocks.empty() ? 0 : m_fxBlocks.front(); }
    const ChainParams& fxParams() const { return paramsAt(m_fxPlace); }
    RenderPlanPtr fxPlan() const { return m_fxPlace.target == FxTarget::Master && m_program ? m_program->dry : m_plan; }
    void applyFx(const QString& text, const ChainParams& params, int mergeKey = -1);
    void clearBlockFx();
    // Automation of the place whose effects are shown. `deck`: for a view of the other deck
    const AutoLanes* lanesAt(const FxPlace& p, int deck = -1) const; // null: none
    const AutoLane* lane(const FxPlace& p, int param, int deck = -1) const { return findLane(lanesAt(p, deck), p.target == FxTarget::Block ? p.block : 0, param); }
    void applyLane(const FxPlace& p, const QString& text, AutoLane lane, int mergeKey = -1); // without points: it goes
    // The settings at the time shown: what is automated is read from its lane. A change of such a setting
    // (applyFx) puts a point there, or does nothing while playing.
    void setFxTime(int64_t t, bool moving);
    int64_t fxTime() const { return m_fxTime; }
    bool fxMoving() const { return m_fxMoving; }
    ChainParams fxShown() const;
    bool fxAutomated() const { return fxLanes() != nullptr; }
    void setLinked(int pair, bool on); // L and R move together (kLinkTrim, kLinkPan, kLinkVolume)
    QUndoStack* undoStack() { return &m_undo; }

    // Ready-made data for playback and export (rebuilt after each change).
    RenderPlanPtr plan() const { return m_plan; } // the active deck
    ChainParamsPtr paramsPtr() const { return m_paramsPtr; }
    RenderPlanPtr deckPlan(int deck) const { return m_deckPlans[size_t(deck)]; }
    ProgramPtr program() const { return m_program; } // null: plan() and paramsPtr() are all
    RenderPlanPtr playPlan() const { return m_program ? m_program->dry : m_plan; }
    ChainParamsPtr playParams() const { return m_program ? m_program->last() : m_paramsPtr; }
    FadeShape crossfadeShape() const { return m_xShape; }
    void setCrossfadeShape(FadeShape s);

    // File
    QString path() const { return m_path; }
    bool isModified() const { return !m_undo.isClean() || m_forcedModified; }
    bool save(const QString& path, QString* error);
    // Reads the file; the sources are listed in `missing` / `files` for the caller to load.
    struct FileSource { int id; QString path; QString relativePath; };
    bool load(const QString& path, std::vector<FileSource>* files, QString* error);
    // Time shifts of the project by source id; after loading they have to be made again.
    const std::map<int, TimeShiftPtr>& timeShifts() const { return m_shifts; }
    const std::map<int, TonePtr>& tones() const { return m_tones; } // test signals, likewise
    // Kept in the project file beside the edits, without undo: the memo, and presets of `kind` by name
    const QString& memo() const { return m_memo; }
    void setMemo(const QString& text);
    QJsonObject presets(const QString& kind) const { return m_presets.value(kind).toObject(); }
    void setPresets(const QString& kind, const QJsonObject& presets);
    void markLoaded(); // after the sources were loaded: clean undo state

signals:
    void changed();          // clips or params
    void fxPlaceChanged();
    void formatChanged();
    void modifiedChanged();
    void extrasChanged(); // memo or presets

private:
    friend class StateCommand;
    void setState(const EditState& s);
    void rebuild();
    void tidy(EditState& s) const;
    void push(const QString& text, EditState after, int mergeKey);

    int m_rate = 48000;
    SampleFormat m_format = SampleFormat::Int24;
    SourceMap m_sources;
    std::map<int, TimeShiftPtr> m_shifts;
    std::map<int, TonePtr> m_tones;
    int m_nextId = 1;
    EditState m_state;
    QUndoStack m_undo;
    FxPlace m_fxPlace;
    int64_t m_fxTime = 0;
    bool m_fxMoving = false;
    AutoLanesPtr fxLanes() const; // at work
    std::vector<int> m_fxBlocks;
    RenderPlanPtr m_plan;
    std::array<RenderPlanPtr, 2> m_deckPlans;
    ProgramPtr m_program;
    ChainParamsPtr m_paramsPtr;
    FadeShape m_xShape = FadeShape::EqualPower;
    QString m_path;
    bool m_forcedModified = false;
    QString m_memo;
    QJsonObject m_presets;
    std::map<int, int64_t> m_repairFrames; // length of each repaired source, from the project file
    bool m_repairsDropped = false;
    bool m_hadNotch = false; // opened from a version with the DC notch effect turned on
};

} // namespace tc
