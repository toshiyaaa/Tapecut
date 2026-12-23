// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Time shift: speed or length of a part, with listening before it is done.

#include "../audio/Player.h"
#include "../core/TimeShift.h"

#include <QDialog>
#include <QTimer>

#include <atomic>
#include <memory>
#include <thread>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSlider;

namespace tc {

struct TimeShiftRange {
    ClipList original;       // the program at its original speed
    int64_t from = 0, to = 0; // the part, in `original`
    int64_t length = 0;      // of the part as it is now
    int64_t rest = 0;        // length of the program outside the part
    bool whole = true;       // the part is the whole program
    SourceMap sources;
    RepairsPtr repairs;
    FadeShape shape = FadeShape::EqualPower;
    ChainParamsPtr params;   // the effects heard while listening
    int rate = 48000;
};

class TimeShiftDialog : public QDialog {
    Q_OBJECT
public:
    TimeShiftDialog(const TimeShiftRange& range, QWidget* parent);
    ~TimeShiftDialog() override;

    int64_t outLength() const { return m_out; } // frames the part will have
    double speed() const;                       // per cent of the original
    bool voice() const; // speech; else music
    void setVoice(bool on);
    void setSpeed(double percent);
    void setOutLength(int64_t frames);
    void done(int result) override;

    // Listening (also used by the test)
    void play(int64_t at); // from this position in `original`
    void stop();
    bool isPlaying() const { return m_playing; }
    int64_t position() const; // in `original`
    void setCompare(bool original);

private:
    struct Preview {
        TimeShift shift;
        std::shared_ptr<Source> source;
        std::atomic<int64_t> ready{0};
        std::atomic<bool> cancel{false}, over{false}, ok{false};
        std::thread thread;
        ~Preview() { cancel = true; if (thread.joinable()) thread.join(); }
    };
    void changed();  // speed or length: texts, and the preview again
    void tick();
    bool startPlayer(const RenderPlanPtr& plan, int64_t from, int64_t stopAt);
    void showPosition(int64_t t);

    TimeShiftRange m_r;
    int64_t m_out;
    ShiftMode m_mode = ShiftMode::Linked;
    Player* m_player;
    std::unique_ptr<Preview> m_preview; // null: the original is heard
    bool m_playing = false, m_waiting = false, m_updating = false;
    int64_t m_start = 0, m_previewEnd = 0; // in `original`
    int64_t m_position = 0;
    QTimer m_timer, m_again;

    QSlider *m_speedSlider, *m_place;
    QDoubleSpinBox *m_speedBox, *m_lengthBox;
    QComboBox* m_kind;
    QLabel *m_info, *m_time, *m_state;
    QPushButton *m_play, *m_compare;
};

} // namespace tc
