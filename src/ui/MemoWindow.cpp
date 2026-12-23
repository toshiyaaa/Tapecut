// SPDX-License-Identifier: GPL-3.0-only
#include "MemoWindow.h"

#include "../app/DialogFit.h"
#include "../app/Theme.h"

#include <QDialogButtonBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QVBoxLayout>

namespace tc {

MemoWindow::MemoWindow(Project* project, QWidget* parent) : QDialog(parent), m_project(project)
{
    setFont(dialogFont());
    auto* lay = new QVBoxLayout(this);
    lay->setSpacing(10);
    m_text = new QPlainTextEdit(this);
    m_text->setTabChangesFocus(true);
    m_text->setPlaceholderText(tr("Notes about this project: what is left to do, who speaks where, and so on."));
    lay->addWidget(m_text, 1);
    auto* row = new QHBoxLayout;
    auto* note = Theme::makeLabel(tr("Saved together with the project (Ctrl+S)."), "muted", this);
    row->addWidget(note, 1);
    auto* close = new QPushButton(tr("Close"), this);
    close->setAutoDefault(false);
    row->addWidget(close);
    lay->addLayout(row);
    setMinimumSize(420, 300);
    resize(640, 480);
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(m_text, &QPlainTextEdit::textChanged, this, [this]() { m_project->setMemo(m_text->toPlainText()); });
    connect(new QShortcut(QKeySequence::Save, this), &QShortcut::activated, this, &MemoWindow::saveRequested);
    connect(project, &Project::extrasChanged, this, &MemoWindow::refresh);
    connect(project, &Project::modifiedChanged, this, &MemoWindow::refresh); // the name, after it was saved
    refresh();
}

void MemoWindow::refresh()
{
    const QString name = m_project->path().isEmpty() ? QString() : QFileInfo(m_project->path()).completeBaseName();
    setWindowTitle(name.isEmpty() ? tr("Memo") : tr("Memo: %1").arg(name));
    if (m_text->toPlainText() != m_project->memo())
        m_text->setPlainText(m_project->memo());
}

} // namespace tc
