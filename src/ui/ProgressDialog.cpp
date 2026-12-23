// SPDX-License-Identifier: GPL-3.0-only
#include "ProgressDialog.h"

#include "../app/DialogFit.h"
#include "../app/Theme.h"
#include "Busy.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <thread>

namespace tc {

static constexpr int kWidth = 580;

class ProgressBar : public QWidget {
public:
    explicit ProgressBar(QWidget* parent) : QWidget(parent) { setFixedHeight(22); }
    int value = 0; // 0..1000

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Theme::Colors& c = Theme::colors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath track;
        track.addRoundedRect(r, 6, 6);
        p.fillPath(track, c.meterBg);
        p.setClipPath(track); // the filled part keeps the round ends at any width
        p.fillRect(QRectF(r.left(), r.top(), r.width() * value / 1000.0, r.height()), c.accent);
        p.setClipping(false);
        p.setPen(QPen(c.border, 1));
        p.drawPath(track);
    }
};

ProgressDialog::ProgressDialog(const QString& text, QWidget* parent) : QDialog(parent)
{
    setWindowTitle(QStringLiteral("Tapecut"));
    setWindowModality(Qt::WindowModal);
    setFont(dialogFont()); // the texts are measured here
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(24, 22, 24, 20);
    lay->setSpacing(16);
    m_text = new QLabel(this);
    lay->addWidget(m_text);
    auto* row = new QHBoxLayout;
    row->setSpacing(12);
    m_bar = new ProgressBar(this);
    row->addWidget(m_bar, 1);
    m_percent = new QLabel(QStringLiteral("0 %"), this);
    QFont f = m_percent->font();
    f.setPointSizeF(f.pointSizeF() * 1.2);
    f.setBold(true);
    m_percent->setFont(f);
    m_percent->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_percent->setFixedWidth(QFontMetrics(f).horizontalAdvance(QStringLiteral("100 %")) + 6); // the bar never changes its length
    row->addWidget(m_percent);
    lay->addLayout(row);
    auto* last = new QHBoxLayout;
    last->addStretch(1);
    m_cancel = new QPushButton(tr("Cancel"), this);
    m_cancel->setAutoDefault(false);
    connect(m_cancel, &QPushButton::clicked, this, &ProgressDialog::reject);
    last->addWidget(m_cancel);
    lay->addLayout(last);
    setFixedWidth(kWidth);
    setText(text);
}

void ProgressDialog::setText(const QString& text)
{
    m_text->setText(m_text->fontMetrics().elidedText(text, Qt::ElideMiddle, kWidth - 52));
}

void ProgressDialog::setValue(int perMille)
{
    perMille = std::clamp(perMille, 0, 1000);
    if (perMille <= m_bar->value)
        return;
    m_bar->value = perMille;
    m_bar->update();
    m_percent->setText(QStringLiteral("%1 %").arg(percent()));
}

int ProgressDialog::percent() const { return m_bar->value / 10; }

void ProgressDialog::reject()
{
    if (!m_cancel->isEnabled())
        return;
    m_cancel->setEnabled(false); // the window goes when the work has stopped
    setText(tr("Cancelling…"));
    emit cancelled();
}

namespace ui {

bool runWithProgress(QWidget* parent, const QString& label, std::atomic<int>& progress, std::atomic<bool>& cancel,
                     const std::function<void()>& work, const std::function<QString()>& labelNow)
{
    std::atomic<bool> done{false};
    std::thread th([&]() {
        work();
        done = true;
    });
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QElapsedTimer clock;
    clock.start();
    const QString key = QStringLiteral("work");
    const auto tell = [&]() { Busy::set(key, cancel ? ProgressDialog::tr("Cancelling…") : labelNow ? labelNow() : label, progress > 0 ? std::min(progress.load(), 990) : -1); };
    while (!done && clock.elapsed() < 400) {
        tell(); // quick work: no window, and no clicks into the program meanwhile
        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    QApplication::restoreOverrideCursor();
    if (!done) {
        ProgressDialog dlg(label, parent);
        QObject::connect(&dlg, &ProgressDialog::cancelled, &dlg, [&]() { cancel = true; });
        QEventLoop loop;
        QTimer timer;
        QObject::connect(&timer, &QTimer::timeout, &loop, [&]() {
            if (!done)
                tell();
            if (labelNow && !cancel)
                dlg.setText(labelNow());
            dlg.setValue(done && !cancel ? 1000 : std::min(progress.load(), 990)); // 100 % only when it is finished
            if (done)
                loop.quit();
        });
        dlg.show();
        timer.start(30);
        loop.exec();
        timer.stop();
        if (!cancel) // let the full bar be seen
            QTimer::singleShot(150, &loop, &QEventLoop::quit), loop.exec();
    }
    th.join();
    Busy::clear(key);
    return !cancel;
}

} // namespace ui

} // namespace tc
