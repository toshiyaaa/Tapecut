// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The program as a waveform: time ruler, clips, fades, selection, cursor and playhead.
// Fades are changed by dragging the small squares at the top corners of a clip.

#include "../core/Project.h"
#include "WaveData.h"

#include <QTimer>
#include <QWidget>

namespace tc {

class WaveformView : public QWidget {
    Q_OBJECT
public:
    explicit WaveformView(Project* project, QWidget* parent = nullptr);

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
    bool hasSelection() const { return m_selB > m_selA; }
    void setSelection(int64_t a, int64_t b);
    int64_t cursor() const { return m_cursor; }
    void setCursorFrame(int64_t t);
    void setPlayhead(int64_t t); // -1: hidden
    void setFollow(bool on) { m_follow = on; }

    int64_t frameAt(int x) const;
    // Index of the marker whose flag is at x (in the ruler), or -1.
    int markerAt(int x) const;
    static QColor markerColor();
    // Momentary peaks found for the compressor: red ticks until the clips change.
    void setClickMarks(std::vector<int64_t> at);
    int clickMarkCount() const { return int(m_clickMarks.size()); }
    int xOf(double frame) const;

signals:
    void viewChanged();
    void verticalZoomChanged(double z);
    void selectionChanged();
    void cursorMoved(int64_t t);
    void seekRequested(int64_t t);     // click in the ruler
    void contextMenuAt(const QPoint& globalPos, int64_t t);
    void message(const QString& text); // for the status bar
    void markerRenameRequested(int index); // double-click on a marker's flag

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
    enum class Drag { None, Select, FadeIn, FadeOut, Ruler, Marker };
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
    double m_start = 0, m_fpp = 256;
    double m_vzoom = 1.0;
    int64_t m_selA = 0, m_selB = 0, m_cursor = 0, m_playhead = -1;
    int64_t m_anchor = 0;
    bool m_follow = true;

    Drag m_drag = Drag::None;
    Handle m_dragHandle;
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

    // Column cache
    WaveColumns m_cols;
    bool m_colsValid = false;
    double m_colsStart = -1, m_colsFpp = -1;
    int m_colsWidth = -1;
};

} // namespace tc
