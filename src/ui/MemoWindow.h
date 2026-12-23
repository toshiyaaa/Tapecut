// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Notes about the project, in a window beside the program. They are kept in the project file.

#include "../core/Project.h"

#include <QDialog>

class QPlainTextEdit;

namespace tc {

class MemoWindow : public QDialog {
    Q_OBJECT
public:
    MemoWindow(Project* project, QWidget* parent);
    QPlainTextEdit* text() const { return m_text; }

signals:
    void saveRequested(); // Ctrl+S

private:
    void refresh();
    Project* m_project;
    QPlainTextEdit* m_text;
};

} // namespace tc
