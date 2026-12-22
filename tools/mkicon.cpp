// SPDX-License-Identifier: GPL-3.0-only
// Makes res/app_icon.ico from res/tapecut.svg: tapecut_mkicon <svg> <ico>
#include <QBuffer>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QSvgRenderer>
#include <QtEndian>

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    if (argc < 3)
        return 2;
    QSvgRenderer svg(QString::fromLocal8Bit(argv[1]));
    if (!svg.isValid())
        return 3;
    const int sizes[] = {16, 20, 24, 32, 40, 48, 64, 128, 256};
    QList<QByteArray> pngs;
    for (int s : sizes) {
        QImage img(s, s, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        svg.render(&p);
        p.end();
        QByteArray b;
        QBuffer buf(&b);
        buf.open(QIODevice::WriteOnly);
        img.convertToFormat(QImage::Format_ARGB32).save(&buf, "PNG");
        pngs << b;
    }
    QByteArray out;
    const auto u16 = [&](quint16 v) { out.append(char(v & 0xff)).append(char(v >> 8)); };
    const auto u32 = [&](quint32 v) { u16(quint16(v & 0xffff)); u16(quint16(v >> 16)); };
    const int n = int(pngs.size());
    u16(0); u16(1); u16(quint16(n));
    quint32 offset = 6 + 16 * n;
    for (int i = 0; i < n; ++i) {
        out.append(char(sizes[i] >= 256 ? 0 : sizes[i])).append(char(sizes[i] >= 256 ? 0 : sizes[i])).append(char(0)).append(char(0));
        u16(1); u16(32); u32(quint32(pngs[i].size())); u32(offset);
        offset += quint32(pngs[i].size());
    }
    for (const auto& b : pngs)
        out.append(b);
    QFile f(QString::fromLocal8Bit(argv[2]));
    if (!f.open(QIODevice::WriteOnly))
        return 4;
    f.write(out);
    return 0;
}
