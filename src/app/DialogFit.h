// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Every dialog opens in the middle of the screen and never larger than it, whatever the resolution and scaling.

#include <QFont>
#include <QRect>

class QApplication;
class QDialog;

namespace tc {

QFont dialogFont(); // a size larger than in the main window
void installDialogFit(QApplication& app); // for all dialogs from here on
// Fits one dialog into `available` and puts it in the middle. One that is too large scrolls; its buttons stay in sight.
void fitDialog(QDialog* d, const QRect& available);

} // namespace tc
