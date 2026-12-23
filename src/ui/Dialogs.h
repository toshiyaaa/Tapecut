// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Dialogs: new project, import check, export, settings, about.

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

// ---- Import check: what the files hold, and what Tapecut will do with them
struct ImportFile {
    QString path;
    AudioInfo info;
};

class ImportCheckDialog : public QDialog {
    Q_OBJECT
public:
    enum class Place { End = 0, Cursor = 1, ReplaceSelection = 2 };
    ImportCheckDialog(QWidget* parent, const std::vector<ImportFile>& files, int projectRate, SampleFormat projectFormat,
                      int projectChannels, bool projectEmpty, bool hasSelection);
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
    bool selectionOnly() const;
    std::vector<ExportTarget> targets() const; // with full paths
    void accept() override;

private:
    void updateState();
    const Project& m_project;
    bool m_split;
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

// ---- Click removal: what was found, which of it to take out
// Clicks at the same moment (L and R) are one place. Each entry: indices into `clicks`, sorted by time.
std::vector<std::vector<size_t>> groupClicks(const std::vector<Click>& clicks, int rate);
bool clickWanted(const Click& c, int sensitivity, double maxMs, int rate);

class DeclickDialog : public QDialog {
    Q_OBJECT
public:
    DeclickDialog(const std::vector<Click>& clicks, int rate, QWidget* parent);
    std::vector<Click> chosen() const;    // ticked ones
    std::vector<int64_t> marks() const;   // their timeline frames, one per place
    int placeCount() const { return int(m_rows.size()); }

signals:
    void marksChanged(const std::vector<int64_t>& at);
    void showRequested(qint64 at);

private:
    void rebuild();
    void updateCount();
    std::vector<Click> m_clicks;
    int m_rate;
    std::vector<std::vector<size_t>> m_rows; // places shown in the list
    std::set<size_t> m_off;                  // unticked (first click of the place)
    QSlider* m_sens;
    QLabel* m_sensText;
    QDoubleSpinBox* m_maxMs;
    QTreeWidget* m_list;
    QLabel* m_count;
};

void showAbout(QWidget* parent);

} // namespace tc
