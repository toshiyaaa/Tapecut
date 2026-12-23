// SPDX-License-Identifier: GPL-3.0-only
#include "DialogFit.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QMessageBox>
#include <QPointer>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace tc {

namespace {

constexpr double kLarger = 1.22;

// Larger letters, and the sizes set in code to match
void enlarge(QDialog* d)
{
    if (d->property("tc_large").toBool())
        return;
    d->setProperty("tc_large", true);
    const double base = QApplication::font().pointSizeF(), large = dialogFont().pointSizeF();
    d->setFont(dialogFont());
    for (QWidget* w : d->findChildren<QWidget*>()) { // with a style sheet the font is not always handed down
        QFont f = w->font();
        if (std::abs(f.pointSizeF() - base) < 0.01) {
            f.setPointSizeF(large);
            w->setFont(f);
        }
    }
    if (auto* box = qobject_cast<QMessageBox*>(d)) // short questions get some width, long texts still wrap
        if (auto* grid = qobject_cast<QGridLayout*>(box->layout()))
            grid->addItem(new QSpacerItem(500, 0, QSizePolicy::Minimum, QSizePolicy::Fixed), grid->rowCount(), 0, 1, std::max(1, grid->columnCount()));
    if (d->minimumWidth() > 0 && d->minimumWidth() < d->maximumWidth())
        d->setMinimumWidth(int(d->minimumWidth() * kLarger));
    if (d->testAttribute(Qt::WA_Resized))
        d->resize(d->size() * kLarger);
}

// Room for the title bar and the borders; an estimate until Windows has made the frame
QSize frameOf(const QDialog* d)
{
    const QSize known = d->frameGeometry().size() - d->size();
    return known.height() > 0 ? known : QSize(4, d->style()->pixelMetric(QStyle::PM_TitleBarHeight, nullptr, d) + 8);
}

void centre(QDialog* d, const QRect& available)
{
    const QSize frame = frameOf(d), whole = d->size() + frame;
    const int x = available.x() + std::max(0, (available.width() - whole.width()) / 2);
    const int y = available.y() + std::max(0, (available.height() - whole.height()) / 2);
    d->move(x, y);
}

// Everything but the row of buttons goes into a scroll area
void makeScrollable(QDialog* d)
{
    auto* lay = qobject_cast<QVBoxLayout*>(d->layout());
    if (!lay || d->property("tc_scrolls").toBool())
        return;
    d->setProperty("tc_scrolls", true);
    QWidget* buttons = nullptr;
    if (QLayoutItem* last = lay->count() ? lay->itemAt(lay->count() - 1) : nullptr; last && qobject_cast<QDialogButtonBox*>(last->widget())) {
        buttons = last->widget();
        lay->removeWidget(buttons);
    }
    const QMargins m = lay->contentsMargins();
    auto* scroll = new QScrollArea(d);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    auto* inner = new QWidget;
    inner->setLayout(lay); // takes the widgets along
    lay->setContentsMargins(0, 0, 6, 0);
    scroll->setWidget(inner);
    auto* outer = new QVBoxLayout(d);
    outer->setContentsMargins(m);
    outer->addWidget(scroll, 1);
    if (buttons)
        outer->addWidget(buttons);
    scroll->show();
}

class Fitter : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        const bool polish = e->type() == QEvent::Polish;
        if (!polish && (e->type() != QEvent::Show || e->spontaneous()))
            return false;
        auto* d = qobject_cast<QDialog*>(o);
        if (!d || !d->isWindow() || qobject_cast<QFileDialog*>(d))
            return false;
        if (polish) {
            enlarge(d);
            return false;
        }
        const auto fit = [](QDialog* x) {
            const QWidget* parent = x->parentWidget();
            const QScreen* s = parent ? parent->window()->screen() : x->screen();
            if (s)
                fitDialog(x, s->availableGeometry());
        };
        fit(d);
        QTimer::singleShot(0, d, [d, fit]() { if (d->isVisible()) fit(d); }); // now with the real frame
        return false;
    }
};

} // namespace

QFont dialogFont()
{
    QFont f = QApplication::font();
    f.setPointSizeF(f.pointSizeF() * kLarger);
    return f;
}

void fitDialog(QDialog* d, const QRect& available)
{
    const QSize most = available.size() - frameOf(d);
    const bool plain = qobject_cast<QMessageBox*>(d);
    // What the content needs; wrapped texts need more height the narrower it gets
    QSize least = d->minimumSizeHint().expandedTo(d->minimumSize());
    if (QLayout* lay = d->layout(); lay && lay->hasHeightForWidth())
        least.setHeight(std::max(least.height(), lay->totalMinimumHeightForWidth(std::min(std::max(d->width(), least.width()), most.width()))));
    if (least.width() > most.width() || least.height() > most.height()) {
        QSize wanted = d->size().expandedTo(least);
        if (!plain) {
            makeScrollable(d);
            wanted.rwidth() += d->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, d) + 10;
        }
        d->setMinimumSize(d->minimumSize().boundedTo(most));
        d->resize(wanted.boundedTo(most));
    } else if (d->width() > most.width() || d->height() > most.height()) {
        d->resize(d->size().boundedTo(most));
    }
    centre(d, available);
}

void installDialogFit(QApplication& app)
{
    app.installEventFilter(new Fitter(&app));
}

} // namespace tc
