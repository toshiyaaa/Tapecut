// SPDX-License-Identifier: GPL-3.0-only
#include "ToolPalette.h"

#include "../app/Theme.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>

namespace tc {

namespace {

constexpr int kButton = 34, kGrip = 18, kSpace = 3, kMargin = 4;

class Grip : public QWidget {
public:
    explicit Grip(ToolPalette* palette) : QWidget(palette), m_palette(palette)
    {
        setObjectName(QStringLiteral("toolGrip"));
        setCursor(Qt::SizeAllCursor);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(underMouse() || m_drag ? Theme::colors().text : Theme::colors().muted);
        const bool flat = width() > height();
        const QPointF mid = QRectF(rect()).center();
        for (int i = -2; i <= 2; ++i)
            for (int j = 0; j < 2; ++j) {
                const double a = i * 5.0, b = j * 5.0 - 2.5;
                p.drawEllipse(mid + (flat ? QPointF(a, b) : QPointF(b, a)), 1.4, 1.4);
            }
    }
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }
    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button() == Qt::LeftButton) {
            m_pressed = true;
            m_from = e->globalPosition().toPoint();
            m_offset = m_from - m_palette->mapToGlobal(QPoint(0, 0));
        } else if (m_pressed) { // the other button calls the drag off
            end();
            emit m_palette->dragCancelled();
        }
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        const QPoint at = e->globalPosition().toPoint();
        if (m_pressed && (m_drag || (at - m_from).manhattanLength() >= QApplication::startDragDistance())) {
            m_drag = true;
            emit m_palette->dragged(at - m_offset, at);
        }
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        if (e->button() != Qt::LeftButton)
            return;
        const bool moved = m_drag;
        end();
        const QPoint at = e->globalPosition().toPoint();
        if (moved)
            emit m_palette->dropped(at - m_offset, at);
    }

private:
    void end()
    {
        m_pressed = m_drag = false;
        update();
    }
    ToolPalette* m_palette;
    bool m_pressed = false, m_drag = false;
    QPoint m_from, m_offset;
};

// With its key in the corner
class ToolButton : public QToolButton {
public:
    using QToolButton::QToolButton;

protected:
    void paintEvent(QPaintEvent* e) override
    {
        QToolButton::paintEvent(e);
        QPainter p(this);
        QFont f = font();
        f.setPointSizeF(7.5);
        f.setBold(true);
        p.setFont(f);
        p.setPen(isChecked() ? Theme::colors().onAccent : Theme::colors().muted);
        p.drawText(rect().adjusted(0, 0, -3, -1), Qt::AlignRight | Qt::AlignBottom, defaultAction()->shortcut().toString());
    }
};

} // namespace

ToolPalette::ToolPalette(const QList<QAction*>& tools, QWidget* parent) : QWidget(parent), m_count(int(tools.size()))
{
    setObjectName(QStringLiteral("toolPalette"));
    m_layout = new QBoxLayout(QBoxLayout::TopToBottom, this);
    m_layout->setContentsMargins(kMargin, kMargin, kMargin, kMargin);
    m_layout->setSpacing(kSpace);
    m_grip = new Grip(this);
    m_grip->setToolTip(tr("Drag to move the tools: left of the waveform, above it, below it, or anywhere as a window of their own. Right-click to choose the place."));
    m_layout->addWidget(m_grip);
    for (QAction* a : tools) {
        auto* b = new ToolButton(this);
        b->setDefaultAction(a);
        b->setIconSize(QSize(18, 18));
        b->setFixedSize(kButton, kButton - 2);
        b->setFocusPolicy(Qt::NoFocus);
        b->setToolTip(QStringLiteral("<b>%1</b>  (%2)<br>%3").arg(a->text(), a->shortcut().toString(QKeySequence::NativeText), a->statusTip()));
        m_layout->addWidget(b);
    }
    setUpright(true);
}

void ToolPalette::setUpright(bool on)
{
    m_layout->setDirection(on ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    m_grip->setFixedSize(on ? QSize(kButton, kGrip) : QSize(kGrip, kButton - 2));
    setFixedSize(sizeWhen(on));
}

QSize ToolPalette::sizeWhen(bool upright) const
{
    const int along = 2 * kMargin + kGrip + m_count * ((upright ? kButton - 2 : kButton) + kSpace);
    const int across = 2 * kMargin + (upright ? kButton : kButton - 2);
    return upright ? QSize(across, along) : QSize(along, across);
}

void ToolPalette::paintEvent(QPaintEvent*)
{
    if (!isWindow())
        return;
    QPainter p(this);
    p.fillRect(rect(), Theme::colors().panel);
    p.setPen(Theme::colors().accent);
    p.drawRect(rect().adjusted(0, 0, -1, -1));
}

void ToolPalette::contextMenuEvent(QContextMenuEvent* e)
{
    emit menuRequested(e->globalPos());
}

PlaceGhost::PlaceGhost(QWidget* parent)
    : QWidget(parent, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus)
{
    setAttribute(Qt::WA_ShowWithoutActivating);
    setWindowOpacity(0.45);
}

void PlaceGhost::paintEvent(QPaintEvent*)
{
    QPainter(this).fillRect(rect(), Theme::colors().accent);
}

} // namespace tc
