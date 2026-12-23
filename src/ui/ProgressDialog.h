// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The one progress window of Tapecut: what is done, a bar, the per cent beside it, and Cancel.

#include <QDialog>

#include <atomic>
#include <functional>

class QLabel;
class QPushButton;

namespace tc {

class ProgressBar;

class ProgressDialog : public QDialog {
    Q_OBJECT
public:
    ProgressDialog(const QString& text, QWidget* parent);
    void setText(const QString& text); // too long: shortened in the middle, the window keeps its size
    void setValue(int perMille);       // never goes back
    int percent() const;
    void reject() override;            // Cancel, Esc and the close button: asks the work to stop

signals:
    void cancelled();

private:
    QLabel *m_text, *m_percent;
    ProgressBar* m_bar;
    QPushButton* m_cancel;
};

namespace ui {

// Runs `work` on a thread; the window is shown when it takes more than 0.4 s. `progress` is 0..1000,
// `cancel` is set when the user cancels. Returns false when it was cancelled.
bool runWithProgress(QWidget* parent, const QString& label, std::atomic<int>& progress, std::atomic<bool>& cancel,
                     const std::function<void()>& work, const std::function<QString()>& labelNow = {});

} // namespace ui

} // namespace tc
