// SPDX-License-Identifier: GPL-3.0-only
#include "Icons.h"

#include "Theme.h"

#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

namespace Icons {

namespace {

// Draws the icon on a 24 x 24 grid.
void draw(QPainter& p, const QString& n, const QColor& c)
{
    QPen pen(c, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    const auto fillPoly = [&](std::initializer_list<QPointF> pts) {
        p.setBrush(c);
        p.setPen(Qt::NoPen);
        p.drawPolygon(QPolygonF(QList<QPointF>(pts)));
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
    };
    if (n == u"play") {
        fillPoly({{7, 4.5}, {19.5, 12}, {7, 19.5}});
    } else if (n == u"pause") {
        p.fillRect(QRectF(6.5, 5, 4, 14), c);
        p.fillRect(QRectF(13.5, 5, 4, 14), c);
    } else if (n == u"stop") {
        p.fillRect(QRectF(6, 6, 12, 12), c);
    } else if (n == u"start") {
        p.fillRect(QRectF(5, 5, 2.5, 14), c);
        fillPoly({{19, 5}, {8.5, 12}, {19, 19}});
    } else if (n == u"end") {
        p.fillRect(QRectF(16.5, 5, 2.5, 14), c);
        fillPoly({{5, 5}, {15.5, 12}, {5, 19}});
    } else if (n == u"loop") {
        QPainterPath path;
        path.moveTo(5, 13);
        path.lineTo(5, 9);
        path.quadTo(5, 6.5, 8, 6.5);
        path.lineTo(18, 6.5);
        path.moveTo(19, 11);
        path.lineTo(19, 15);
        path.quadTo(19, 17.5, 16, 17.5);
        path.lineTo(6, 17.5);
        p.drawPath(path);
        fillPoly({{16, 3.5}, {20, 6.5}, {16, 9.5}});
        fillPoly({{8, 14.5}, {4, 17.5}, {8, 20.5}});
    } else if (n == u"zoomIn" || n == u"zoomOut") {
        p.drawEllipse(QPointF(10, 10), 6, 6);
        p.drawLine(QPointF(14.5, 14.5), QPointF(20, 20));
        p.drawLine(QPointF(7, 10), QPointF(13, 10));
        if (n == u"zoomIn")
            p.drawLine(QPointF(10, 7), QPointF(10, 13));
    } else if (n == u"vzoomIn" || n == u"vzoomOut") {
        // A waveform with a vertical arrow and + / -
        p.drawLine(QPointF(7, 4), QPointF(7, 20));
        fillPoly({{7, 2.5}, {4, 6.5}, {10, 6.5}});
        fillPoly({{7, 21.5}, {4, 17.5}, {10, 17.5}});
        p.drawLine(QPointF(13.5, 12), QPointF(21, 12));
        if (n == u"vzoomIn")
            p.drawLine(QPointF(17.25, 8.25), QPointF(17.25, 15.75));
    } else if (n == u"vzoomFit") {
        p.drawLine(QPointF(4, 3.5), QPointF(20, 3.5));
        p.drawLine(QPointF(4, 20.5), QPointF(20, 20.5));
        p.drawLine(QPointF(12, 7), QPointF(12, 17));
        fillPoly({{12, 6}, {8.5, 10}, {15.5, 10}});
        fillPoly({{12, 18}, {8.5, 14}, {15.5, 14}});
    } else if (n == u"zoomFit") {
        p.drawLine(QPointF(4, 12), QPointF(20, 12));
        fillPoly({{4, 12}, {8, 8.5}, {8, 15.5}});
        fillPoly({{20, 12}, {16, 8.5}, {16, 15.5}});
        p.drawLine(QPointF(3, 5), QPointF(3, 19));
        p.drawLine(QPointF(21, 5), QPointF(21, 19));
    } else if (n == u"zoomSel") {
        p.drawRect(QRectF(5, 6, 14, 12));
        p.fillRect(QRectF(9, 9, 6, 6), c);
    } else if (n == u"fadeIn") {
        QPainterPath path;
        path.moveTo(3, 19);
        path.cubicTo(9, 19, 13, 5, 21, 5);
        p.drawPath(path);
        p.drawLine(QPointF(3, 20.5), QPointF(21, 20.5));
    } else if (n == u"fadeOut") {
        QPainterPath path;
        path.moveTo(3, 5);
        path.cubicTo(11, 5, 15, 19, 21, 19);
        p.drawPath(path);
        p.drawLine(QPointF(3, 20.5), QPointF(21, 20.5));
    } else if (n == u"cut") {
        p.drawEllipse(QPointF(7, 17), 3, 3);
        p.drawEllipse(QPointF(17, 17), 3, 3);
        p.drawLine(QPointF(9, 14.5), QPointF(17, 4));
        p.drawLine(QPointF(15, 14.5), QPointF(7, 4));
    } else if (n == u"copy") {
        p.drawRoundedRect(QRectF(8, 8, 11, 12), 1.5, 1.5);
        p.drawPolyline(QPolygonF({{5, 15}, {5, 4}, {14, 4}}));
    } else if (n == u"paste") {
        p.drawRoundedRect(QRectF(5, 6, 14, 15), 1.5, 1.5);
        p.fillRect(QRectF(9, 3.5, 6, 4), c);
    } else if (n == u"delete") {
        p.drawLine(QPointF(4, 7), QPointF(20, 7));
        p.drawPolyline(QPolygonF({{7, 7}, {8, 20}, {16, 20}, {17, 7}}));
        p.drawLine(QPointF(10, 4), QPointF(14, 4));
    } else if (n == u"split") {
        p.drawLine(QPointF(12, 3), QPointF(12, 21));
        fillPoly({{3, 12}, {8, 8}, {8, 16}});
        fillPoly({{21, 12}, {16, 8}, {16, 16}});
    } else if (n == u"undo" || n == u"redo") {
        p.save();
        if (n == u"redo") {
            p.translate(24, 0);
            p.scale(-1, 1);
        }
        QPainterPath path;
        path.moveTo(6, 9);
        path.lineTo(15, 9);
        path.cubicTo(22, 9, 22, 19, 15, 19);
        path.lineTo(9, 19);
        p.drawPath(path);
        fillPoly({{3, 9}, {8, 5}, {8, 13}});
        p.restore();
    } else if (n == u"import") {
        p.drawLine(QPointF(12, 3), QPointF(12, 15));
        fillPoly({{7, 11}, {12, 16.5}, {17, 11}});
        p.drawPolyline(QPolygonF({{4, 15}, {4, 20}, {20, 20}, {20, 15}}));
    } else if (n == u"export") {
        p.drawLine(QPointF(12, 16), QPointF(12, 5));
        fillPoly({{7, 8.5}, {12, 3}, {17, 8.5}});
        p.drawPolyline(QPolygonF({{4, 15}, {4, 20}, {20, 20}, {20, 15}}));
    } else if (n == u"open") {
        p.drawPolyline(QPolygonF({{3, 19}, {3, 5}, {9, 5}, {11, 7.5}, {19, 7.5}, {19, 10}}));
        p.drawPolygon(QPolygonF({{3, 19}, {6.5, 10.5}, {21.5, 10.5}, {18, 19}}));
    } else if (n == u"save") {
        p.drawRoundedRect(QRectF(4, 4, 16, 16), 2, 2);
        p.drawRect(QRectF(8, 4, 8, 5));
        p.drawRect(QRectF(7, 13, 10, 7));
    } else if (n == u"newProject") {
        p.drawPolyline(QPolygonF({{14, 3.5}, {6, 3.5}, {6, 20.5}, {18, 20.5}, {18, 8}, {14, 3.5}, {14, 8}, {18, 8}}));
        p.drawLine(QPointF(9.5, 14), QPointF(14.5, 14));
        p.drawLine(QPointF(12, 11.5), QPointF(12, 16.5));
    } else if (n == u"settings") {
        p.drawEllipse(QPointF(12, 12), 3, 3);
        for (int i = 0; i < 8; ++i) {
            p.save();
            p.translate(12, 12);
            p.rotate(i * 45);
            p.drawLine(QPointF(0, 6.5), QPointF(0, 9));
            p.restore();
        }
        p.drawEllipse(QPointF(12, 12), 6.5, 6.5);
    } else if (n == u"invert") {
        p.drawEllipse(QPointF(12, 12), 7.5, 7.5);
        p.drawLine(QPointF(6, 18), QPointF(18, 6));
    } else if (n == u"mono") {
        p.drawEllipse(QPointF(12, 12), 7.5, 7.5);
        p.drawText(QRectF(4, 4, 16, 16), Qt::AlignCenter, QStringLiteral("1"));
    } else if (n == u"learn") {
        p.drawPolyline(QPolygonF({{3, 15}, {6, 11}, {8, 16}, {10, 8}, {12, 17}, {14, 10}, {16, 15}, {18, 12}, {21, 14}}));
    } else if (n == u"marker") {
        // A flag on a pole
        p.drawLine(QPointF(7, 3.5), QPointF(7, 21));
        fillPoly({{7, 4}, {18.5, 4}, {15, 8.5}, {18.5, 13}, {7, 13}});
    } else if (n == u"folderUp") {
        p.drawLine(QPointF(12, 19.5), QPointF(12, 5.5));
        p.drawPolyline(QPolygonF({{6.5, 11}, {12, 5.5}, {17.5, 11}}));
    } else if (n == u"refresh") {
        QPainterPath path;
        path.arcMoveTo(QRectF(5, 5, 14, 14), 60);
        path.arcTo(QRectF(5, 5, 14, 14), 60, 280);
        p.drawPath(path);
        fillPoly({{12.5, 2.5}, {17.5, 6.5}, {12, 9.5}});
    } else if (n == u"wave") {
        p.setPen(QPen(c, 1.6, Qt::SolidLine, Qt::RoundCap));
        const double h[] = {3, 7, 11, 6, 9, 4, 8, 5};
        for (int i = 0; i < 8; ++i)
            p.drawLine(QPointF(4.5 + i * 2.15, 12 - h[i] / 2.0 * 1.4), QPointF(4.5 + i * 2.15, 12 + h[i] / 2.0 * 1.4));
    } else if (n == u"peak") {
        p.setPen(QPen(c, 1.6, Qt::SolidLine, Qt::RoundCap));
        const double h[] = {3, 4, 3, 15, 4, 3, 5, 3};
        for (int i = 0; i < 8; ++i)
            p.drawLine(QPointF(4.5 + i * 2.15, 13 - h[i] / 2.0), QPointF(4.5 + i * 2.15, 13 + h[i] / 2.0));
        fillPoly({{8.5, 2}, {13.5, 2}, {11, 4.6}});
    } else if (n == u"sidePanel") {
        p.drawRoundedRect(QRectF(3.5, 4.5, 17, 15), 2, 2);
        p.drawLine(QPointF(14, 4.5), QPointF(14, 19.5));
        p.drawLine(QPointF(16, 8.5), QPointF(18.5, 8.5));
        p.drawLine(QPointF(16, 12), QPointF(18.5, 12));
    }
}

QPixmap render(const QString& name, const QColor& color, int size)
{
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(size / 24.0, size / 24.0);
    QFont f = p.font();
    f.setPixelSize(11);
    f.setBold(true);
    p.setFont(f);
    draw(p, name, color);
    return pm;
}

} // namespace

QIcon make(const QString& name)
{
    const Theme::Colors& c = Theme::colors();
    QIcon icon;
    for (int size : {16, 20, 24, 32, 48, 64}) {
        icon.addPixmap(render(name, c.text, size), QIcon::Normal, QIcon::Off);
        icon.addPixmap(render(name, c.faint, size), QIcon::Disabled, QIcon::Off);
        icon.addPixmap(render(name, c.onAccent, size), QIcon::Normal, QIcon::On);
    }
    return icon;
}

} // namespace Icons
