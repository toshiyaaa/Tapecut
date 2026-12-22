// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Dialogs: new project, import check, export, settings, about.

#include "../core/AudioFile.h"
#include "../core/Exporter.h"
#include "../core/Project.h"

#include <QDialog>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QRadioButton;
class QSpinBox;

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
    ExportDialog(QWidget* parent, const Project& project, bool hasSelection, const QString& suggestedName);
    bool selectionOnly() const;
    std::vector<ExportTarget> targets() const; // with full paths
    void accept() override;

private:
    void updateState();
    const Project& m_project;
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

void showAbout(QWidget* parent);

} // namespace tc
