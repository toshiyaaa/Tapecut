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
    } else if (n == u"toolMove") {
        fillPoly({{6, 2.5}, {6, 19}, {10, 15.2}, {12.8, 21.5}, {15.6, 20.2}, {12.9, 14.2}, {18.2, 14.2}});
    } else if (n == u"toolRange") { // an I-beam
        p.drawLine(QPointF(12, 5), QPointF(12, 19));
        p.drawPolyline(QPolygonF({{8, 3.5}, {10.5, 3.5}, {12, 5}, {13.5, 3.5}, {16, 3.5}}));
        p.drawPolyline(QPolygonF({{8, 20.5}, {10.5, 20.5}, {12, 19}, {13.5, 20.5}, {16, 20.5}}));
    } else if (n == u"toolForward") { // everything from here on
        p.drawRect(QRectF(2.5, 7, 6, 10));
        p.drawLine(QPointF(11.5, 12), QPointF(18, 12));
        fillPoly({{22, 12}, {16.5, 7.5}, {16.5, 16.5}});
    } else if (n == u"toolRipple") { // an edge that takes the rest along
        p.drawPolyline(QPolygonF({{9, 4}, {5, 4}, {5, 20}, {9, 20}}));
        p.drawLine(QPointF(9, 12), QPointF(17, 12));
        fillPoly({{21.5, 12}, {16, 7.5}, {16, 16.5}});
    } else if (n == u"toolRazor") { // scissors
        p.drawEllipse(QPointF(6, 6.5), 2.8, 2.8);
        p.drawEllipse(QPointF(6, 17.5), 2.8, 2.8);
        p.drawLine(QPointF(8.2, 8.3), QPointF(20.5, 18));
        p.drawLine(QPointF(8.2, 15.7), QPointF(20.5, 6));
    } else if (n == u"toolLevel") {
        p.drawLine(QPointF(4, 12), QPointF(20, 12));
        fillPoly({{12, 1.5}, {7.8, 7.5}, {16.2, 7.5}});
        fillPoly({{12, 22.5}, {7.8, 16.5}, {16.2, 16.5}});
    } else if (n == u"toolErase") {
        p.drawPolygon(QPolygonF({{9, 19}, {3.5, 13.5}, {13, 4}, {20, 11}, {12, 19}}));
        p.drawLine(QPointF(8.3, 8.7), QPointF(15.3, 15.7));
        p.drawLine(QPointF(9, 20), QPointF(20.5, 20));
    } else if (n == u"toolScrub") { // a loudspeaker over a track
        fillPoly({{4, 6.5}, {7, 6.5}, {11, 3}, {11, 14}, {7, 10.5}, {4, 10.5}});
        p.drawArc(QRectF(9.5, 5, 7, 7), -60 * 16, 120 * 16);
        p.drawArc(QRectF(8, 2.5, 12, 12), -55 * 16, 110 * 16);
        p.drawLine(QPointF(6, 19), QPointF(18, 19));
        fillPoly({{2.5, 19}, {6.5, 16.2}, {6.5, 21.8}});
        fillPoly({{21.5, 19}, {17.5, 16.2}, {17.5, 21.8}});
    } else if (n == u"toolHand") {
        QPainterPath hand(QPointF(7.5, 13));
        hand.lineTo(4.8, 10.6);
        hand.quadTo(3, 10.8, 3.8, 12.8);
        hand.lineTo(8, 19);
        hand.quadTo(9.2, 21, 12, 21);
        hand.lineTo(14, 21);
        hand.quadTo(18.8, 21, 18.8, 16);
        hand.lineTo(18.8, 7.5);
        p.drawPath(hand);
        p.drawLine(QPointF(7.5, 13), QPointF(7.5, 5));
        p.drawLine(QPointF(11.3, 11), QPointF(11.3, 3));
        p.drawLine(QPointF(15.1, 11), QPointF(15.1, 4));
    } else if (n == u"toolZoom") {
        p.drawEllipse(QPointF(10, 10), 6, 6);
        p.drawLine(QPointF(14.5, 14.5), QPointF(20.5, 20.5));
    } else if (n == u"faster") {
        fillPoly({{3, 5}, {12, 12}, {3, 19}});
        fillPoly({{12, 5}, {21, 12}, {12, 19}});
    } else if (n == u"fasterBack") {
        fillPoly({{21, 5}, {12, 12}, {21, 19}});
        fillPoly({{12, 5}, {3, 12}, {12, 19}});
    } else if (n == u"playReturn") { // play, and back to where it began
        p.drawLine(QPointF(4, 4), QPointF(4, 20));
        p.drawPolyline(QPolygonF({{8, 7}, {19, 7}, {19, 16}, {12, 16}}));
        fillPoly({{7, 16}, {12.5, 11.8}, {12.5, 20.2}});
    } else if (n == u"playStay") { // play, and stay there
        p.drawLine(QPointF(3.5, 12), QPointF(12, 12));
        fillPoly({{16.5, 12}, {11, 7.8}, {11, 16.2}});
        p.drawLine(QPointF(20, 4), QPointF(20, 20));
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
    } else if (n == u"link") { // two links of a chain
        p.drawRoundedRect(QRectF(2.5, 8.5, 11, 7), 3.5, 3.5);
        p.drawRoundedRect(QRectF(10.5, 8.5, 11, 7), 3.5, 3.5);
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
    } else if (n == u"restore") {
        // A record, with a sparkle at its corner
        p.drawEllipse(QPointF(10.5, 13.5), 8, 8);
        p.drawEllipse(QPointF(10.5, 13.5), 2.4, 2.4);
        fillPoly({{19, 1.5}, {20.2, 4.8}, {23.5, 6}, {20.2, 7.2}, {19, 10.5}, {17.8, 7.2}, {14.5, 6}, {17.8, 4.8}});
    } else if (n == u"timeShift") {
        // A clock with an arrow both ways under it
        p.drawEllipse(QPointF(12, 8.8), 6.3, 6.3);
        p.drawPolyline(QPolygonF({{12, 5.2}, {12, 8.8}, {14.6, 10.2}}));
        p.drawLine(QPointF(5, 19.5), QPointF(19, 19.5));
        fillPoly({{2.5, 19.5}, {6.5, 16.8}, {6.5, 22.2}});
        fillPoly({{21.5, 19.5}, {17.5, 16.8}, {17.5, 22.2}});
    } else if (n == u"panelFold" || n == u"panelOpen") {
        // The panel at the left with an arrow: into the edge (fold) or out of it (open)
        p.drawRoundedRect(QRectF(3.5, 4.5, 17, 15), 2, 2);
        p.drawLine(QPointF(8.5, 4.5), QPointF(8.5, 19.5));
        const double tip = n == u"panelFold" ? 12.5 : 16.5, back = n == u"panelFold" ? 16.0 : 13.0;
        p.drawPolyline(QPolygonF({QPointF(back, 8.5), QPointF(tip, 12), QPointF(back, 15.5)}));
    } else if (n == u"sidePanel") {
        p.drawRoundedRect(QRectF(3.5, 4.5, 17, 15), 2, 2);
        p.drawLine(QPointF(10, 4.5), QPointF(10, 19.5));
        p.drawLine(QPointF(5.5, 8.5), QPointF(8, 8.5));
        p.drawLine(QPointF(5.5, 12), QPointF(8, 12));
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
