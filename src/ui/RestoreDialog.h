// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// An old recording made into a high-resolution file: how strongly, with listening before it is done.

#include "../audio/Player.h"
#include "../core/Restore.h"

#include <QDialog>
#include <QTimer>

#include <atomic>
#include <memory>
#include <thread>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QSlider;

namespace tc {

class PresetBar;
class Project;

struct RestoreRange {
    RenderPlanPtr plan;
    int64_t from = 0, to = 0; // the range; the analysis has a little more around it, for the joins
    RestoreAnalysis analysis;
    ChainParamsPtr params; // the effects heard while listening
    int channels = 2;
    QString path;          // suggested
    QStringList inUse;     // files of the project: never written over
    Project* project = nullptr; // for its presets
};

class RestoreDialog : public QDialog {
    Q_OBJECT
public:
    RestoreDialog(const RestoreRange& range, QWidget* parent);
    ~RestoreDialog() override;

    RestoreOptions options() const;
    void setOptions(const RestoreOptions& o); // as own settings
    PresetBar* presets() const { return m_presets; }
    void setStrength(int strength); // 0..2, 3: own settings
    QString path() const;
    WriteFormat format() const;
    bool replace() const; // the result takes the place of the range
    void accept() override;
    void done(int result) override;

    // Listening (also used by the test)
    void play(int64_t at); // timeline frame
    void stop();
    bool isPlaying() const { return m_playing; }
    int64_t position() const;
    void setCompare(bool original);

private:
    struct Preview {
        std::shared_ptr<Source> source;
        std::atomic<int64_t> ready{0};
        std::atomic<bool> cancel{false};
        std::thread thread;
        ~Preview() { cancel = true; if (thread.joinable()) thread.join(); }
    };
    void changed(); // heard anew from the same place
    void tick();
    void showPosition(int64_t t);

    RestoreRange m_r;
    int64_t m_from, m_to;
    int m_rate;
    Player* m_player;
    std::unique_ptr<Preview> m_preview; // null: the recording as it is
    bool m_playing = false, m_waiting = false, m_setting = false;
    int64_t m_start = 0, m_end = 0, m_position = 0;
    QTimer m_timer, m_again;

    PresetBar* m_presets = nullptr;
    QRadioButton* m_strength[4];
    QSlider *m_noise, *m_clarity, *m_treble, *m_place;
    QCheckBox *m_clicks, *m_hum, *m_replace;
    QLineEdit* m_path;
    QComboBox *m_rateBox, *m_bits;
    QLabel *m_time, *m_state;
    QPushButton *m_play, *m_compare;
};

} // namespace tc
