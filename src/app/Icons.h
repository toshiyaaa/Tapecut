// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Flat icons drawn in code, in the colours of the current look.

#include <QIcon>
#include <QString>

namespace Icons {

// Names: play, pause, stop, start, end, loop, zoomIn, zoomOut, zoomFit, zoomSel,
// fadeIn, fadeOut, cut, copy, paste, delete, split, undo, redo, import, export, open, save, newProject,
// settings, invert, mono, learn
QIcon make(const QString& name);

} // namespace Icons
