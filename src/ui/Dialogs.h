// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Dialogs: new project, import check, export, settings, about.

#include "../core/Tone.h"
#include "../core/AudioFile.h"
#include "../core/Exporter.h"
#include "../core/Project.h"
#include "../dsp/Declick.h"

#include <QDialog>

#include <set>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QRadioButton;
class QSlider;
class QSpinBox;
class QTreeWidget;

namespace tc {

// ---- New project: rate, bit depth, channels (also shown before the first import)
class NewProjectDialog : public QDialog {
    Q_OBJECT
public:
    NewProjectDialog(QWidget* parent, int rate, SampleFormat fmt, int channels, const QString& note = {});
    int rate() const;
    SampleFormat sampleFormat() const;
    int channels() const;

private:
    void updateSummary();
    QButtonGroup* m_rate;
    QButtonGroup* m_format;
    QButtonGroup* m_channels;
    QLabel* m_summary;
};

// ---- Test signal: a tone or noise, 1 minute long
// Before blocks are bounced: with the effects of the deck or without, and what is lost
class BounceDialog : public QDialog {
    Q_OBJECT
public:
    // `deck`: "" with a single deck. `others`: more blocks are on the deck
    BounceDialog(QWidget* parent, int blocks, const QString& deck, bool deckHasEffects, bool others);
    bool withDeck() const;
    void setWithDeck(bool on);

private:
    QButtonGroup* m_what;
};

class ToneDialog : public QDialog {
    Q_OBJECT
public:
    enum class Place { Cursor = 0, Start = 1, End = 2, Range = 3 };
    ToneDialog(QWidget* parent, int rate, int channels, double referenceDb, bool hasRange = false);
    Tone tone() const;
    Place place() const;

private:
    void kindChanged();
    int m_projectRate;
    QButtonGroup *m_kind, *m_channels, *m_place;
    QDoubleSpinBox *m_hz, *m_level;
    QLabel* m_note;
};

// ---- Import check: what the files hold, and what Tapecut will do with them
struct ImportFile {
    QString path;
    AudioInfo info;
};

class ImportCheckDialog : public QDialog {
    Q_OBJECT
public:
    enum class Place { End = 0, Cursor = 1, ReplaceSelection = 2, Range = 3 }; // Range: into it, its length stays
    ImportCheckDialog(QWidget* parent, const std::vector<ImportFile>& files, int projectRate, SampleFormat projectFormat,
                      int projectChannels, bool projectEmpty, bool hasRange, bool hasSelection, Place first);
    Place place() const;
    // Text of what will happen for one file (also used in tests and the status bar).
    static QStringList notesFor(const AudioInfo& info, int projectRate, SampleFormat projectFormat, int projectChannels);

private:
    QButtonGroup* m_place = nullptr;
};

// ---- Export
class ExportDialog : public QDialog {
    Q_OBJECT
public:
    ExportDialog(QWidget* parent, const Project& project, bool hasSelection, const QString& suggestedName,
                 bool splitChannels = false); // splitChannels: L and R as two mono files (name_L, name_R)
    // One file for each unit (group or block); `chosen`: the blocks whose units are ticked at first (none: all)
    ExportDialog(QWidget* parent, const Project& project, const std::vector<BlockUnit>& units, const std::vector<int>& chosen);
    bool selectionOnly() const;
    std::vector<ExportTarget> targets() const; // with full paths
    std::vector<std::pair<int, std::vector<ExportTarget>>> unitTargets() const; // index of the unit, its files
    bool highQuality() const;
    void accept() override;

private:
    ExportDialog(QWidget* parent, const Project& project, bool hasSelection, const QString& suggestedName, bool splitChannels,
                 const std::vector<BlockUnit>& units, const std::vector<int>& chosen);
    void updateState();
    std::vector<ExportTarget> targetsFor(const QString& name) const;
    const Project& m_project;
    bool m_split;
    std::vector<BlockUnit> m_units;
    QTreeWidget* m_unitList = nullptr;
    QRadioButton* m_fine = nullptr;
    QCheckBox* m_number = nullptr;
    QRadioButton* m_all;
    QRadioButton* m_sel;
    QLineEdit* m_folder;
    QLineEdit* m_name;
    QCheckBox* m_wav;
    QCheckBox* m_aiff;
    QCheckBox* m_mp3;
    QComboBox* m_rate;
    QComboBox* m_bits;
    QCheckBox* m_dither;
    QComboBox* m_mp3Mode;
    QComboBox* m_mp3Rate;
    QComboBox* m_mp3Vbr;
    QLabel* m_mp3Note;
    QLabel* m_info;
};

// ---- Settings
class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(QWidget* parent);
    void accept() override;
    bool languageChanged() const { return m_languageChanged; }

private:
    QComboBox* m_language;
    QComboBox* m_theme;
    QComboBox* m_device;
    QComboBox* m_join;
    QDoubleSpinBox* m_joinMs;
    QComboBox* m_fade;
    QComboBox* m_xfade;
    QCheckBox* m_confirm;
    QCheckBox* m_follow;
    QSpinBox* m_threads;
    QLabel* m_cache;
    bool m_languageChanged = false;
};

// ---- Gain for a range (clip gain)
class GainDialog : public QDialog {
    Q_OBJECT
public:
    explicit GainDialog(QWidget* parent);
    double gainDb() const;

private:
    QDoubleSpinBox* m_gain;
};

// ---- Normalize to an average level (loudness or RMS)
class NormalizeDialog : public QDialog {
    Q_OBJECT
public:
    // Levels measured before the effects; `limiterOn`, `ceilingDb`: the limiter as it is set now.
    NormalizeDialog(double lufs, double rmsDb, double peakDb, bool limiterOn, double ceilingDb, QWidget* parent);
    bool useLufs() const;
    double target() const;
    double gainDb() const;
    bool turnOnLimiter() const; // the peaks would go above the ceiling and the user wants the limiter on

private:
    void refreshResult();
    double m_lufs, m_rms, m_peak, m_ceiling;
    bool m_limiterOn;
    QComboBox* m_method;
    QDoubleSpinBox* m_target;
    QLabel* m_result;
    QCheckBox* m_limit;
};

// ---- Momentary peaks: what was found, which of it to take out
class DeclickDialog : public QDialog {
    Q_OBJECT
public:
    DeclickDialog(const std::vector<Click>& clicks, int rate, QWidget* parent);
    std::vector<Click> chosen() const;    // ticked ones
    std::vector<int64_t> marks() const;   // their timeline frames, one per place
    int placeCount() const { return int(m_rows.size()); }

signals:
    void marksChanged(const std::vector<int64_t>& at);
    void showRequested(qint64 at, double ms); // so much of it across the screen

private:
    void rebuild();
    void updateCount();
    std::vector<Click> m_clicks;
    int m_rate;
    std::vector<std::vector<size_t>> m_rows; // places shown in the list
    std::set<size_t> m_off;                  // unticked (first click of the place)
    QCheckBox *m_needles, *m_hits;
    QSlider* m_sens;
    QLabel* m_sensText;
    QDoubleSpinBox* m_maxMs;
    QTreeWidget* m_list;
    QLabel* m_count;
};

void showAbout(QWidget* parent);

} // namespace tc
