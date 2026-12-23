// SPDX-License-Identifier: GPL-3.0-only
// MainWindow: project files, import / export, editing commands and playback.
#include "MainWindow.h"

#include "../app/AppSettings.h"
#include "../app/Icons.h"
#include "../app/Theme.h"
#include "../core/Exporter.h"
#include "../dsp/Analysis.h"
#include "Dialogs.h"
#include "EffectsPanel.h"
#include "Hardware.h"
#include "SidePanel.h"
#include "UiHelpers.h"
#include "WaveformView.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QEventLoop>
#include <QProgressDialog>
#include <QPushButton>
#include <QTimer>
#include <QSettings>
#include <QSplitter>
#include <QUrl>
#include <QDialogButtonBox>
#include <QTextBrowser>
#include <QVBoxLayout>

#include <atomic>
#include <cmath>
#include <thread>

namespace tc {

namespace {

// Loads files as sources at the project rate, with a progress dialog. Failed ones are null.
std::vector<std::shared_ptr<Source>> loadAll(QWidget* parent, const QStringList& paths, int rate, QStringList* errors, bool* cancelled)
{
    std::vector<std::shared_ptr<Source>> out(size_t(paths.size()));
    std::vector<QString> errs(size_t(paths.size()));
    std::atomic<int> progress{0};
    std::atomic<bool> cancel{false};
    std::atomic<int> current{0};
    const QString cache = AppSettings::cacheDir();
    ui::runWithProgress(parent, ui::tr2("Reading audio…"), progress, cancel, [&]() {
        for (int i = 0; i < paths.size() && !cancel; ++i) {
            current = i;
            LoadProgress lp;
            lp.cancel = &cancel;
            lp.progress = [&, i](double v) { progress = int((i + v) * 1000.0 / paths.size()); };
            out[size_t(i)] = loadSource(paths[i], rate, cache, lp, &errs[size_t(i)]);
        }
    }, [&]() { return ui::tr2("Reading %1…").arg(QFileInfo(paths[std::min<int>(current, int(paths.size()) - 1)]).fileName()); });
    if (cancelled)
        *cancelled = cancel;
    for (int i = 0; i < paths.size(); ++i)
        if (!out[size_t(i)] && !cancel)
            errors->append(QStringLiteral("%1: %2").arg(QFileInfo(paths[i]).fileName(), errs[size_t(i)]));
    return out;
}

} // namespace

// ---------------------------------------------------------------- project files

bool MainWindow::maybeSave()
{
    if (!m_project->isModified() || m_project->isEmpty())
        return true;
    const auto r = QMessageBox::question(this, QStringLiteral("Tapecut"), tr("Save the changes to the project?"),
                                         QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (r == QMessageBox::Save)
        return save();
    return r == QMessageBox::Discard;
}

void MainWindow::newProjectWith(int rate, SampleFormat f, int channels)
{
    stopPlay();
    m_project->reset(rate, f, channels);
    m_project->setCrossfadeShape(AppSettings::crossfadeShape());
    m_formatConfirmed = true;
    m_clipboard.clear();
    m_wave->setSelection(0, 0);
    m_wave->setCursorFrame(0);
    m_wave->zoomFit();
    updateActions();
    updateTitle();
}

void MainWindow::newProject()
{
    if (!maybeSave())
        return;
    NewProjectDialog d(this, m_project->rate(), m_project->sampleFormat(), m_project->channels());
    if (d.exec() != QDialog::Accepted)
        return;
    newProjectWith(d.rate(), d.sampleFormat(), d.channels());
    m_message->setText(tr("New project: %1. Import audio with Ctrl+I or drop files.").arg(formatSummary(d.rate(), d.sampleFormat(), d.channels())));
}

void MainWindow::open()
{
    if (!maybeSave())
        return;
    const QString path = QFileDialog::getOpenFileName(this, tr("Open project"), AppSettings::lastFolder("project"),
                                                      tr("Tapecut projects (*.tapecut)"));
    if (!path.isEmpty())
        openProject(path);
}

bool MainWindow::openProject(const QString& path)
{
    stopPlay();
    std::vector<Project::FileSource> files;
    QString err;
    {
        Project probe; // read it first, so a bad file changes nothing
        if (!probe.load(path, &files, &err)) {
            QMessageBox::warning(this, tr("Open project"), err);
            return false;
        }
    }
    if (!m_project->load(path, &files, &err))
        return false;
    const QDir base = QFileInfo(path).absoluteDir();
    QStringList paths;
    std::vector<int> ids;
    QStringList missing;
    for (const auto& f : files) {
        QString p = f.path;
        if (!QFileInfo::exists(p) && !f.relativePath.isEmpty() && QFileInfo::exists(base.filePath(f.relativePath)))
            p = base.filePath(f.relativePath);
        if (!QFileInfo::exists(p)) {
            const auto r = QMessageBox::question(this, tr("Open project"),
                                                 tr("This file was not found:\n%1\n\nLook for it?").arg(QDir::toNativeSeparators(f.path)));
            if (r == QMessageBox::Yes) {
                const QString found = QFileDialog::getOpenFileName(this, QFileInfo(f.path).fileName(), base.absolutePath(), audioFileFilter());
                if (!found.isEmpty())
                    p = found;
            }
        }
        if (QFileInfo::exists(p)) {
            paths << p;
            ids.push_back(f.id);
        } else {
            missing << QFileInfo(f.path).fileName();
        }
    }
    QStringList errors;
    const auto loaded = loadAll(this, paths, m_project->rate(), &errors, nullptr);
    SourceMap map;
    for (size_t i = 0; i < loaded.size(); ++i) {
        if (!loaded[i])
            continue;
        loaded[i]->id = ids[i];
        map[ids[i]] = loaded[i];
    }
    m_project->replaceSources(map);
    m_project->markLoaded();
    m_formatConfirmed = true;
    m_wave->setSelection(0, 0);
    m_wave->setCursorFrame(0);
    m_wave->zoomFit();
    AppSettings::addRecentProject(path);
    AppSettings::setLastFolder("project", QFileInfo(path).absolutePath());
    rebuildRecent();
    updateTitle();
    updateActions();
    errors << missing;
    if (!errors.isEmpty())
        QMessageBox::warning(this, tr("Open project"),
                             tr("Some audio files could not be loaded. Their clips are shown in red and play as silence.\n\n%1").arg(errors.join(QLatin1Char('\n'))));
    m_message->setText(m_project->repairsDropped()
                           ? tr("Opened %1. An audio file has changed since, so its waveform repairs were left out.").arg(QFileInfo(path).fileName())
                           : tr("Opened %1").arg(QFileInfo(path).fileName()));
    return true;
}

bool MainWindow::save()
{
    if (m_project->path().isEmpty())
        return saveAs();
    QString err;
    if (!m_project->save(m_project->path(), &err)) {
        QMessageBox::warning(this, tr("Save project"), err);
        return false;
    }
    m_message->setText(tr("Saved %1").arg(QFileInfo(m_project->path()).fileName()));
    return true;
}

bool MainWindow::saveAs()
{
    QString suggested = m_project->path();
    if (suggested.isEmpty() && !m_project->sources().empty())
        suggested = QDir(AppSettings::lastFolder("project")).filePath(QFileInfo(m_project->sources().begin()->second->path).completeBaseName() + QStringLiteral(".tapecut"));
    const QString path = QFileDialog::getSaveFileName(this, tr("Save project"), suggested.isEmpty() ? AppSettings::lastFolder("project") : suggested,
                                                      tr("Tapecut projects (*.tapecut)"));
    if (path.isEmpty())
        return false;
    QString err;
    if (!m_project->save(path, &err)) {
        QMessageBox::warning(this, tr("Save project"), err);
        return false;
    }
    AppSettings::addRecentProject(path);
    AppSettings::setLastFolder("project", QFileInfo(path).absolutePath());
    rebuildRecent();
    updateTitle();
    m_message->setText(tr("Saved %1. The project refers to the original audio files; keep them.").arg(QFileInfo(path).fileName()));
    return true;
}

void MainWindow::rebuildRecent()
{
    if (!m_recentMenu)
        return;
    m_recentMenu->clear();
    const QStringList recent = AppSettings::recentProjects();
    for (const QString& p : recent) {
        QAction* a = m_recentMenu->addAction(QDir::toNativeSeparators(p));
        connect(a, &QAction::triggered, this, [this, p]() {
            if (maybeSave())
                openProject(p);
        });
    }
    m_recentMenu->setEnabled(!recent.isEmpty());
}

// ---------------------------------------------------------------- import / export

void MainWindow::importDialog()
{
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Import audio"), AppSettings::lastFolder("import"), audioFileFilter());
    if (paths.isEmpty())
        return;
    AppSettings::setLastFolder("import", QFileInfo(paths.first()).absolutePath());
    importFiles(paths);
}

bool MainWindow::importFiles(const QStringList& paths, bool ask)
{
    std::vector<ImportFile> files;
    QStringList errors;
    for (const QString& p : paths) {
        QString err;
        auto r = openAudio(p, &err);
        if (!r) {
            errors << QStringLiteral("%1: %2").arg(QFileInfo(p).fileName(), err);
            continue;
        }
        files.push_back({p, r->info()});
    }
    if (files.empty()) {
        if (!errors.isEmpty() && ask)
            QMessageBox::warning(this, tr("Import"), errors.join(QLatin1Char('\n')));
        return false;
    }
    const AudioInfo& first = files.front().info;
    bool checked = false;
    if (!m_formatConfirmed) {
        // No project yet: it takes the format of the first file, and the user checks it.
        const int rate = ui::snapRate(first.sampleRate);
        const SampleFormat fmt = first.hasSampleFormat() ? first.sampleFormat() : SampleFormat::Int24;
        const int ch = std::min(first.channels, 2);
        if (ask) {
            NewProjectDialog d(this, rate, fmt, ch,
                               tr("A project is made for “%1” (%2). The format follows the file; change it if needed.")
                                   .arg(QFileInfo(files.front().path).fileName(), formatSummary(first.sampleRate, fmt, first.channels)));
            if (d.exec() != QDialog::Accepted)
                return false;
            newProjectWith(d.rate(), d.sampleFormat(), d.channels());
            checked = files.size() == 1 && d.rate() == first.sampleRate && d.channels() == ch && first.type != FileType::Mp3;
        } else {
            newProjectWith(rate, fmt, ch);
            checked = true;
        }
    }
    const auto differs = [this](const AudioInfo& i) {
        return i.sampleRate != m_project->rate() || i.type == FileType::Mp3 || i.channels != m_project->channels() ||
               bitsOf(m_project->sampleFormat()) != i.bits || isFloat(m_project->sampleFormat()) != i.floatSamples;
    };
    bool anyDiff = false;
    for (const auto& f : files)
        anyDiff = anyDiff || differs(f.info);
    ImportCheckDialog::Place place = ImportCheckDialog::Place::End;
    if (ask && !checked && (anyDiff || AppSettings::confirmSameFormat())) {
        ImportCheckDialog d(this, files, m_project->rate(), m_project->sampleFormat(), m_project->channels(), m_project->isEmpty(),
                            m_wave->hasSelection());
        if (d.exec() != QDialog::Accepted)
            return false;
        place = d.place();
    }

    QStringList toLoad;
    for (const auto& f : files)
        toLoad << f.path;
    bool cancelled = false;
    const auto loaded = loadAll(this, toLoad, m_project->rate(), &errors, &cancelled);
    if (cancelled)
        return false;
    ClipList piece;
    for (const auto& s : loaded) {
        if (!s)
            continue;
        const int id = m_project->addSource(s);
        piece.push_back(Clip{id, 0, s->frames});
    }
    if (!piece.empty()) {
        m_project->replaceSources(m_project->sources()); // the plan sees the new sources
        ClipList clips = m_project->clips();
        int64_t at = totalLength(clips);
        if (place == ImportCheckDialog::Place::Cursor) {
            at = m_wave->cursor();
        } else if (place == ImportCheckDialog::Place::ReplaceSelection && m_wave->hasSelection()) {
            erase(clips, m_wave->selStart(), m_wave->selEnd());
            at = m_wave->selStart();
        }
        const bool wasEmpty = clips.empty();
        insert(clips, at, piece);
        m_project->applyClips(tr("Import"), clips);
        m_wave->setSelection(at, at + totalLength(piece));
        m_wave->setCursorFrame(at);
        if (wasEmpty)
            m_wave->zoomFit();
        QStringList names;
        for (const auto& f : files)
            names << QFileInfo(f.path).fileName();
        m_message->setText(tr("Imported %1").arg(names.join(QStringLiteral(", "))));
    }
    if (!errors.isEmpty() && ask)
        QMessageBox::warning(this, tr("Import"), tr("Some files could not be imported:\n\n%1").arg(errors.join(QLatin1Char('\n'))));
    return !piece.empty();
}

void MainWindow::exportDialog()
{
    if (m_project->length() == 0)
        return;
    ExportDialog d(this, *m_project, m_wave->hasSelection(), suggestedExportName());
    if (d.exec() != QDialog::Accepted)
        return;
    exportTo(d.targets(), d.selectionOnly());
}

void MainWindow::exportSplitDialog()
{
    if (m_project->length() == 0)
        return;
    ExportDialog d(this, *m_project, m_wave->hasSelection(), suggestedExportName(), true);
    if (d.exec() != QDialog::Accepted)
        return;
    exportTo(d.targets(), d.selectionOnly());
}

QString MainWindow::suggestedExportName() const
{
    QString name = m_project->path().isEmpty() ? QString() : QFileInfo(m_project->path()).completeBaseName();
    if (name.isEmpty() && !m_project->sources().empty())
        name = QFileInfo(m_project->sources().begin()->second->path).completeBaseName() + QStringLiteral("_edit");
    return name.isEmpty() ? QStringLiteral("tapecut") : name;
}

bool MainWindow::exportTo(const std::vector<ExportTarget>& targets, bool selectionOnly, QString* report)
{
    ExportJob job;
    job.plan = m_project->plan();
    job.params = m_project->paramsPtr();
    job.projectRate = m_project->rate();
    job.from = selectionOnly && m_wave->hasSelection() ? m_wave->selStart() : 0;
    job.to = selectionOnly && m_wave->hasSelection() ? m_wave->selEnd() : m_project->length();
    job.targets = targets;
    job.threads = AppSettings::exportThreads();
    std::atomic<int> progress{0};
    std::atomic<bool> cancel{false};
    ExportResult result;
    ui::runWithProgress(this, tr("Exporting…"), progress, cancel, [&]() {
        result = runExport(job, [&](double v) { progress = int(v * 1000); }, &cancel);
    });
    QStringList names;
    for (const auto& t : targets)
        names << QFileInfo(t.path).fileName();
    if (!result.ok) {
        if (report)
            *report = result.error;
        else if (!result.cancelled)
            QMessageBox::warning(this, tr("Export"), result.error);
        m_message->setText(result.cancelled ? tr("Export cancelled.") : tr("Export failed."));
        return false;
    }
    const double audioSecs = double(result.frames) / m_project->rate();
    const QString text = tr("Exported %1 (%2) in %3 s — %4 × real time. Highest peak %5 dBFS.")
                             .arg(names.join(QStringLiteral(", ")), timeText(result.frames, m_project->rate()))
                             .arg(result.seconds, 0, 'f', 1)
                             .arg(audioSecs / std::max(0.001, result.seconds), 0, 'f', 0)
                             .arg(result.peakDb, 0, 'f', 1);
    m_message->setText(text);
    if (report) {
        *report = text;
        return true;
    }
    QMessageBox box(QMessageBox::Information, tr("Export"), text, QMessageBox::Ok, this);
    QPushButton* openFolder = box.addButton(tr("Open the folder"), QMessageBox::ActionRole);
    box.exec();
    if (box.clickedButton() == openFolder)
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(targets.front().path).absolutePath()));
    return true;
}

void MainWindow::showSettings()
{
    SettingsDialog d(this);
    if (d.exec() != QDialog::Accepted)
        return;
    Theme::apply(*qApp, AppSettings::theme());
    m_joinMode->setCurrentIndex(int(AppSettings::joinMode()));
    m_joinMs->setValue(AppSettings::joinMs());
    m_wave->setFollow(AppSettings::followPlayhead());
    m_project->setCrossfadeShape(AppSettings::crossfadeShape());
    if (d.languageChanged())
        QMessageBox::information(this, tr("Settings"), tr("The language changes the next time Tapecut starts."));
}

void MainWindow::showVerticalZoom(double z)
{
    if (!m_vzoomBtn)
        return;
    const double db = 20.0 * std::log10(z);
    m_vzoomBtn->setText(z <= 1.0 ? tr("Height ×1") : tr("Height ×%1  +%2 dB").arg(QString::number(z, 'f', z < 10 ? 1 : 0), QString::number(db, 'f', 0)));
    m_vzoomBtn->setProperty("active", z > 1.0);
    m_vzoomBtn->style()->unpolish(m_vzoomBtn);
    m_vzoomBtn->style()->polish(m_vzoomBtn);
}

void MainWindow::showShortcuts()
{
    struct Group { QString title; QList<QAction*> actions; };
    const QList<Group> groups = {
        {tr("Playback"), {aPlay, aPlayFrom, aPlayToEnd, aPlayAround, aLoop, aBypass}},
        {tr("Moving"), {aHome, aEnd, aLeft, aRight, aLeftFine, aRightFine, aPrevCut, aNextCut, aSelStart, aSelEnd, aPageLeft, aPageRight}},
        {tr("Selecting"), {aInPoint, aOutPoint, aExtLeft, aExtRight, aExtPrevCut, aExtNextCut, aSelToStart, aSelToEnd, aSelAll, aSelNone}},
        {tr("Editing"), {aCut, aCopy, aPaste, aDelete, aDuplicate, aSilence, aTrim, aSplit, aUndo, aRedo}},
        {tr("Processing"), {aFadeIn, aFadeOut, aXfade, aGain, aNormalize, aNormalizeAvg, aRemoveDc, aDeclick}},
        {tr("Markers"), {aAddMarker, aPrevMarker, aNextMarker, aShowMarkers}},
        {tr("View and meters"), {aZoomIn, aZoomOut, aZoomSel, aZoomFit, aTaller, aShorter, aVFit, aVReset, aMeterReset, aSidePanel, aShowMedia}},
        {tr("Channels and effects"), aTabs + QList<QAction*>{aToggleMono}},
        {tr("Files"), {aNew, aOpen, aSave, aSaveAs, aImport, aExport, aExportSplit, aSettings, aHelpStart, aShortcuts}},
    };
    QString html = QStringLiteral("<table cellspacing='0' cellpadding='2'>");
    for (const Group& g : groups) {
        html += QStringLiteral("<tr><td colspan='2'><br><b>%1</b></td></tr>").arg(g.title.toHtmlEscaped());
        for (QAction* a : g.actions) {
            QStringList keys;
            for (const QKeySequence& k : a->shortcuts())
                keys << k.toString(QKeySequence::NativeText);
            QString name = a->text().remove(QLatin1Char('&'));
            if (name.startsWith(tr("Undo")))
                name = tr("Undo");
            else if (name.startsWith(tr("Redo")))
                name = tr("Redo");
            html += QStringLiteral("<tr><td style='padding-right:18px'><span style='font-family:Consolas'><b>%1</b></span></td><td>%2</td></tr>")
                        .arg(keys.join(QStringLiteral("  /  ")).toHtmlEscaped(), name.toHtmlEscaped());
        }
    }
    html += QStringLiteral("</table><p>") +
            tr("Mouse: drag to select (it snaps to clip edges; hold Alt to stop that), Shift+click to extend, double-click a clip to select it, "
               "click the time ruler to move the playhead. Wheel: scroll; Ctrl+wheel: zoom; Shift+wheel or Alt+wheel: vertical zoom. "
               "Drag the small squares at the top corners of a clip to make its fades.")
                .toHtmlEscaped() +
            QStringLiteral("</p><p>") +
            tr("Knobs: drag up or down (Shift: fine), wheel, or arrow keys; double-click returns to the default; right-click to type a value.").toHtmlEscaped() +
            QStringLiteral("</p>");
    QDialog d(this);
    d.setWindowTitle(tr("Keyboard shortcuts"));
    auto* lay = new QVBoxLayout(&d);
    auto* text = new QTextBrowser(&d);
    text->setHtml(html);
    lay->addWidget(text);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Close, &d);
    box->button(QDialogButtonBox::Close)->setText(tr("Close"));
    connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    lay->addWidget(box);
    d.resize(640, 720);
    d.exec();
}

// ---------------------------------------------------------------- editing

JoinSettings MainWindow::joinSettings() const
{
    JoinSettings js;
    js.mode = AppSettings::joinMode();
    js.frames = int64_t(AppSettings::joinMs() * 0.001 * m_project->rate());
    js.shape = AppSettings::fadeShape();
    if (js.frames <= 0)
        js.mode = JoinMode::None;
    return js;
}

void MainWindow::editClips(const QString& text, const std::function<void(ClipList&)>& f)
{
    ClipList clips = m_project->clips();
    f(clips);
    mergeAdjacent(clips);
    if (clips != m_project->clips())
        m_project->applyClips(text, clips);
}

void MainWindow::copySel()
{
    if (!m_wave->hasSelection())
        return;
    m_clipboard = extract(m_project->clips(), m_wave->selStart(), m_wave->selEnd());
    updateActions();
    m_message->setText(tr("Copied %1").arg(timeText(totalLength(m_clipboard), m_project->rate())));
}

void MainWindow::cutSel()
{
    if (!m_wave->hasSelection())
        return;
    copySel();
    deleteSel();
}

void MainWindow::deleteSel()
{
    if (!m_wave->hasSelection())
        return;
    const int64_t a = m_wave->selStart(), b = m_wave->selEnd();
    const JoinSettings js = joinSettings();
    editClips(tr("Delete"), [&](ClipList& c) {
        erase(c, a, b);
        treatJoin(c, a, js);
    });
    m_wave->setSelection(a, a);
    m_wave->setCursorFrame(a);
}

void MainWindow::paste()
{
    if (m_clipboard.empty())
        return;
    int64_t at = m_wave->cursor();
    const bool replace = m_wave->hasSelection();
    const int64_t a = m_wave->selStart(), b = m_wave->selEnd();
    if (replace)
        at = a;
    const int64_t len = totalLength(m_clipboard);
    const JoinSettings js = joinSettings();
    editClips(tr("Paste"), [&](ClipList& c) {
        if (replace)
            erase(c, a, b);
        insert(c, at, m_clipboard);
        if (at > 0)
            treatJoin(c, at, js);
        if (at + len < totalLength(c))
            treatJoin(c, at + len, js);
    });
    m_wave->setSelection(at, at + len);
    m_wave->setCursorFrame(at + len);
}

void MainWindow::silenceSel()
{
    if (!m_wave->hasSelection())
        return;
    const int64_t a = m_wave->selStart(), b = m_wave->selEnd();
    const JoinSettings js = joinSettings();
    editClips(tr("Make silent"), [&](ClipList& c) {
        erase(c, a, b);
        insert(c, a, ClipList{Clip{-1, 0, b - a}});
        if (js.mode != JoinMode::None) {
            JoinSettings fades = js;
            fades.mode = JoinMode::Fades; // silence has nothing to crossfade with
            if (a > 0)
                treatJoin(c, a, fades);
            if (b < totalLength(c))
                treatJoin(c, b, fades);
        }
    });
}

void MainWindow::trimToSel()
{
    if (!m_wave->hasSelection())
        return;
    const int64_t a = m_wave->selStart(), b = m_wave->selEnd();
    editClips(tr("Keep only the selection"), [&](ClipList& c) { c = extract(c, a, b); });
    m_wave->setSelection(0, 0);
    m_wave->setCursorFrame(0);
    m_wave->zoomFit();
}

void MainWindow::splitAtCursor()
{
    const int64_t t = m_wave->cursor();
    ClipList clips = m_project->clips();
    const size_t before = clips.size();
    splitAt(clips, t);
    if (clips.size() != before) {
        m_project->applyClips(tr("Split"), clips);
        m_message->setText(tr("Split at %1").arg(timeText(t, m_project->rate())));
    }
}

void MainWindow::fadeIn()
{
    int64_t a, b;
    if (m_wave->hasSelection()) {
        a = m_wave->selStart();
        b = m_wave->selEnd();
    } else { // from the start of the clip to the cursor
        const ClipList& c = m_project->clips();
        const int i = clipAt(c, std::max<int64_t>(0, m_wave->cursor() - 1));
        a = clipStart(c, i);
        b = m_wave->cursor();
    }
    if (b <= a) {
        m_message->setText(tr("Select a range for the fade-in, or put the cursor where the fade-in should end."));
        return;
    }
    const FadeShape shape = AppSettings::fadeShape();
    editClips(tr("Fade in"), [&](ClipList& c) { fadeInRange(c, a, b, shape); });
    m_message->setText(tr("Fade-in %1 (%2)").arg(timeText(b - a, m_project->rate()), fadeShapeName(shape)));
}

void MainWindow::fadeOut()
{
    int64_t a, b;
    if (m_wave->hasSelection()) {
        a = m_wave->selStart();
        b = m_wave->selEnd();
    } else { // from the cursor to the end of the clip
        const ClipList& c = m_project->clips();
        const int i = clipAt(c, m_wave->cursor());
        a = m_wave->cursor();
        b = i < int(c.size()) ? clipStart(c, i) + c[size_t(i)].length : a;
    }
    if (b <= a) {
        m_message->setText(tr("Select a range for the fade-out, or put the cursor where the fade-out should start."));
        return;
    }
    const FadeShape shape = AppSettings::fadeShape();
    editClips(tr("Fade out"), [&](ClipList& c) { fadeOutRange(c, a, b, shape); });
    m_message->setText(tr("Fade-out %1 (%2)").arg(timeText(b - a, m_project->rate()), fadeShapeName(shape)));
}

void MainWindow::removeFades()
{
    if (!m_wave->hasSelection())
        return;
    const int64_t a = m_wave->selStart(), b = m_wave->selEnd();
    editClips(tr("Remove fades"), [&](ClipList& c) { clearFades(c, a, b); });
}

void MainWindow::crossfadeAtCursor()
{
    const ClipList& clips = m_project->clips();
    if (clips.size() < 2) {
        m_message->setText(tr("There is no cut to crossfade yet."));
        return;
    }
    int best = 1;
    int64_t bestDist = INT64_MAX, pos = 0;
    for (int i = 0; i < int(clips.size()); ++i) {
        if (i > 0 && std::abs(pos - m_wave->cursor()) < bestDist) {
            bestDist = std::abs(pos - m_wave->cursor());
            best = i;
        }
        pos += clips[size_t(i)].length;
    }
    const int64_t frames = std::max<int64_t>(int64_t(std::max(10.0, AppSettings::joinMs()) * 0.001 * m_project->rate()), 2);
    ClipList c = clips;
    const bool remove = c[size_t(best)].xfade > 0;
    c[size_t(best)].xfade = remove ? 0 : frames;
    m_project->applyClips(remove ? tr("Remove crossfade") : tr("Crossfade"), c);
    const int64_t at = clipStart(c, best);
    m_wave->setCursorFrame(at);
    m_wave->scrollToFrame(at);
    m_message->setText(remove ? tr("Crossfade removed at %1").arg(timeText(at, m_project->rate()))
                              : tr("Crossfade %1 ms at %2").arg(frames * 1000 / m_project->rate()).arg(timeText(at, m_project->rate())));
}

void MainWindow::clipGain()
{
    const int64_t a = m_wave->hasSelection() ? m_wave->selStart() : 0;
    const int64_t b = m_wave->hasSelection() ? m_wave->selEnd() : m_project->length();
    GainDialog d(this);
    if (d.exec() != QDialog::Accepted || std::abs(d.gainDb()) < 1e-6)
        return;
    const double g = d.gainDb();
    editClips(tr("Clip gain"), [&](ClipList& c) { gainRange(c, a, b, g); });
}

void MainWindow::normalize()
{
    const int64_t a = m_wave->hasSelection() ? m_wave->selStart() : 0;
    const int64_t b = m_wave->hasSelection() ? m_wave->selEnd() : m_project->length();
    if (b <= a)
        return;
    const RenderPlanPtr plan = m_project->plan();
    float peak = 0;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    std::vector<float> L(65536), R(65536);
    for (int64_t t = a; t < b; t += 65536) {
        const int n = int(std::min<int64_t>(65536, b - t));
        plan->render(t, n, L.data(), R.data());
        for (int i = 0; i < n; ++i)
            peak = std::max({peak, std::abs(L[size_t(i)]), std::abs(R[size_t(i)])});
    }
    QApplication::restoreOverrideCursor();
    if (peak <= 1e-7f) {
        m_message->setText(tr("The range is silent."));
        return;
    }
    const double delta = -1.0 - 20.0 * std::log10(double(peak));
    editClips(tr("Normalize"), [&](ClipList& c) { gainRange(c, a, b, delta); });
    m_message->setText(tr("Normalized: %1%2 dB (the peak before the effects is now −1 dBFS)")
                           .arg(delta >= 0 ? QStringLiteral("+") : QString())
                           .arg(delta, 0, 'f', 2));
}

bool MainWindow::runBusy(const QString& title, const std::function<void(std::atomic<int>&, std::atomic<bool>&)>& work)
{
    std::atomic<int> progress{0};
    std::atomic<bool> cancel{false}, done{false};
    QApplication::setOverrideCursor(Qt::WaitCursor);
    std::thread th([&]() {
        work(progress, cancel);
        done = true;
    });
    QProgressDialog dlg(title, tr("Cancel"), 0, 1000, this);
    dlg.setWindowTitle(QStringLiteral("Tapecut"));
    dlg.setWindowModality(Qt::WindowModal);
    dlg.setMinimumDuration(400);
    dlg.setAutoClose(false);
    dlg.setAutoReset(false);
    QEventLoop loop;
    QTimer timer;
    connect(&timer, &QTimer::timeout, &loop, [&]() {
        dlg.setValue(std::clamp(progress.load(), 0, 999));
        if (dlg.wasCanceled())
            cancel = true;
        if (done)
            loop.quit();
    });
    timer.start(30);
    loop.exec();
    th.join();
    QApplication::restoreOverrideCursor();
    return !cancel;
}

void MainWindow::normalizeAverage()
{
    const int64_t a = m_wave->hasSelection() ? m_wave->selStart() : 0;
    const int64_t b = m_wave->hasSelection() ? m_wave->selEnd() : m_project->length();
    if (b <= a)
        return;
    RangeLevels lv;
    const RenderPlanPtr plan = m_project->plan();
    const ChainParams params = m_project->params();
    if (!runBusy(tr("Measuring the level…"), [&](std::atomic<int>& pr, std::atomic<bool>& c) {
            lv = measureRange(*plan, params, m_project->rate(), a, b, &pr, &c);
        }))
        return;
    NormalizeDialog d(lv.lufs, lv.rmsDb, lv.peakDb, params.limOn, params.limCeilingDb, this);
    if (d.exec() != QDialog::Accepted)
        return;
    normalizeAverageTo(d.useLufs(), d.target(), d.turnOnLimiter());
}

bool MainWindow::normalizeAverageTo(bool lufs, double target, bool limiter)
{
    const int64_t a = m_wave->hasSelection() ? m_wave->selStart() : 0;
    const int64_t b = m_wave->hasSelection() ? m_wave->selEnd() : m_project->length();
    if (b <= a)
        return false;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const RangeLevels lv = measureRange(*m_project->plan(), m_project->params(), m_project->rate(), a, b);
    QApplication::restoreOverrideCursor();
    const double now = lufs ? lv.lufs : lv.rmsDb;
    if (now <= -199) {
        m_message->setText(tr("The range is too short or too quiet to measure."));
        return false;
    }
    const double delta = target - now;
    // One undo step: the gain, and the limiter if it was asked for
    m_project->undoStack()->beginMacro(tr("Normalize (average)"));
    editClips(tr("Normalize (average)"), [&](ClipList& c) { gainRange(c, a, b, delta); });
    if (limiter && !m_project->params().limOn) {
        ChainParams p = m_project->params();
        p.limOn = true;
        m_project->applyParams(tr("Limiter on/off"), p);
    }
    m_project->undoStack()->endMacro();
    m_message->setText(tr("Normalized: %1%2 dB (the average is now %3 %4, before the effects)")
                           .arg(delta >= 0 ? QStringLiteral("+") : QString())
                           .arg(delta, 0, 'f', 2)
                           .arg(target, 0, 'f', 1)
                           .arg(lufs ? QStringLiteral("LUFS") : QStringLiteral("dBFS")));
    return true;
}

void MainWindow::removeDc()
{
    const int64_t a = m_wave->hasSelection() ? m_wave->selStart() : 0;
    const int64_t b = m_wave->hasSelection() ? m_wave->selEnd() : m_project->length();
    if (m_player->isPlaying())
        stopPlay();
    // Whole recordings: an offset taken off only a part would step (click) at its ends
    SourceMap used;
    for (const auto& it : m_project->plan()->items())
        if (it.src && std::max(a, it.start - it.pre) < std::min(b, it.start + it.length + it.post))
            used[it.sourceId] = it.src;
    if (used.empty())
        return;
    double offset[2] = {0, 0};
    int n = 0;
    RepairsPtr r;
    if (!runBusy(tr("Measuring the DC offset…"), [&](std::atomic<int>& pr, std::atomic<bool>& c) {
            r = removeDcOffset(m_project->repairs(), used, offset, &n, &pr, &c);
        }))
        return;
    if (n == 0) {
        const bool before = std::any_of(used.begin(), used.end(), [this](const auto& s) {
            return m_project->repairs() && m_project->repairs()->count(s.first) && m_project->repairs()->at(s.first)->hasDc();
        });
        m_message->setText(before ? tr("The DC offset has been removed already.") : tr("There is no DC offset: nothing was changed."));
        return;
    }
    m_project->applyRepairs(tr("Remove DC offset"), r);
    const auto pct = [](double v) { return QString::number(v * 100.0, 'f', 2) + QStringLiteral(" %"); };
    m_message->setText(tr("DC offset removed (L %1 · R %2). The audio file itself is not changed.").arg(pct(offset[0]), pct(offset[1])));
}

std::vector<Click> MainWindow::scanClicks()
{
    const int64_t a = m_wave->hasSelection() ? m_wave->selStart() : 0;
    const int64_t b = m_wave->hasSelection() ? m_wave->selEnd() : m_project->length();
    std::vector<Click> clicks;
    const RenderPlanPtr plan = m_project->plan();
    if (b > a && !runBusy(tr("Looking for momentary peaks…"), [&](std::atomic<int>& pr, std::atomic<bool>& c) {
            clicks = findClicks(*plan, m_project->rate(), a, b, &pr, &c);
            const auto hits = findHits(*plan, m_project->rate(), a, b, clicks, nullptr, &c);
            clicks.insert(clicks.end(), hits.begin(), hits.end());
            std::stable_sort(clicks.begin(), clicks.end(), [](const Click& x, const Click& y) { return x.at < y.at; });
        }))
        clicks.clear();
    return clicks;
}

int MainWindow::applyClicks(const std::vector<Click>& clicks)
{
    if (clicks.empty())
        return 0;
    m_project->applyRepairs(tr("Momentary peak reduction"), addRepairs(m_project->repairs(), m_project->sources(), patchesFor(clicks)));
    const int n = int(wantedPlaces(clicks, {10, true, true, kClickMaxMs}, m_project->rate()).size());
    m_message->setText(tr("Momentary peaks reduced: %1. The audio file itself is not changed.").arg(n));
    return n;
}

int MainWindow::declickWith(const PeakChoice& choice)
{
    const std::vector<Click> clicks = scanClicks();
    std::vector<Click> chosen;
    for (const auto& g : wantedPlaces(clicks, choice, m_project->rate()))
        for (size_t i : g)
            chosen.push_back(clicks[i]);
    return applyClicks(chosen);
}

void MainWindow::declick()
{
    if (m_project->length() == 0)
        return;
    if (m_player->isPlaying())
        stopPlay();
    const std::vector<Click> clicks = scanClicks();
    if (clicks.empty()) {
        m_message->setText(tr("No momentary peaks were found."));
        return;
    }
    const double start = m_wave->viewStart(), fpp = m_wave->framesPerPixel();
    DeclickDialog d(clicks, m_project->rate(), this);
    connect(&d, &DeclickDialog::marksChanged, m_wave, [this](const std::vector<int64_t>& at) { m_wave->setClickMarks(at); });
    connect(&d, &DeclickDialog::showRequested, m_wave, [this](qint64 at, double ms) {
        const double f = m_project->rate() * ms * 0.001 / std::max(1, m_wave->width());
        m_wave->setView(double(at) - f * m_wave->width() / 2.0, f);
    });
    m_wave->setClickMarks(d.marks());
    // Beside the waveform, so the marks can be seen
    d.adjustSize();
    d.move(m_effects->mapToGlobal(QPoint((m_effects->width() - d.width()) / 2, 0)));
    const bool ok = d.exec() == QDialog::Accepted;
    m_wave->setClickMarks({});
    m_wave->setView(start, fpp);
    if (ok)
        applyClicks(d.chosen());
}

void MainWindow::removeClickRepairs()
{
    const int64_t a = m_wave->hasSelection() ? m_wave->selStart() : 0;
    const int64_t b = m_wave->hasSelection() ? m_wave->selEnd() : m_project->length();
    std::map<int, std::vector<std::pair<int64_t, int64_t>>> ranges;
    for (const auto& it : m_project->plan()->items()) {
        const int64_t from = std::max(a, it.start - it.pre), to = std::min(b, it.start + it.length + it.post);
        if (it.src && from < to)
            ranges[it.sourceId].push_back({it.srcStart + from - it.start, it.srcStart + to - it.start});
    }
    int64_t n = 0;
    int dc = 0;
    RepairsPtr r = removeRepairs(m_project->repairs(), m_project->sources(), ranges, &n);
    if (!m_wave->hasSelection()) // the offset belongs to whole recordings
        r = restoreDcOffset(r, m_project->sources(), &dc);
    if (n == 0 && dc == 0) {
        m_message->setText(tr("There is no reduced peak in this range. To bring back a DC offset, clear the selection first."));
        return;
    }
    m_project->applyRepairs(tr("Bring back the original waveform"), r);
    m_message->setText(tr("The original waveform is back in this range."));
}

void MainWindow::learnNoise(bool fromSelection)
{
    if (m_project->length() == 0)
        return;
    const int n = nrFftSizeFor(m_project->rate());
    if (fromSelection && (!m_wave->hasSelection() || m_wave->selEnd() - m_wave->selStart() < n * 2)) {
        QMessageBox::information(this, tr("Noise reduction"),
                                 tr("Select a part with only the noise (at least %1 ms), then learn again.").arg(n * 2 * 1000 / m_project->rate()));
        return;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto profile = learnNoiseProfile(*m_project->plan(), m_project->params(), m_project->rate(),
                                           fromSelection ? m_wave->selStart() : 0, fromSelection ? m_wave->selEnd() : 0);
    QApplication::restoreOverrideCursor();
    if (profile.empty()) {
        QMessageBox::information(this, tr("Noise reduction"), tr("No noise could be found (the audio may be completely silent)."));
        return;
    }
    ChainParams p = m_project->params();
    p.nrProfile = profile;
    p.nrFftSize = n;
    p.nrOn = true;
    m_project->applyParams(fromSelection ? tr("Learn noise") : tr("Find noise automatically"), p);
    m_effects->showTab(1);
    m_message->setText(tr("Noise learned. Noise reduction is on — play to listen, and adjust the reduction."));
}

void MainWindow::setChannels(int channels, MonoMode mode)
{
    ChainParams p = m_project->params();
    p.outChannels = channels;
    p.monoMode = mode;
    m_project->applyParams(channels == 1 ? tr("1CH (mono)") : tr("2CH (stereo)"), p);
    updateActions();
}

void MainWindow::toggleInvert(int which)
{
    ChainParams p = m_project->params();
    bool& flag = which == 0 ? p.invertL : which == 1 ? p.invertR : p.invertMono;
    flag = !flag;
    m_project->applyParams(which == 0 ? tr("Polarity L") : which == 1 ? tr("Polarity R") : tr("Polarity 1CH"), p);
}

// ---------------------------------------------------------------- playback

void MainWindow::togglePlay()
{
    if (m_player->isPlaying())
        stopPlay();
    else
        startPlay(m_wave->hasSelection() ? m_wave->selStart() : m_wave->cursor());
}

void MainWindow::startPlay(int64_t from)
{
    const int64_t len = m_project->length();
    if (len == 0)
        return;
    if (from >= len)
        from = 0;
    const bool sel = m_wave->hasSelection();
    const bool loop = aLoop->isChecked() && sel;
    const int64_t stopAt = sel && !loop && from < m_wave->selEnd() ? m_wave->selEnd() : -1;
    m_side->media()->stopPreview();
    m_player->setDevice(AppSettings::outputDevice());
    m_player->setPlan(m_project->plan());
    m_player->setParams(playerParams());
    QString err;
    if (!m_player->play(m_project->rate(), from, loop ? m_wave->selStart() : -1, loop ? m_wave->selEnd() : -1, stopAt, &err)) {
        QMessageBox::warning(this, tr("Playback"), err);
        return;
    }
    m_playStart = from;
    aPlay->setIcon(Icons::make(QStringLiteral("stop")));
}

ChainParamsPtr MainWindow::playerParams() const
{
    if (!m_bypass)
        return m_project->paramsPtr();
    // Only the channel stage stays (1CH / 2CH, polarity): what was recorded, as it will be laid out.
    auto p = std::make_shared<ChainParams>(m_project->params());
    p->nrOn = p->gateOn = p->eqOn = p->deOn = p->compOn = p->limOn = p->drOn = false;
    p->masterGainDb = 0;
    return p;
}

void MainWindow::setBypass(bool on)
{
    m_bypass = on;
    aBypass->setChecked(on);
    m_bypassTag->setVisible(on);
    m_player->setParams(playerParams());
    m_message->setText(on ? tr("Effects bypassed: you hear the sound without them. Ctrl+B again to hear them.") : tr("Effects on."));
}

void MainWindow::playToEnd()
{
    const bool loop = aLoop->isChecked();
    aLoop->setChecked(false);
    const int64_t c = m_wave->cursor();
    m_wave->setSelection(c, c);
    startPlay(c);
    aLoop->setChecked(loop);
}

void MainWindow::playAroundCursor()
{
    const int64_t len = m_project->length();
    if (len == 0)
        return;
    const int64_t t = m_wave->cursor();
    const int64_t pre = 2 * int64_t(m_project->rate());
    const int64_t from = std::max<int64_t>(0, t - pre), to = std::min(len, t + pre);
    m_side->media()->stopPreview();
    m_player->setDevice(AppSettings::outputDevice());
    m_player->setPlan(m_project->plan());
    m_player->setParams(playerParams());
    QString err;
    if (!m_player->play(m_project->rate(), from, -1, -1, to, &err)) {
        QMessageBox::warning(this, tr("Playback"), err);
        return;
    }
    m_playStart = from;
    aPlay->setIcon(Icons::make(QStringLiteral("stop")));
}

int64_t MainWindow::here() const
{
    return m_player->isPlaying() ? m_player->position() : m_wave->cursor();
}

void MainWindow::moveTo(int64_t t, bool extend)
{
    t = std::clamp<int64_t>(t, 0, m_project->length());
    if (extend) {
        int64_t anchor = m_wave->cursor();
        if (m_wave->hasSelection())
            anchor = m_wave->cursor() == m_wave->selStart() ? m_wave->selEnd() : m_wave->selStart();
        m_wave->setSelection(anchor, t);
    } else if (m_wave->hasSelection()) {
        m_wave->setSelection(t, t);
    }
    m_wave->setCursorFrame(t);
    m_wave->scrollToFrame(t);
    if (!extend && m_player->isPlaying())
        startPlay(t);
}

int64_t MainWindow::cutBefore(int64_t t) const
{
    int64_t pos = 0, best = 0;
    for (const Clip& c : m_project->clips()) {
        if (pos < t - 1)
            best = pos;
        pos += c.length;
    }
    if (pos < t - 1)
        best = pos;
    return best;
}

int64_t MainWindow::cutAfter(int64_t t) const
{
    int64_t pos = 0;
    for (const Clip& c : m_project->clips()) {
        pos += c.length;
        if (pos > t + 1)
            return pos;
    }
    return m_project->length();
}

void MainWindow::setInPoint()
{
    const int64_t t = here();
    const int64_t b = m_wave->hasSelection() && m_wave->selEnd() > t ? m_wave->selEnd() : t;
    m_wave->setSelection(t, b);
    if (!m_player->isPlaying())
        m_wave->setCursorFrame(t);
    m_message->setText(tr("In point %1").arg(timeText(t, m_project->rate())));
}

void MainWindow::setOutPoint()
{
    const int64_t t = here();
    const int64_t a = m_wave->hasSelection() && m_wave->selStart() < t ? m_wave->selStart() : (m_wave->cursor() < t ? m_wave->cursor() : t);
    m_wave->setSelection(a, t);
    m_message->setText(tr("Out point %1").arg(timeText(t, m_project->rate())));
}

void MainWindow::duplicateSel()
{
    if (!m_wave->hasSelection())
        return;
    const int64_t a = m_wave->selStart(), b = m_wave->selEnd();
    const ClipList piece = extract(m_project->clips(), a, b);
    const JoinSettings js = joinSettings();
    editClips(tr("Duplicate"), [&](ClipList& c) {
        insert(c, b, piece);
        treatJoin(c, b, js);
        if (b + (b - a) < totalLength(c))
            treatJoin(c, b + (b - a), js);
    });
    m_wave->setSelection(b, b + (b - a));
    m_wave->setCursorFrame(b);
}

void MainWindow::stopPlay()
{
    m_player->stop();
    showPlayhead(-1);
    aPlay->setIcon(Icons::make(QStringLiteral("play")));
    updateTimes();
}

void MainWindow::seek(int64_t t)
{
    if (m_player->isPlaying())
        startPlay(t);
    else
        m_wave->setCursorFrame(t);
}

void MainWindow::onPlayerFinished(const QString& message)
{
    stopPlay();
    if (!message.isEmpty())
        QMessageBox::warning(this, tr("Playback"), message);
}

void MainWindow::contextMenu(const QPoint& pos, int64_t t)
{
    QMenu menu(this);
    for (QAction* a : {aCut, aCopy, aPaste, aDelete, aSilence, aTrim})
        menu.addAction(a);
    menu.addSeparator();
    for (QAction* a : {aSplit, aFadeIn, aFadeOut, aXfade, aNoFades, aGain, aNormalize, aNormalizeAvg, aRemoveDc, aDeclick})
        menu.addAction(a);
    const ClipList& clips = m_project->clips();
    const int i = clipAt(clips, t);
    if (i < int(clips.size())) {
        menu.addSeparator();
        const auto shapeMenu = [&](const QString& title, bool in) {
            QMenu* m = menu.addMenu(title);
            const Clip& c = clips[size_t(i)];
            if ((in ? c.fadeIn : c.fadeOut) == 0)
                m->setEnabled(false);
            for (int s = 0; s < kFadeShapeCount; ++s) {
                QAction* a = m->addAction(fadeShapeName(FadeShape(s)));
                a->setCheckable(true);
                a->setChecked(int(in ? c.fadeInShape : c.fadeOutShape) == s);
                connect(a, &QAction::triggered, this, [this, i, in, s]() {
                    ClipList cl = m_project->clips();
                    if (i >= int(cl.size()))
                        return;
                    // Every piece of the same fade (it may run over several clips) gets the curve.
                    const int64_t start = clipStart(cl, i);
                    const Clip ref = cl[size_t(i)];
                    const int64_t fadeA = in ? start - ref.fadeInOffset : start + ref.length + ref.fadeOutOffset - ref.fadeOut;
                    const int64_t fadeB = in ? fadeA + ref.fadeIn : start + ref.length + ref.fadeOutOffset;
                    int64_t t0 = 0;
                    for (Clip& x : cl) {
                        if (t0 < fadeB && t0 + x.length > fadeA) {
                            if (in && x.fadeIn == ref.fadeIn) x.fadeInShape = FadeShape(s);
                            if (!in && x.fadeOut == ref.fadeOut) x.fadeOutShape = FadeShape(s);
                        }
                        t0 += x.length;
                    }
                    m_project->applyClips(tr("Fade curve"), cl);
                });
            }
        };
        shapeMenu(tr("Fade-in curve of this clip"), true);
        shapeMenu(tr("Fade-out curve of this clip"), false);
    }
    menu.addSeparator();
    connect(menu.addAction(Icons::make(QStringLiteral("marker")), tr("Add a marker here")), &QAction::triggered, this, [this, t]() {
        addMarker(t);
    });
    const int mk = m_wave->markerAt(m_wave->mapFromGlobal(pos).x());
    if (mk >= 0) {
        const QString name = m_project->markers()[size_t(mk)].name;
        connect(menu.addAction(tr("Rename marker “%1”…").arg(name)), &QAction::triggered, this, [this, mk]() {
            showSide(true);
            m_side->showMarkers();
            m_side->markers()->renameMarker(mk);
        });
        connect(menu.addAction(tr("Delete marker “%1”").arg(name)), &QAction::triggered, this, [this, mk]() {
            MarkerList ms = m_project->markers();
            if (mk < int(ms.size())) {
                ms.erase(ms.begin() + mk);
                m_project->applyMarkers(tr("Delete marker"), ms);
            }
        });
    }
    menu.exec(pos);
}

// ---------------------------------------------------------------- markers

void MainWindow::addMarker(int64_t at)
{
    if (m_project->length() == 0)
        return;
    const int64_t t = std::clamp<int64_t>(at >= 0 ? at : here(), 0, m_project->length());
    MarkerList ms = m_project->markers();
    for (const Marker& m : ms)
        if (m.at == t)
            return;
    // "Marker N": the next number not in use
    int n = 1;
    for (bool taken = true; taken; ++n) {
        taken = false;
        for (const Marker& m : ms)
            taken = taken || m.name == tr("Marker %1").arg(n);
        if (!taken)
            break;
    }
    const QString name = tr("Marker %1").arg(n);
    ms.push_back({t, name});
    m_project->applyMarkers(tr("Add marker"), ms);
    m_message->setText(tr("Added %1 at %2. Double-click its flag or the name in the list to rename it.").arg(name, timeText(t, m_project->rate())));
}

void MainWindow::goToMarker(int direction)
{
    const MarkerList& ms = m_project->markers();
    const int64_t now = here();
    // While playing, "previous" from just after a marker goes to the one before it (as on a CD player).
    const int64_t slack = m_player->isPlaying() ? int64_t(0.5 * m_project->rate()) : 0;
    int64_t target = -1;
    if (direction > 0) {
        for (const Marker& m : ms)
            if (m.at > now) {
                target = m.at;
                break;
            }
    } else {
        for (auto it = ms.rbegin(); it != ms.rend(); ++it)
            if (it->at < now - slack) {
                target = it->at;
                break;
            }
    }
    if (target < 0) {
        m_message->setText(direction > 0 ? tr("No marker after this point") : tr("No marker before this point"));
        return;
    }
    moveTo(target, false);
}

void MainWindow::showSide(bool on)
{
    m_side->setVisible(on);
    aSidePanel->setChecked(on);
    QSettings().setValue(QStringLiteral("side/visible"), on);
}

// ---------------------------------------------------------------- window

void MainWindow::closeEvent(QCloseEvent* e)
{
    if (!maybeSave()) {
        e->ignore();
        return;
    }
    m_player->stop();
    QSettings s;
    s.setValue("window/geometry", saveGeometry());
    s.setValue("window/split", m_split->saveState());
    e->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e)
{
    if (e->mimeData()->hasUrls())
        e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* e)
{
    QStringList audio;
    QString projectFile;
    for (const QUrl& u : e->mimeData()->urls()) {
        const QString p = u.toLocalFile();
        if (p.endsWith(QStringLiteral(".tapecut"), Qt::CaseInsensitive))
            projectFile = p;
        else if (isAudioFileName(p))
            audio << p;
    }
    e->acceptProposedAction();
    if (!projectFile.isEmpty()) {
        QTimer::singleShot(0, this, [this, projectFile]() {
            if (maybeSave())
                openProject(projectFile);
        });
    } else if (!audio.isEmpty()) {
        QTimer::singleShot(0, this, [this, audio]() { importFiles(audio); });
    }
}

} // namespace tc
