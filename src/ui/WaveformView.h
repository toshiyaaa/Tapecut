// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The program as a waveform: time ruler, clips, fades, selection, cursor and playhead.
// Fades are changed by dragging the small squares at the top corners of a clip.

#include "../core/MasterSound.h"
#include "../core/Project.h"
#include "WaveData.h"

#include <QTimer>
#include <QWidget>

namespace tc {

class WaveformView : public QWidget {
    Q_OBJECT
public:
    // Deck 0 or 1, or the track of the master: kMaster, with the sound that reaches it
    static constexpr int kMaster = 2;
    WaveformView(Project* project, int deck, QWidget* parent = nullptr, MasterSound* master = nullptr);
    bool isMaster() const { return m_deck == kMaster; }

    // View
    double viewStart() const { return m_start; }
    double framesPerPixel() const { return m_fpp; }
    int64_t visibleFrames() const { return int64_t(m_fpp * laneWidth()); }
    void setView(double start, double fpp);
    void zoomBy(double factor, double anchorFrame);
    void zoomFit();
    void zoomToSelection();
    void scrollToFrame(int64_t t); // keeps t in view
    // Vertical (level) zoom: 1 = full scale fills the lane, up to 256 (+48 dB)
    void setVerticalZoom(double z);
    double verticalZoom() const { return m_vzoom; }
    void zoomVerticalStep(int steps); // 3 dB a step
    void fitVertical();               // the loudest part on screen fills the lane

    // Selection and cursor
    int64_t selStart() const { return m_selA; }
    int64_t selEnd() const { return m_selB; }
    bool hasSelection() const; // of the program
    bool hasRange() const { return m_selB > m_selA; } // also one after its end, where nothing is yet
    int64_t reach() const; // the cursor goes this far
    void setSelection(int64_t a, int64_t b);
    int64_t cursor() const { return m_cursor; }
    void setCursorFrame(int64_t t);
    void setPlayhead(int64_t t); // -1: hidden
    // Scrolls along with the playhead. When the user looks somewhere else it waits until the playhead is in
    // view again, or until followAgain().
    void setFollow(bool on) { m_follow = on; }
    bool looksAway() const { return m_away; }
    void followAgain() { m_away = false; }
    bool rulerHeld() const { return m_drag == Drag::Ruler; }

    int64_t frameAt(int x) const;
    // Index of the marker whose flag is at x (in the ruler), or -1.
    int markerAt(int x) const;
    static QColor markerColor();
    // Momentary peaks found for the compressor: red ticks until the clips change.
    // Blocks chosen in the list or by clicking their names above the waveform
    void setChosenBlocks(const std::vector<int>& ids);
    int blockNameAt(const QPoint& p) const; // 0: not on a name
    // What the left button does on the waveform
    enum class Tool { Move, Range, Forward, Ripple, Razor, Erase, Level, Scrub, Hand, Zoom };
    void setTool(Tool tool);
    void setSpeedTag(const QString& text); // over the waveform while playing fast or backward
    QString speedTag() const { return m_speedTag; }
    Tool tool() const { return m_tool; }
    Qt::CursorShape cursorShapeNow() const { return QWidget::cursor().shape(); }
    // The cursor was put somewhere after the range was selected: playback starts there.
    bool cursorIsNewer() const { return m_cursorNewer; }
    void setClickMarks(std::vector<int64_t> at);
    int clickMarkCount() const { return int(m_clickMarks.size()); }
    int xOf(double frame) const;

    // Automation: the line of one setting, of the place whose effects are shown (WaveAutomation.cpp)
    void setAutomation(bool on, int param);
    void setAutoPoint(int index); // the chosen one, -1: none
    const std::vector<int>& autoChosen() const { return m_autoChosen; } // all that are chosen, in order
    QRect autoRect() const;
    double autoY(double value) const;

    int deck() const { return m_deck; }
    void setDropHere(bool on) { m_dropHere = on; update(); } // blocks of the other deck are over this one

signals:
    void autoPointChosen(int index);
    void autoMenuAt(const QPoint& globalPos);
    void activated(); // about to be used: its deck has to be the active one
    void overOtherDeck(bool on);
    void blocksToOtherDeck(int64_t delta);
    void viewChanged();
    void verticalZoomChanged(double z);
    void selectionChanged();
    void cursorMoved(int64_t t);
    void seekRequested(int64_t t);     // click in the ruler
    void contextMenuAt(const QPoint& globalPos, int64_t t);
    void message(const QString& text); // for the status bar
    void markerRenameRequested(int index); // double-click on a marker's flag
    void blockClicked(int id, Qt::KeyboardModifiers modifiers);
    void blockRenameRequested(int id);
    void crossfadeClicked(int join, const QPoint& globalPos); // the clip that begins there
    void blocksMoveRequested(int before);    // the chosen ones were dropped between two others; 0: at the end
    void blocksChosen(const std::vector<int>& ids);
    void splitRequested(int64_t t);
    void eraseRequested(int id, bool close); // a block; 0: the empty space that is selected
    void scrubStarted(int64_t t);
    void scrubMoved(int64_t t);
    void scrubEnded();
    void blocksShiftRequested(int64_t delta); // ... were dragged in time

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    enum class Drag { None, Select, FadeIn, FadeOut, Ruler, Marker, Block, Trim, Level, Scrub, Hand, Zoom, AutoPoint, AutoBend, AutoBox };
    struct Handle { int clip = -1; bool fadeIn = true; int x = 0; };

    int laneWidth() const { return width(); }
    QRect lanesRect() const;
    int64_t snap(int64_t t, int x) const;
    bool handleAt(const QPoint& p, Handle* h) const;
    void clampView();
    void ensureColumns();
    void drawRuler(QPainter& p);
    void drawLevelScale(QPainter& p, int y0, int laneH, double half, bool labels);
    void drawClips(QPainter& p, const QRect& lanes);
    void autoScroll();

    Project* m_project;
    int m_deck, m_rulerH; // only the upper deck has a time ruler
    bool m_toOther = false, m_dropHere = false;
    MasterSound* m_master;
    const DeckState& deckState() const // nothing to edit on the master
    {
        static const DeckState none;
        return isMaster() ? none : m_project->sequence().decks[size_t(m_deck)];
    }
    const ChainParams& trackParams() const { return isMaster() ? m_project->sequence().master : deckState().params; }
    bool masterChosen() const { return m_project->sequence().dual && m_project->fxPlace().target == Project::FxTarget::Master; }
    const ClipList& deckClips() const { return deckState().clips; }
    const BlockData& deckBlocks() const { return deckState().blocks; }
    double m_start = 0, m_fpp = 256;
    double m_vzoom = 1.0;
    int64_t m_selA = 0, m_selB = 0, m_cursor = 0, m_playhead = -1;
    int64_t m_anchor = 0;
    bool m_follow = false, m_away = false, m_paging = false;

    Drag m_drag = Drag::None;
    Handle m_dragHandle;
    std::vector<int> m_chosen;
    int m_dragBlock = 0;
    int m_dropBefore = -1; // where the dragged blocks would go (-1: nowhere yet, 0: the end)
    Tool m_tool = Tool::Range;
    bool m_cursorNewer = false;
    bool toolPress(QMouseEvent* e, int64_t t); // true: done
    // An end of a block that can be dragged, or one side of a cut inside it (`join`: the clip that begins there)
    struct End {
        int id = 0;
        bool start = false;
        int join = -1;
        int x = 0;
        bool operator==(const End&) const = default;
    };
    bool edgeAt(const QPoint& p, End* end) const;
    int cutMarkAt(const QPoint& p) const; // the block whose plus is there (0: none)
    QRect cutMark(const BlockSpan& s, const QRect& lanes) const;
    int crossfadeAt(const QPoint& p, bool joins) const; // the clip that begins there (-1: none); `joins`: also where blocks only meet
    void drawEnds(QPainter& p, const QRect& lanes);
    int64_t beyondEnd(const End& end) const; // how much more of the recording there is
    End m_hoverEnd, m_dragEnd;
    int m_hoverFade = -1, m_pressFade = -1;
    bool m_trimmed = false;
    void dragTrim(const QPoint& pos, Qt::KeyboardModifiers modifiers);
    void toolCursor();
    BlockData m_dragData;
    double m_dragFrom = 0;
    QString m_speedTag;
    QString m_tag; // shown beside the mouse
    int m_hoverX = -1; // where the scissors would cut
    bool m_moving = false;
    double m_pressFrame = 0;
    int64_t m_moveDelta = 0;
    std::vector<BlockSpan> m_moveSpans; // all blocks, whole, as the drag began
    int blockToMoveAt(const QPoint& p) const;
    void dragBlocks(const QPoint& pos, Qt::KeyboardModifiers modifiers);
    void drawMovedBlocks(QPainter& p, const QRect& lanes);
    void drawBlocks(QPainter& p, const QRect& lanes, bool names);
    ClipList m_dragClips; // before the fade drag
    int m_mergeKey = 5000;
    int m_dragMarker = -1;
    MarkerList m_dragMarkers;
    void drawMarkers(QPainter& p, const QRect& lanes);
    void drawClickMarks(QPainter& p, const QRect& lanes);
    std::vector<int64_t> m_clickMarks;
    ClipList m_clickMarkClips;
    QPoint m_pressPos;
    QPoint m_mousePos;
    QTimer m_scrollTimer;

    bool m_autoOn = false;
    int m_autoParam = 0, m_autoPoint = -1;
    AutoLane m_autoLane;           // before the drag
    std::vector<int> m_autoMoves;  // points that are dragged
    std::vector<int> m_autoChosen, m_boxBase;
    size_t m_autoCount = 0;        // of the line when they were chosen
    bool m_noBox = false;
    bool boxWanted(const QPoint& pos) const; // Selection tool, beside the line: a frame around points
    void boxDrag(const QPoint& pos);
    void choosePoints(std::vector<int> points, int first);
    const AutoLane* autoLane() const;
    bool autoSpan(int64_t* from, int64_t* to) const;
    double autoStill() const;
    bool autoHit(const QPoint& pos, int* point, int* segment) const;
    bool autoPress(QMouseEvent* e);
    void autoDrag(const QPoint& pos, Qt::KeyboardModifiers modifiers);
    void drawAutomation(QPainter& p);

    // Column cache
    WaveColumns m_cols;
    bool m_colsValid = false;
    double m_colsStart = -1, m_colsFpp = -1;
    int m_colsWidth = -1;
};

} // namespace tc
