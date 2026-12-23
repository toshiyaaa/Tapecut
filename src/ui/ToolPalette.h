// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The editing tools in one row, upright or flat. Its grip drags it to the left of the waveform,
// above or below it, or out into a small window of its own.

#include <QAction>
#include <QBoxLayout>
#include <QList>
#include <QWidget>

namespace tc {

class ToolPalette : public QWidget {
    Q_OBJECT
public:
    enum class Place { Left, Top, Bottom, Floating };

    ToolPalette(const QList<QAction*>& tools, QWidget* parent);
    void setUpright(bool on);
    bool isUpright() const { return m_layout->direction() == QBoxLayout::TopToBottom; }
    QSize sizeWhen(bool upright) const;

signals:
    void dragged(const QPoint& topLeft, const QPoint& mouse); // global; where it would go
    void dropped(const QPoint& topLeft, const QPoint& mouse);
    void dragCancelled();
    void menuRequested(const QPoint& at);

protected:
    void paintEvent(QPaintEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;

private:
    QBoxLayout* m_layout;
    QWidget* m_grip;
    int m_count;
};

// Shows while dragging where the tools will be.
class PlaceGhost : public QWidget {
public:
    explicit PlaceGhost(QWidget* parent);

protected:
    void paintEvent(QPaintEvent*) override;
};

} // namespace tc
