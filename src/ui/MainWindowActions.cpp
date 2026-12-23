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
#include "BlockPanel.h"
#include "UiHelpers.h"
#include "WaveformView.h"

#include <QPainter>
#include <QPainterPath>
#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QInputDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include "Busy.h"
#include "../core/Bounce.h"
#include "MemoWindow.h"
#include "RestoreDialog.h"
#include "TimeShiftDialog.h"

#include <QMimeData>
#include <QEventLoop>
#include <QPushButton>
#include <QStandardPaths>
#include <QTimer>
#include <QSettings>
#include <QSplitter>
#include <QUrl>
#include <QDialogButtonBox>
#include <QTextBrowser>
#include <QVBoxLayout>

#include <atomic>
#include <map>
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
    m_seqViews.clear();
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
    m_seqViews.clear();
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
    for (const auto& [id, tone] : m_project->tones()) {
        QString why;
        std::shared_ptr<Source> made;
        runBusy(tr("Making the test signal…"), [&, tone = tone](std::atomic<int>&, std::atomic<bool>&) { made = makeTone(tone, m_project->rate(), AppSettings::cacheDir(), &why); });
        if (made) {
            made->id = id;
            map[id] = made;
        } else {
            errors << why;
        }
    }
    // Time shifts are made again from the files (or come from the cache)
    for (const auto& [id, shift] : m_project->timeShifts()) {
        QString why;
        std::shared_ptr<Source> made;
        runBusy(tr("Making the time shift…"), [&, shift = shift](std::atomic<int>& pr, std::atomic<bool>& c) {
            made = makeShifted(shift, map, m_project->rate(), AppSettings::cacheDir(), &pr, &c, &why);
        });
        if (made) {
            made->id = id;
            map[id] = made;
        } else {
            errors << tr("Time shift: %1").arg(why);
        }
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

void MainWindow::makeTestSignal()
{
    if (!m_formatConfirmed) { // no project yet: its format first
        NewProjectDialog d(this, m_project->rate(), m_project->sampleFormat(), m_project->channels());
        if (d.exec() != QDialog::Accepted)
            return;
        newProjectWith(d.rate(), d.sampleFormat(), d.channels());
    }
    ToneDialog d(this, m_project->rate(), m_project->channels(), AppSettings::vuReferenceDb(), placeToInsert(false) == ImportCheckDialog::Place::Range);
    if (d.exec() == QDialog::Accepted)
        insertTone(d.tone(), d.place());
}

ImportCheckDialog::Place MainWindow::placeToInsert(bool append) const
{
    using Place = ImportCheckDialog::Place;
    if (m_project->length() == 0)
        return Place::End;
    if (m_wave->hasRange())
        return Place::Range;
    const int64_t c = m_wave->cursor();
    return append && (c == 0 || c == m_project->length()) ? Place::End : Place::Cursor;
}

QString MainWindow::putIn(const QString& text, const ClipList& piece, BlockData blocks, ImportCheckDialog::Place place, int64_t at)
{
    using Place = ImportCheckDialog::Place;
    m_side->media()->stopPreview();
    m_wave->setFocus(); // the keys are for the timeline now: Space in the media list would listen to the file there
    ClipList clips = m_project->clips();
    const JoinSettings js = joinSettings();
    const int64_t a = m_wave->selStart(), b = m_wave->selEnd(), len = totalLength(piece), rate = m_project->rate(), was = totalLength(clips);
    const bool wasEmpty = m_project->length() == 0;
    if (place == Place::Range && b > a) {
        const Fitted fit = fitInto(clips, blocks, a, b, piece);
        treatJoin(clips, a, js);
        treatJoin(clips, b, js);
        m_project->applyBlocks(text, clips, blocks);
        m_wave->setSelection(a, b);
        m_wave->setCursorFrame(a);
        return fit.left > 0    ? tr("Put into the selection. %1 did not fit and stayed out (+): drag the right end of the block to pull it out.").arg(timeText(fit.left, rate))
               : fit.empty > 0 ? tr("Put into the selection. The remaining %1 is empty.").arg(timeText(fit.empty, rate))
                               : tr("Put into the selection.");
    }
    QString told;
    if (at < 0) {
        if (place == Place::ReplaceSelection && m_wave->hasSelection()) {
            erase(clips, a, b);
            at = a;
        } else if (place == Place::Cursor) {
            at = m_wave->cursor();
            told = at >= was ? QString() : at > 0 ? tr("Put in at the cursor: split there, what follows moved to the right.") : tr("Put in at the start: everything else moved to the right.");
        } else {
            at = was;
            if (m_project->sequence().dual) { // after the last block of this deck; on an empty one at the cursor
                const auto spans = blockSpans(clips);
                at = spans.empty() ? m_wave->cursor() : spans.back().to;
            }
        }
    }
    insert(clips, at, piece);
    treatJoin(clips, at, js);
    treatJoin(clips, at + len, js);
    m_project->applyBlocks(text, clips, blocks);
    // The next one goes after it
    m_wave->setSelection(at + len, at + len);
    m_wave->setCursorFrame(wasEmpty ? 0 : at + len);
    if (wasEmpty)
        m_wave->zoomFit();
    else
        m_wave->scrollToFrame(at);
    return told;
}

bool MainWindow::insertTone(const Tone& tone, ToneDialog::Place place)
{
    if (m_player->isPlaying())
        stopPlay();
    QString why;
    std::shared_ptr<Source> made;
    runBusy(tr("Making the test signal…"), [&](std::atomic<int>&, std::atomic<bool>&) { made = makeTone(std::make_shared<Tone>(tone), m_project->rate(), AppSettings::cacheDir(), &why); });
    if (!made) {
        QMessageBox::warning(this, tr("Test signal"), why);
        return false;
    }
    BlockData blocks = m_project->blocks();
    Clip c{m_project->addSource(made), 0, made->frames};
    c.block = addBlock(blocks, tone.name());
    m_project->replaceSources(m_project->sources()); // the plan sees the new source
    using Place = ImportCheckDialog::Place;
    const QString told = putIn(tr("Test signal"), {c}, blocks, place == ToneDialog::Place::Range ? Place::Range : place == ToneDialog::Place::End ? Place::End : Place::Cursor,
                               place == ToneDialog::Place::Start ? 0 : -1);
    if (place == ToneDialog::Place::Range) {
        m_message->setText(told);
        return true;
    }
    m_message->setText(tr("Put in: %1, 1 minute.").arg(tone.name()));
    return true;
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
    ImportCheckDialog::Place place = placeToInsert(true);
    if (ask && !checked && (anyDiff || AppSettings::confirmSameFormat())) {
        ImportCheckDialog d(this, files, m_project->rate(), m_project->sampleFormat(), m_project->channels(), m_project->isEmpty(),
                            m_wave->hasRange(), m_wave->hasSelection(), place);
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
    BlockData blocks = m_project->blocks();
    for (const auto& s : loaded) {
        if (!s)
            continue;
        const int id = m_project->addSource(s);
        piece.push_back(Clip{id, 0, s->frames});
        piece.back().block = addBlock(blocks, QFileInfo(s->path).completeBaseName());
    }
    if (!piece.empty()) {
        m_project->replaceSources(m_project->sources()); // the plan sees the new sources
        const QString told = putIn(tr("Import"), piece, blocks, place);
        QStringList names;
        for (const auto& f : files)
            names << QFileInfo(f.path).fileName();
        m_message->setText(tr("Imported %1").arg(names.join(QStringLiteral(", "))) + (told.isEmpty() ? QString() : QStringLiteral("　") + told));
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
    exportTo(d.targets(), d.selectionOnly(), nullptr, d.highQuality());
}

void MainWindow::exportSplitDialog()
{
    if (m_project->length() == 0)
        return;
    ExportDialog d(this, *m_project, m_wave->hasSelection(), suggestedExportName(), true);
    if (d.exec() != QDialog::Accepted)
        return;
    exportTo(d.targets(), d.selectionOnly(), nullptr, d.highQuality());
}

QString MainWindow::suggestedExportName() const
{
    QString name = m_project->path().isEmpty() ? QString() : QFileInfo(m_project->path()).completeBaseName();
    if (name.isEmpty() && !m_project->sources().empty())
        name = QFileInfo(m_project->sources().begin()->second->path).completeBaseName() + QStringLiteral("_edit");
    if (name.isEmpty())
        name = QStringLiteral("tapecut");
    if (m_project->sequences().size() > 1) { // which one it is
        QString seq = m_project->sequence().name;
        static const QString bad = QStringLiteral("\\/:*?\"<>|");
        for (QChar& c : seq)
            if (bad.contains(c))
                c = QLatin1Char('_');
        name += QLatin1Char('_') + seq;
    }
    return name;
}

bool MainWindow::exportTo(const std::vector<ExportTarget>& targets, bool selectionOnly, QString* report, bool highQuality)
{
    ExportJob job;
    job.plan = m_project->playPlan();
    job.params = m_project->playParams();
    job.program = m_project->program();
    job.projectRate = m_project->rate();
    job.from = selectionOnly && m_wave->hasSelection() ? m_wave->selStart() : 0;
    job.to = selectionOnly && m_wave->hasSelection() ? m_wave->selEnd() : m_project->length();
    job.targets = targets;
    job.highQuality = highQuality;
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
    QString text = tr("Exported %1 (%2) in %3 s — %4 × real time. Highest peak %5 dBFS.")
                             .arg(names.join(QStringLiteral(", ")), timeText(result.frames, m_project->rate()))
                             .arg(result.seconds, 0, 'f', 1)
                             .arg(audioSecs / std::max(0.001, result.seconds), 0, 'f', 0)
                             .arg(result.peakDb, 0, 'f', 1);
    if (result.loweredDb > 0.005)
        text += QLatin1Char(' ') + tr("Turned down by %1 dB so that it does not clip between the samples.").arg(result.loweredDb, 0, 'f', 2);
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
    placeFollow();
    m_project->setCrossfadeShape(AppSettings::crossfadeShape());
    if (d.languageChanged())
        QMessageBox::information(this, tr("Settings"), tr("The language changes the next time Tapecut starts."));
}

void MainWindow::showVerticalZoom(double z)
{
    if (!m_vzoomBtn)
        return;
    const double db = 20.0 * std::log10(z);
    m_vzoomBtn->setText(z <= 1.0 ? QStringLiteral("×1") : QStringLiteral("×%1  +%2 dB").arg(QString::number(z, 'f', z < 10 ? 1 : 0), QString::number(db, 'f', 0)));
    m_vzoomBtn->setProperty("active", z > 1.0);
    m_vzoomBtn->style()->unpolish(m_vzoomBtn);
    m_vzoomBtn->style()->polish(m_vzoomBtn);
}

void MainWindow::showShortcuts()
{
    struct Group { QString title; QList<QAction*> actions; };
    const QList<Group> groups = {
        {tr("Tools"), aTools},
        {tr("Sequences and decks"), {aSeqPrev, aSeqNext, aDual, aOtherDeck, aToOtherDeck, aMasterTrack, aAutomation}},
        {tr("Playback"), {aPlay, aReturn, aShuttleBack, aShuttleStop, aShuttleFwd, aPlayFrom, aPlayToEnd, aPlayAround, aLoop, aBypass}},
        {tr("Moving"), {aHome, aEnd, aLeft, aRight, aLeftFine, aRightFine, aPrevEdge, aNextEdge, aPrevCut, aNextCut, aSelStart, aSelEnd, aPageLeft, aPageRight}},
        {tr("Selecting"), {aInPoint, aOutPoint, aExtLeft, aExtRight, aExtPrevCut, aExtNextCut, aSelToStart, aSelToEnd, aSelClip, aSelAll, aSelNone}},
        {tr("Editing"), {aCut, aCopy, aPaste, aDelete, aDuplicate, aSilence, aTrim, aSplit, aUndo, aRedo}},
        {tr("Processing"), {aFadeIn, aFadeOut, aXfade, aGain, aNormalize, aNormalizeAvg, aTimeShift, aRestore, aRemoveDc, aDeclick}},
        {tr("Blocks and groups"), {aSplit, aBlockFromSel, aJoinBlocks, aGroup, aUngroup, aBlockEarlier, aBlockLater, aShowBlocks, aExportBlocks}},
        {tr("Markers"), {aAddMarker, aPrevMarker, aNextMarker, aShowMarkers}},
        {tr("View and meters"), {aZoomIn, aZoomOut, aZoomSel, aZoomFit, aTaller, aShorter, aVFit, aVReset, aMeterReset, aSidePanel, aShowMedia}},
        {tr("Channels and effects"), aTabs + QList<QAction*>{aToggleMono, aLearnSel}},
        {tr("Files"), {aNew, aOpen, aSave, aSaveAs, aImport, aExport, aExportSplit, aMemo, aSettings, aHelpStart, aShortcuts}},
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
               "Drag the small squares at the top corners of a clip to make its fades. "
               "Drag the ends of a block (below its name) to make it shorter or longer, its name to move it. Click a crossfade to change it.")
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

void MainWindow::editBlocks(const QString& text, const std::function<void(ClipList&, BlockData&)>& f)
{
    ClipList clips = m_project->clips();
    BlockData blocks = m_project->blocks();
    f(clips, blocks);
    mergeAdjacent(clips);
    if (clips != m_project->clips() || blocks != m_project->blocks())
        m_project->applyBlocks(text, clips, blocks);
}

bool MainWindow::wholeBlocks(int64_t a, int64_t b) const
{
    bool from = false, to = false;
    for (const BlockSpan& s : blockSpans(m_project->clips())) {
        from = from || s.from == a;
        to = to || s.to == b;
    }
    return from && to && b > a;
}

void MainWindow::copySel()
{
    if (!m_wave->hasSelection())
        return;
    m_clipboard = extract(m_project->clips(), m_wave->selStart(), m_wave->selEnd());
    m_clipboardWhole = wholeBlocks(m_wave->selStart(), m_wave->selEnd());
    m_clipboardBlocks = m_project->blocks();
    m_clipboardFrom = deckKey();
    updateActions();
    m_message->setText(tr("Copied %1").arg(timeText(totalLength(m_clipboard), m_project->rate())));
}

void MainWindow::cutSel()
{
    if (!m_wave->hasSelection() || masterChosen())
        return;
    copySel();
    deleteSel();
}

void MainWindow::setAutomation(bool on)
{
    m_autoBar->setVisible(on);
    if (on)
        m_autoBar->start();
    else
        m_autoBar->setPoint(-1);
    placeMaster();
    showAutomation();
    if (on)
        m_message->setText(tr("Click a knob or a switch in the effects below to choose what is automated. Click its line over the waveform to add a point."));
    updateActions();
}

void MainWindow::showAutomation()
{
    const bool on = aAutomation->isChecked();
    for (WaveformView* v : allViews())
        v->setAutomation(on, m_autoBar->param());
    m_effects->setPicking(on, m_autoBar->param());
}

WaveformView* MainWindow::lineView() const { return masterTarget() ? m_masterWave : m_wave; }

void MainWindow::showMaster(bool on)
{
    m_masterShown = on;
    m_masterForLine = false;
    QSettings().setValue(QStringLiteral("window/masterTrack"), on);
    placeMaster();
}

void MainWindow::placeMaster()
{
    // Its line can only be drawn there: it comes when the master is automated, and goes again.
    const bool line = masterTarget() && aAutomation->isChecked();
    if (line != m_masterLine) {
        m_masterLine = line;
        m_masterForLine = line && !m_masterShown;
    }
    const bool show = m_project->sequence().dual && (m_masterShown || m_masterForLine);
    aMasterTrack->setChecked(show);
    if (show == !m_rows[2]->isHidden())
        return;
    if (show) { // first, so that the other tracks do not follow its old view
        m_syncing = true;
        m_masterWave->setView(m_wave->viewStart(), m_wave->framesPerPixel());
        m_syncing = false;
    }
    m_rows[2]->setVisible(show);
    m_masterSound->setWanted(show);
    if (show)
        QTimer::singleShot(0, this, [this]() { // when the row has its size
            m_masterWave->setView(m_wave->viewStart(), m_wave->framesPerPixel());
            m_masterWave->setVerticalZoom(m_wave->verticalZoom());
            m_masterWave->setSelection(m_wave->selStart(), m_wave->selEnd());
            m_masterWave->setCursorFrame(m_wave->cursor());
        });
}

bool MainWindow::masterChosen()
{
    if (!masterTarget())
        return false;
    m_message->setText(tr("The master is the mix of both decks. Click deck A or B first, then edit its sound."));
    return true;
}

void MainWindow::activateTrack(int deck)
{
    if (m_scrubbing)
        return;
    if (deck == WaveformView::kMaster) {
        m_project->setFxPlace({Project::FxTarget::Master, 0});
        return;
    }
    if (masterTarget())
        m_project->setFxPlace({Project::FxTarget::Deck, 0});
    activateDeck(deck);
}

void MainWindow::deleteSel()
{
    if (aAutomation->isChecked() && m_autoBar->point() >= 0) {
        m_autoBar->deletePoints(lineView()->autoChosen());
        return;
    }
    if (!m_wave->hasSelection() || masterChosen())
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
    if (m_clipboard.empty() || masterChosen())
        return;
    const auto place = placeToInsert(false);
    const bool fit = place == ImportCheckDialog::Place::Range;
    BlockData d = m_project->blocks();
    ClipList piece = m_clipboard;
    if (fit || m_clipboardFrom != deckKey()) { // the numbers of the blocks mean something else here; in a range it has its own ends
        std::map<int, int> ids;
        for (Clip& x : piece)
            if (x.block > 0) {
                if (!ids.count(x.block)) {
                    const Block* was = m_clipboardBlocks.find(x.block);
                    ids[x.block] = addBlock(d, was ? was->name : QString(), 0, was ? was->color : -1);
                    d.find(ids[x.block])->fx = was ? was->fx : nullptr;
                }
                x.block = ids[x.block];
            }
    } else if (m_clipboardWhole) {
        renewBlocks(piece, d, m_project->clips());
    }
    m_message->setText(putIn(tr("Paste"), piece, d, place));
}

void MainWindow::silenceSel()
{
    if (!m_wave->hasSelection() || masterChosen())
        return;
    const int64_t a = m_wave->selStart(), b = m_wave->selEnd();
    const JoinSettings js = joinSettings();
    editClips(tr("Make silent"), [&](ClipList& c) {
        erase(c, a, b);
        Clip silence{-1, 0, b - a};
        silence.block = blockAt(m_project->clips(), a);
        if (int64_t from, to; silence.block == 0 && gapAt(m_project->clips(), a, &from, &to) && to >= b)
            silence.block = kGapBlock;
        insert(c, a, ClipList{silence});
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
    if (!m_wave->hasSelection() || masterChosen())
        return;
    const int64_t a = m_wave->selStart(), b = m_wave->selEnd();
    editClips(tr("Keep only the selection"), [&](ClipList& c) { c = extract(c, a, b); });
    m_wave->setSelection(0, 0);
    m_wave->setCursorFrame(0);
    m_wave->zoomFit();
}

void MainWindow::splitAtCursor() { splitAt(m_wave->cursor()); }

void MainWindow::splitAt(int64_t t)
{
    if (masterChosen())
        return;
    ClipList clips = m_project->clips();
    BlockData blocks = m_project->blocks();
    if (splitBlock(clips, blocks, t)) {
        m_project->applyBlocks(tr("Split"), clips, blocks);
        m_message->setText(tr("Split at %1. The part after it is a block of its own now.").arg(timeText(t, m_project->rate())));
    }
}

void MainWindow::eraseChosen(int id, bool close)
{
    if (id == 0) { // the selected gap
        editBlocks(tr("Close the gaps"), [&](ClipList& c, BlockData&) { closeGaps(c, m_wave->selStart(), m_wave->selEnd()); });
        m_wave->setSelection(m_wave->selStart(), m_wave->selStart());
        return;
    }
    const Block* b = m_project->blocks().find(id);
    const QString name = b ? b->name : QString();
    editBlocks(tr("Delete the block"), [&](ClipList& c, BlockData&) { eraseBlock(c, id, close); });
    m_message->setText(tr("Took out “%1”. Ctrl+Z brings it back.").arg(name));
}

bool MainWindow::fadeBesideGap(bool in)
{
    int left = 0, right = 0;
    if (!besideGap(m_project->clips(), m_wave->selStart(), m_wave->selEnd(), &left, &right))
        return false;
    const int id = in ? right : left;
    const auto spans = blockSpans(m_project->clips());
    if (const BlockSpan* s = spanOf(spans, id)) {
        const int64_t len = std::min<int64_t>(m_project->rate(), (s->to - s->from) / 2);
        const FadeShape shape = AppSettings::fadeShape();
        editBlocks(in ? tr("Fade in") : tr("Fade out"), [&](ClipList& c, BlockData&) { setBlockEdge(c, id, in, {EdgeMode::Fade, len}, shape, m_project->sources()); });
        m_message->setText((in ? tr("Fade-in at the block right of the gap: %1.") : tr("Fade-out at the block left of the gap: %1.")).arg(timeText(len, m_project->rate())) + QLatin1Char(' ') +
                           tr("Its length and curve are set below the Blocks list on the left."));
    }
    return true;
}

void MainWindow::fadeIn()
{
    if (masterChosen())
        return;
    if (fadeBesideGap(true))
        return;
    int64_t a, b;
    if (m_wave->hasSelection()) {
        a = m_wave->selStart();
        b = m_wave->selEnd();
    } else { // from the start of the clip to the cursor
        const ClipList& c = m_project->clips();
        const int i = clipAt(c, std::max<int64_t>(0, m_wave->cursor() - 1));
        a = clipStart(c, i);
        b = std::min(m_wave->cursor(), m_project->length());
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
    if (masterChosen())
        return;
    if (fadeBesideGap(false))
        return;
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
    if (remove)
        restoreJoin(c, best);
    else
        setJoin(c, best, frames, m_project->sources());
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
    if (!runBusy(tr("Measuring the level…"), [&](std::atomic<int>& pr, std::atomic<bool>& c) {
            std::vector<float> L(65536), R(65536);
            for (int64_t t = a; t < b && !c; t += 65536) {
                const int n = int(std::min<int64_t>(65536, b - t));
                plan->render(t, n, L.data(), R.data());
                for (int i = 0; i < n; ++i)
                    peak = std::max({peak, std::abs(L[size_t(i)]), std::abs(R[size_t(i)])});
                pr = int((t + n - a) * 1000 / (b - a));
            }
        }))
        return;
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
    std::atomic<bool> cancel{false};
    return ui::runWithProgress(this, title, progress, cancel, [&]() { work(progress, cancel); });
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
    RangeLevels lv;
    if (!runBusy(tr("Measuring the level…"), [&, plan = m_project->plan(), params = m_project->params(), rate = m_project->rate()](std::atomic<int>& pr, std::atomic<bool>& c) {
            lv = measureRange(*plan, params, rate, a, b, &pr, &c);
        }))
        return false;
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
            const auto hits = findHits(*plan, m_project->rate(), a, b, clicks, &pr, &c);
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
    const bool ok = d.exec() == QDialog::Accepted;
    m_wave->setClickMarks({});
    m_wave->setView(start, fpp);
    if (ok)
        applyClicks(d.chosen());
}

void MainWindow::timeShift()
{
    const int64_t len = m_project->length();
    const int64_t a = m_wave->hasSelection() ? m_wave->selStart() : 0;
    const int64_t b = m_wave->hasSelection() ? m_wave->selEnd() : len;
    if (m_player->isPlaying())
        stopPlay();
    m_side->media()->stopPreview();
    const OriginalProgram original = originalProgram(withoutBlocks(m_project->clips()), m_project->sources());
    TimeShiftRange r;
    r.from = original.fromNow(a);
    r.to = original.fromNow(b);
    if (r.to - r.from < m_project->rate() / 10) {
        m_message->setText(tr("The range is too short for a time shift (at least 0.1 s)."));
        return;
    }
    r.original = original.clips;
    r.length = b - a;
    r.rest = len - (b - a);
    r.whole = a == 0 && b == len;
    r.sources = m_project->sources();
    r.repairs = m_project->repairs();
    r.shape = AppSettings::crossfadeShape();
    r.params = playerParams();
    r.rate = m_project->rate();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    auto busy = std::make_unique<BusyScope>(QStringLiteral("shift"), tr("Looking at the recording…"));
    TimeShiftDialog d(r, this);
    busy.reset();
    QApplication::restoreOverrideCursor();
    if (d.exec() == QDialog::Accepted)
        timeShiftTo(d.outLength(), d.voice());
}

bool MainWindow::timeShiftTo(int64_t outLength, bool voice)
{
    const int64_t len = m_project->length();
    const bool sel = m_wave->hasSelection();
    const int64_t a = sel ? m_wave->selStart() : 0, b = sel ? m_wave->selEnd() : len;
    const int rate = m_project->rate();
    const ClipList plain = withoutBlocks(m_project->clips());
    const OriginalProgram original = originalProgram(plain, m_project->sources());
    const int64_t from = original.fromNow(a), to = original.fromNow(b);
    if (to <= from || outLength <= 0)
        return false;
    if (outLength == b - a && outLength != to - from) {
        const Clip& c = m_project->clips()[size_t(clipAt(m_project->clips(), a))];
        const SourcePtr s = m_project->source(c.source);
        if (c.length == b - a && s && s->shift && s->shift->voice == voice)
            return true; // as it is now
    }
    int id = -1;
    std::shared_ptr<TimeShift> shift;
    if (outLength != to - from) {
        // A second around it: the engine starts and ends in the sound, and the joins can be crossfaded
        shift = std::make_shared<TimeShift>(describeShift(original.clips, from, to, outLength, rate, rate, voice));
        shift->shape = AppSettings::crossfadeShape();
        if (m_project->repairs()) {
            auto used = std::make_shared<RepairMap>();
            for (const Clip& c : shift->clips)
                if (const auto r = m_project->repairs()->find(c.source); r != m_project->repairs()->end())
                    (*used)[c.source] = r->second;
            if (!used->empty())
                shift->repairs = used;
        }
        std::shared_ptr<Source> made;
        QString why;
        if (!runBusy(tr("Making the time shift…"), [&](std::atomic<int>& pr, std::atomic<bool>& c) {
                shift->mode = shiftModeFor(extract(original.clips, from, to), m_project->sources(), shift->repairs, rate);
                made = makeShifted(shift, m_project->sources(), rate, AppSettings::cacheDir(), &pr, &c, &why);
            }))
            return false;
        if (!made) {
            QMessageBox::warning(this, tr("Time shift"), why);
            return false;
        }
        id = m_project->addSource(made);
    }
    ClipList clips = placeShift(plain, original, a, b, id, shift.get(), rate / 100);
    const int64_t moved = totalLength(clips) - len;
    const auto place = [&](int64_t t) {
        if (t <= a || t >= b)
            return t <= a ? t : t + moved;
        return a + int64_t(std::llround(double(original.fromNow(t) - from) * double(b - a + moved) / double(to - from)));
    };
    stampBlocks(clips, m_project->clips(), place, rate / 1000);
    const int64_t cursor = place(m_wave->cursor());
    m_project->applyTimeShift(tr("Time shift"), clips, place);
    if (sel)
        m_wave->setSelection(a, b + moved);
    m_wave->setCursorFrame(cursor);
    const double speed = 100.0 * double(to - from) / double(outLength);
    m_message->setText(shift ? tr("Time shift: %1 % (%2). The audio file itself is not changed.").arg(speed, 0, 'f', 2).arg(timeText(outLength, rate))
                             : tr("The original speed is back."));
    return true;
}

bool MainWindow::analyseRestore(int64_t a, int64_t b, RestoreRange* out)
{
    const int64_t around = m_project->rate() / 100;
    out->from = a;
    out->to = b;
    a = std::max<int64_t>(0, a - around);
    b = std::min(m_project->length(), b + around);
    out->plan = m_project->plan();
    out->params = playerParams();
    bool ok = false;
    if (!runBusy(tr("Looking at the recording…"), [&](std::atomic<int>& pr, std::atomic<bool>& c) {
            const ShiftMode mode = shiftModeFor(extract(m_project->clips(), a, b), m_project->sources(), m_project->repairs(), m_project->rate());
            out->channels = mode == ShiftMode::Mono ? 1 : 2;
            ok = analyseForRestore(*out->plan, m_project->sources(), m_project->repairs(), m_project->rate(), a, b, mode != ShiftMode::Separate, &out->analysis, &pr, &c);
        }))
        return false;
    const Clip& first = m_project->clips()[size_t(clipAt(m_project->clips(), a))];
    const SourcePtr s = m_project->source(first.source);
    const QFileInfo f(s && !s->path.isEmpty() ? s->path : QStringLiteral("audio.wav"));
    QString folder = AppSettings::lastFolder("export");
    if (folder.isEmpty() || !QDir(folder).exists())
        folder = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    QString path = QDir(folder).filePath(f.completeBaseName() + tr("_hires") + QStringLiteral(".wav"));
    for (int n = 2; QFileInfo::exists(path); ++n)
        path = QDir(folder).filePath(QStringLiteral("%1%2_%3.wav").arg(f.completeBaseName(), tr("_hires")).arg(n));
    out->path = path;
    for (const auto& [id, src] : m_project->sources())
        if (src)
            out->inUse << src->path;
    out->project = m_project;
    return ok;
}

void MainWindow::restoreRecording()
{
    const int64_t len = m_project->length();
    const int64_t a = m_wave->hasSelection() ? m_wave->selStart() : 0;
    const int64_t b = m_wave->hasSelection() ? m_wave->selEnd() : len;
    if (b - a < m_project->rate()) {
        m_message->setText(tr("The range is too short for this (at least 1 second)."));
        return;
    }
    if (m_player->isPlaying())
        stopPlay();
    m_side->media()->stopPreview();
    RestoreRange r;
    if (!analyseRestore(a, b, &r))
        return;
    RestoreDialog d(r, this);
    if (d.exec() != QDialog::Accepted)
        return;
    AppSettings::setLastFolder("export", QFileInfo(d.path()).absolutePath());
    restoreTo(r, d.options(), d.path(), d.format(), d.replace());
}

bool MainWindow::restoreTo(const RestoreRange& range, const RestoreOptions& options, const QString& path, const WriteFormat& format, bool replace)
{
    const int rate = m_project->rate();
    const int64_t a = range.from, b = range.to, len = m_project->length(), join = rate / 100;
    RestoreResult res;
    if (!runBusy(tr("Making the high-resolution file…"), [&](std::atomic<int>& pr, std::atomic<bool>& c) {
            res = restoreToFile(*range.plan, range.analysis, options, path, format, &pr, &c);
        }) || !res.ok) {
        if (!res.error.isEmpty())
            QMessageBox::warning(this, tr("Old recording to high resolution"), res.error);
        return false;
    }
    if (replace) {
        std::shared_ptr<Source> made;
        QString why;
        if (!runBusy(tr("Reading %1").arg(QFileInfo(path).fileName()), [&](std::atomic<int>& pr, std::atomic<bool>& c) {
                made = loadSource(path, rate, AppSettings::cacheDir(), {[&](double v) { pr = int(v * 1000); }, &c}, &why);
            }) || !made) {
            if (!why.isEmpty())
                QMessageBox::warning(this, tr("Old recording to high resolution"), why);
            return false;
        }
        Clip c;
        c.source = m_project->addSource(made);
        c.srcStart = a - range.analysis.from;
        c.length = std::min(made->frames - c.srcStart, b - a);
        c.xfade = a > 0 ? join : 0;
        m_project->replaceSources(m_project->sources()); // the plan sees the new source
        ClipList clips = withoutBlocks(m_project->clips());
        ClipList tail = extract(clips, b, len), whole = extract(clips, 0, a);
        whole.push_back(c);
        if (!tail.empty())
            tail.front().xfade = join;
        whole.insert(whole.end(), tail.begin(), tail.end());
        const int64_t moved = c.length - (b - a); // a frame at the most, from the conversion of the rate
        const auto place = [&](int64_t t) { return t >= b ? t + moved : t; };
        stampBlocks(whole, m_project->clips(), place, rate / 1000);
        m_project->applyTimeShift(tr("Old recording to high resolution"), whole, place);
    }
    QString text = replace ? tr("The new sound is in the program: %1 (%2). The original file is not changed.") : tr("Written: %1 (%2)");
    text = text.arg(QFileInfo(path).fileName(), formatSummary(format.sampleRate, format.sampleFormat, format.channels));
    if (res.loweredDb > 0.05)
        text += QLatin1Char(' ') + tr("Turned down by %1 dB so that it does not clip between the samples.").arg(res.loweredDb, 0, 'f', 1);
    m_message->setText(text);
    return true;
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
    std::vector<float> profile;
    const int64_t from = fromSelection ? m_wave->selStart() : 0, to = fromSelection ? m_wave->selEnd() : 0;
    if (!runBusy(tr("Learning the noise…"), [&, plan = m_project->fxPlan(), params = m_project->fxParams(), rate = m_project->rate()](std::atomic<int>& pr, std::atomic<bool>& c) {
            profile = learnNoiseProfile(*plan, params, rate, from, to, &c, &pr);
        }))
        return;
    if (profile.empty()) {
        QMessageBox::information(this, tr("Noise reduction"), tr("No noise could be found (the audio may be completely silent)."));
        return;
    }
    ChainParams p = m_project->fxParams();
    p.nrProfile = profile;
    p.nrFftSize = n;
    p.nrOn = true;
    m_project->applyParamsAt(m_project->fxPlace(), fromSelection ? tr("Learn noise") : tr("Find noise automatically"), p, -1, m_project->fxBlocks());
    m_effects->showTab(1);
    m_message->setText(tr("Noise learned. Noise reduction is on — play to listen, and adjust the reduction."));
}

void MainWindow::setChannels(int channels, MonoMode mode)
{
    ChainParams p = *m_project->playParams();
    p.outChannels = channels;
    p.monoMode = mode;
    m_project->applyParamsAt({Project::FxTarget::Master, 0}, channels == 1 ? tr("1CH (mono)") : tr("2CH (stereo)"), p, -1);
    updateActions();
}

void MainWindow::toggleInvert(int which)
{
    ChainParams p = *m_project->playParams();
    bool& flag = which == 0 ? p.invertL : which == 1 ? p.invertR : p.invertMono;
    flag = !flag;
    m_project->applyParamsAt({Project::FxTarget::Master, 0}, which == 0 ? tr("Polarity L") : which == 1 ? tr("Polarity R") : tr("Polarity 1CH"), p, -1);
}

// ---------------------------------------------------------------- playback

void MainWindow::togglePlay()
{
    if (m_scrubbing)
        return;
    if (m_player->isPlaying()) {
        if (aReturn->isChecked() || m_playEnd < 0)
            stopPlay();
        else
            stopHere();
        return;
    }
    // From the cursor, wherever it was put after the range was selected; else from the start of the range
    const bool range = m_wave->hasSelection() && (!m_wave->cursorIsNewer() || m_wave->cursor() == m_wave->selEnd());
    startPlay(range ? m_wave->selStart() : m_wave->cursor());
}

MainWindow::PlayRange MainWindow::playRange(int64_t from) const
{
    PlayRange r;
    if (!m_wave->hasSelection())
        return r;
    const int64_t a = m_wave->selStart(), b = m_wave->selEnd();
    int left = 0, right = 0; // a selected gap is no range to listen to: on into the next block
    if (aLoop->isChecked())
        r.loopA = a, r.loopB = b;
    else if (from >= a && from < b && !besideGap(m_project->clips(), a, b, &left, &right))
        r.stopAt = b;
    return r;
}

void MainWindow::placeFollow()
{
    for (WaveformView* v : allViews())
        v->setFollow(v == m_wave && AppSettings::followPlayhead());
}

void MainWindow::startPlay(int64_t from)
{
    const int64_t len = m_project->length();
    if (len == 0)
        return;
    if (from >= len)
        from = 0;
    const PlayRange r = playRange(from);
    m_side->media()->stopPreview();
    m_stepPlayer->stop();
    m_player->setDevice(AppSettings::outputDevice());
    feedPlayer();
    QString err;
    if (!m_player->play(m_project->rate(), from, r.loopA, r.loopB, r.stopAt, &err)) {
        QMessageBox::warning(this, tr("Playback"), err);
        return;
    }
    showSpeed(1);
    m_playStart = from;
    m_playEnd = r.stopAt >= 0 ? r.stopAt : len;
    m_wave->followAgain();
    aPlay->setIcon(Icons::make(QStringLiteral("stop")));
}

// Only the channel stage stays (1CH / 2CH, polarity): what was recorded, as it will be laid out.
static void takeEffectsOff(ChainParams& p)
{
    p.nrOn = p.gateOn = p.eqOn = p.deOn = p.compOn = p.limOn = p.drOn = false;
    p.masterGainDb = 0;
    p.autom = lanesWhere(p.autom, [](const AutoParam& a) { return a.stage == AutoParam::Channels; });
}

ChainParamsPtr MainWindow::playerParams() const
{
    if (!m_bypass)
        return m_project->paramsPtr();
    auto p = std::make_shared<ChainParams>(*m_project->paramsPtr());
    takeEffectsOff(*p);
    return p;
}

void MainWindow::feedPlayer()
{
    ProgramPtr program = m_project->program();
    if (program && m_bypass)
        program = program->with([](ChainParams& p, bool) { takeEffectsOff(p); });
    const ChainParamsPtr params = program ? program->last() : playerParams();
    for (Player* p : {m_player, m_stepPlayer}) {
        p->setPlan(m_project->playPlan());
        p->setParams(params);
        p->setProgram(program);
    }
    watchFx();
}

void MainWindow::watchFx()
{
    const auto& place = m_project->fxPlace();
    const Sequence& s = m_project->sequence();
    m_player->watch(place.target == Project::FxTarget::Block  ? ProgramRenderer::watchBlock(s.active, place.block)
                    : place.target == Project::FxTarget::Deck ? -1 - s.active
                                                              : 0);
}

void MainWindow::followProject()
{
    const Sequence& s = m_project->sequence();
    if (s.id != m_shownSeq && m_player->isPlaying())
        stopPlay();
    if (WaveformView* now = m_waves[s.active]; now != m_wave) { // the other deck is edited now
        WaveformView* before = m_wave;
        m_wave = now;
        placeFollow();
        before->setSelection(before->cursor(), before->cursor());
        before->setChosenBlocks({});
        m_masterWave->setSelection(now->selStart(), now->selEnd());
        lookAt(now);
        m_chosen.clear();
        m_side->blocks()->setChosen({});
    }
    if (s.dual != m_shownDual || m_shownSeq < 0) {
        m_shownDual = s.dual;
        m_rows[1]->setVisible(s.dual);
        for (DeckHead* h : m_heads)
            h->setVisible(s.dual);
        placeMaster();
        m_waves[0]->setMinimumHeight(s.dual ? 88 : 82);
        m_waves[1]->setMinimumHeight(64);
        QTimer::singleShot(0, this, [this]() { // when the row has its size
            m_waves[1 - m_wave->deck()]->setView(m_wave->viewStart(), m_wave->framesPerPixel());
            m_waves[1 - m_wave->deck()]->setVerticalZoom(m_wave->verticalZoom());
            m_waves[1 - m_wave->deck()]->setCursorFrame(m_wave->cursor());
        });
    }
    if (s.id != m_shownSeq) {
        const bool first = m_shownSeq < 0;
        m_shownSeq = s.id;
        m_chosen.clear();
        const auto found = m_seqViews.find(s.id);
        const SeqView view = found == m_seqViews.end() ? SeqView{} : found->second;
        if (!first) {
            m_wave->setSelection(0, 0);
            m_wave->setCursorFrame(view.cursor);
            if (view.fpp > 0)
                m_wave->setView(view.start, view.fpp);
            else
                m_wave->zoomFit();
        }
    }
    feedPlayer();
    if (m_player->needsRestart()) { // another number of effect chains
        const int64_t start = m_playStart;
        const bool away = m_wave->looksAway();
        const BusyScope busy(QStringLiteral("effects"), tr("Preparing the effects…"));
        startPlay(here());
        m_playStart = start;
        if (away) // the user looks at another place: it stays there
            m_wave->setView(m_wave->viewStart(), m_wave->framesPerPixel());
    }
}

void MainWindow::showSequence(int index)
{
    if (index < 0 || index >= int(m_project->sequences().size()) || index == m_project->currentSequence())
        return;
    stopPlay();
    m_seqViews[m_project->sequence().id] = {m_wave->viewStart(), m_wave->framesPerPixel(), m_wave->cursor()};
    m_project->setCurrentSequence(index);
}

QString MainWindow::freeSequenceName(const QString& base) const
{
    const auto taken = [this](const QString& n) {
        return std::any_of(m_project->sequences().begin(), m_project->sequences().end(), [&](const Sequence& s) { return s.name == n; });
    };
    for (int i = base.isEmpty() ? 1 : 2;; ++i) {
        const QString name = base.isEmpty() ? tr("Sequence %1").arg(i) : QStringLiteral("%1 (%2)").arg(base).arg(i);
        if (!taken(name))
            return name;
    }
}

void MainWindow::newSequence()
{
    stopPlay();
    m_seqViews[m_project->sequence().id] = {m_wave->viewStart(), m_wave->framesPerPixel(), m_wave->cursor()};
    m_project->addSequence(freeSequenceName(QString()), false);
    m_message->setText(tr("A new, empty sequence. The others are kept; click their tabs above the waveform. Copy and paste work between them."));
}

void MainWindow::renameSequence(int index)
{
    if (index < 0 || index >= int(m_project->sequences().size()))
        return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Rename the sequence"), tr("New name:"), QLineEdit::Normal, m_project->sequences()[size_t(index)].name, &ok).trimmed();
    if (ok)
        m_project->renameSequence(index, name);
}

void MainWindow::setDual(bool on)
{
    Sequence s = m_project->sequence();
    if (s.dual == on)
        return;
    const size_t blocks = blockSpans(s.decks[1].clips).size();
    if (on) {
        s.dual = true;
        if (blocks == 0) { // the first time: the same channels
            s.decks[1].params.outChannels = 2;
            s.master = ChainParams{};
            s.masterAutom = nullptr;
            s.master.outChannels = m_project->channels();
        }
        m_project->applySequence(tr("Dual deck on"), std::move(s));
        m_message->setText(tr("Two decks: click one to edit it (D). Shift+D or dragging up and down moves blocks to the other deck. The master works on both."));
        return;
    }
    // Back to one: deck B goes, and with it the master
    ChainParams fresh, freshMaster;
    fresh.outChannels = 2;
    freshMaster.outChannels = s.master.outChannels;
    if (blocks > 0 || s.masterAutom || s.decks[1].autom || chainParamsToJson(s.decks[1].params) != chainParamsToJson(fresh) || chainParamsToJson(s.master) != chainParamsToJson(freshMaster)) {
        QMessageBox box(QMessageBox::Warning, tr("Back to a single deck"), tr("Deck B will be discarded."), QMessageBox::NoButton, this);
        box.setInformativeText((blocks > 0 ? tr("Its blocks (%1) and its effects are removed from this sequence, and so are the effects of the master.").arg(blocks)
                                           : tr("Its effects are removed from this sequence, and so are the effects of the master.")) +
                               QLatin1Char('\n') + tr("To keep a block, cancel and move it to deck A first (Shift+D)."));
        QPushButton* discard = box.addButton(tr("Discard deck B"), QMessageBox::AcceptRole);
        discard->setObjectName(QStringLiteral("discardDeck"));
        QPushButton* keep = box.addButton(tr("Cancel"), QMessageBox::RejectRole);
        box.setDefaultButton(keep);
        box.setEscapeButton(keep);
        box.exec();
        if (box.clickedButton() != discard) {
            updateActions(); // the button stays on
            return;
        }
        s = m_project->sequence();
    }
    s.dual = false;
    s.active = 0;
    s.decks[1] = DeckState{};
    s.decks[1].params.outChannels = 2;
    s.master = freshMaster;
    s.masterAutom = nullptr;
    s.decks[0].mute = s.decks[0].solo = false;
    ClipList& clips = s.decks[0].clips; // without the empty space that made it as long as the other
    while (!clips.empty() && clips.back().block == kGapBlock)
        clips.pop_back();
    m_project->applySequence(tr("Dual deck off"), std::move(s));
    m_message->setText(tr("One deck. Ctrl+Z brings deck B back."));
}

void MainWindow::activateDeck(int deck)
{
    if (m_scrubbing || deck == m_project->sequence().active)
        return;
    m_project->setActiveDeck(deck);
}

void MainWindow::toOtherDeck(int64_t delta)
{
    Sequence s = m_project->sequence();
    if (!s.dual || m_chosen.empty())
        return;
    DeckState &from = s.decks[size_t(s.active)], &to = s.decks[size_t(1 - s.active)];
    std::vector<int> covered;
    const int64_t join = int64_t(std::max(10.0, AppSettings::joinMs()) * m_project->rate() / 1000.0);
    const std::vector<int> ids = transferBlocks(from.clips, from.blocks, to.clips, to.blocks, m_chosen, delta, join, &covered);
    if (ids.empty())
        return;
    mergeAdjacent(from.clips);
    mergeAdjacent(to.clips);
    s.active = 1 - s.active;
    const QString name = s.active == 0 ? QStringLiteral("A") : QStringLiteral("B");
    m_project->applySequence(tr("Move the blocks to the other deck"), std::move(s));
    chooseBlocks(ids);
    m_message->setText(covered.empty() ? tr("Now on deck %1.").arg(name)
                                       : tr("Completely covered, and so no longer in the program: %1 blocks. Ctrl+Z brings them back.").arg(covered.size()));
}

void MainWindow::setBypass(bool on)
{
    m_bypass = on;
    aBypass->setChecked(on);
    for (DeckHead* h : m_heads)
        h->setBypass(on);
    m_effects->target()->setBypass(on);
    feedPlayer();
    m_message->setText(on ? tr("Effects are off for now: you hear the sound without them (the settings are kept). Ctrl+B again to turn them on.") : tr("Effects on."));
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
    const int64_t t = std::min(m_wave->cursor(), len);
    const int64_t pre = 2 * int64_t(m_project->rate());
    const int64_t from = std::max<int64_t>(0, t - pre), to = std::min(len, t + pre);
    m_side->media()->stopPreview();
    m_stepPlayer->stop();
    m_player->setDevice(AppSettings::outputDevice());
    feedPlayer();
    QString err;
    if (!m_player->play(m_project->rate(), from, -1, -1, to, &err)) {
        QMessageBox::warning(this, tr("Playback"), err);
        return;
    }
    showSpeed(1);
    m_playStart = from;
    m_playEnd = -1;
    aPlay->setIcon(Icons::make(QStringLiteral("stop")));
}

void MainWindow::showSpeed(int speed)
{
    m_speed = speed;
    m_wave->setSpeedTag(speed == 0 || speed == 1 ? QString() : speed > 0 ? tr("▶▶ × %1").arg(speed) : tr("◀◀ × %1").arg(-speed));
}

void MainWindow::shuttle(int direction)
{
    const int now = m_player->isPlaying() ? m_speed * direction : 0;
    int next = 1;
    if (now > 0) {
        next = now;
        for (const int s : kShuttleSpeeds)
            if (s > now) {
                next = s;
                break;
            }
    }
    playAtSpeed(next * direction);
}

void MainWindow::playAtSpeed(int speed)
{
    const int64_t len = m_project->length();
    if (len == 0 || m_scrubbing || (m_player->isPlaying() && speed == m_speed))
        return;
    const int64_t from = std::clamp<int64_t>(here(), 0, len);
    if (speed > 0 ? from >= len : from <= 0)
        return; // nothing left that way
    m_side->media()->stopPreview();
    m_stepPlayer->stop();
    m_player->setDevice(AppSettings::outputDevice());
    feedPlayer();
    QString err;
    if (!m_player->play(m_project->rate(), from, -1, -1, -1, &err, speed)) {
        stopPlay();
        QMessageBox::warning(this, tr("Playback"), err);
        return;
    }
    showSpeed(speed);
    m_playStart = from;
    m_playEnd = speed > 0 ? len : 0;
    aPlay->setIcon(Icons::make(QStringLiteral("stop")));
    m_message->setText(speed > 0 ? tr("Playing forward, × %1. L: faster, K: stop, J: backward.").arg(speed)
                                 : tr("Playing backward, × %1. J: faster, K: stop, L: forward.").arg(-speed));
}

void MainWindow::stopHere()
{
    if (!m_player->isPlaying())
        return;
    const int64_t t = std::clamp<int64_t>(m_player->position(), 0, m_project->length());
    stopPlay();
    m_wave->setCursorFrame(t);
    m_wave->scrollToFrame(t);
    m_message->setText(QString());
}

void MainWindow::selectClipHere()
{
    const ClipList& clips = m_project->clips();
    const int i = clipAt(clips, std::min(here(), m_project->length() - 1));
    if (i < 0 || i >= int(clips.size()))
        return;
    const int64_t a = clipStart(clips, i);
    m_wave->setSelection(a, a + clips[size_t(i)].length);
}

int64_t MainWindow::edgeFrom(int direction) const
{
    const int64_t now = here();
    int64_t best = direction > 0 ? cutAfter(now) : cutBefore(now);
    const auto consider = [&](int64_t t) {
        if (direction > 0 ? t > now + 1 && t < best : t < now - 1 && t > best)
            best = t;
    };
    for (const Marker& m : m_project->markers())
        consider(m.at);
    if (m_wave->hasSelection()) {
        consider(m_wave->selStart());
        consider(m_wave->selEnd());
    }
    return best;
}

int64_t MainWindow::here() const
{
    return m_player->isPlaying() ? m_player->position() : m_wave->cursor();
}

void MainWindow::moveTo(int64_t t, bool extend)
{
    t = std::clamp<int64_t>(t, 0, m_wave->cursor() > m_project->length() ? m_wave->reach() : m_project->length());
    if (extend) {
        int64_t anchor = m_wave->cursor();
        if (m_wave->hasRange())
            anchor = m_wave->cursor() == m_wave->selStart() ? m_wave->selEnd() : m_wave->selStart();
        m_wave->setSelection(anchor, t);
    } else if (m_wave->hasRange()) {
        m_wave->setSelection(t, t);
    }
    m_wave->setCursorFrame(t);
    m_wave->scrollToFrame(t);
    if (!extend && m_player->isPlaying())
        seek(t);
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
    const int64_t b = m_wave->hasRange() && m_wave->selEnd() > t ? m_wave->selEnd() : t;
    m_wave->setSelection(t, b);
    if (!m_player->isPlaying())
        m_wave->setCursorFrame(t);
    m_message->setText(tr("In point %1").arg(timeText(t, m_project->rate())));
}

void MainWindow::setOutPoint()
{
    const int64_t t = here();
    const int64_t a = m_wave->hasRange() && m_wave->selStart() < t ? m_wave->selStart() : (m_wave->cursor() < t ? m_wave->cursor() : t);
    m_wave->setSelection(a, t);
    m_message->setText(tr("Out point %1").arg(timeText(t, m_project->rate())));
}

void MainWindow::duplicateSel()
{
    if (!m_wave->hasSelection() || masterChosen())
        return;
    const int64_t a = m_wave->selStart(), b = m_wave->selEnd();
    ClipList piece = extract(m_project->clips(), a, b);
    const bool whole = wholeBlocks(a, b);
    const JoinSettings js = joinSettings();
    editBlocks(tr("Duplicate"), [&](ClipList& c, BlockData& d) {
        if (whole)
            renewBlocks(piece, d, c);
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
    m_stepPlayer->stop();
    m_player->stop();
    showSpeed(0);
    showPlayhead(-1);
    aPlay->setIcon(Icons::make(QStringLiteral("play")));
    updateTimes();
}

void MainWindow::stepTo(int64_t t, bool extend)
{
    const int64_t before = m_wave->cursor();
    moveTo(t, extend);
    const int64_t now = m_wave->cursor();
    if (now == before || now >= m_project->length() || m_player->isPlaying())
        return; // while playing it is heard anyway
    m_side->media()->stopPreview();
    if (!m_stepPlayer->isPlaying()) {
        m_stepPlayer->setDevice(AppSettings::outputDevice());
        feedPlayer();
        QString err;
        if (!m_stepPlayer->scrub(m_project->rate(), now, &err)) {
            m_message->setText(err);
            return;
        }
    }
    m_stepPlayer->hear(now);
    m_stepRest.start();
}

void MainWindow::startScrub(int64_t t)
{
    stopPlay();
    m_side->media()->stopPreview();
    m_stepPlayer->stop();
    m_player->setDevice(AppSettings::outputDevice());
    feedPlayer();
    QString err;
    m_scrubbing = m_player->scrub(m_project->rate(), t, &err);
    if (!m_scrubbing)
        m_message->setText(err);
}

void MainWindow::seek(int64_t t)
{
    if (!m_player->isPlaying() || m_scrubbing) {
        m_wave->setCursorFrame(t);
        return;
    }
    // The sound goes on without a stop, also while the mouse is drawn along the ruler
    t = std::clamp<int64_t>(t, 0, std::max<int64_t>(0, m_project->length() - 1));
    const bool fast = m_speed != 1;
    const PlayRange r = fast ? PlayRange{} : playRange(t);
    m_player->setHold(std::any_of(std::begin(m_waves), std::end(m_waves), [](const WaveformView* v) { return v->rulerHeld(); }));
    m_player->seek(t, r.loopA, r.loopB, r.stopAt);
    m_playStart = t;
    if (!fast)
        m_playEnd = r.stopAt >= 0 ? r.stopAt : m_project->length();
    m_wave->followAgain();
}

void MainWindow::onPlayerFinished(const QString& message)
{
    m_scrubbing = false;
    stopPlay();
    if (message.isEmpty() && !aReturn->isChecked() && m_playEnd >= 0)
        m_wave->setCursorFrame(m_playEnd);
    if (!message.isEmpty())
        QMessageBox::warning(this, tr("Playback"), message);
}

void MainWindow::contextMenu(const QPoint& pos, int64_t t)
{
    QMenu menu(this);
    for (QAction* a : {aCut, aCopy, aPaste, aDelete, aSilence, aTrim})
        menu.addAction(a);
    menu.addSeparator();
    for (QAction* a : {aSplit, aFadeIn, aFadeOut, aXfade, aNoFades, aGain, aNormalize, aNormalizeAvg, aTimeShift, aRestore, aRemoveDc, aDeclick})
        menu.addAction(a);
    menu.addSeparator();
    if (m_chosen.empty() || m_wave->blockNameAt(m_wave->mapFromGlobal(pos)))
        if (const int id = blockAt(m_project->clips(), t); std::find(m_chosen.begin(), m_chosen.end(), id) == m_chosen.end() && m_wave->blockNameAt(m_wave->mapFromGlobal(pos)))
            chooseBlocks({id});
    fillBlockMenu(menu.addMenu(tr("Blocks")));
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

// ---------------------------------------------------------------- blocks and groups

void MainWindow::chooseBlocks(const std::vector<int>& ids, bool select)
{
    const bool other = m_chosen != ids;
    m_chosen = ids;
    if (other || m_project->fxBlocks() != ids)
        m_project->setFxBlocks(ids);
    if (select && !ids.empty()) // the panel shows the block that was clicked; a time range leaves it as it is
        m_project->setFxPlace({Project::FxTarget::Block, ids.front()});
    m_wave->setChosenBlocks(ids);
    m_side->blocks()->setChosen(ids);
    if (select && !ids.empty()) {
        // Side by side they are the selection; else the first one is shown
        const auto spans = blockSpans(m_project->clips());
        int64_t from = -1, to = -1;
        bool together = true;
        for (const BlockSpan& s : spans) {
            if (std::find(ids.begin(), ids.end(), s.id) == ids.end())
                continue;
            together = together && (from < 0 || s.from == to);
            from = from < 0 ? s.from : from;
            to = s.to;
        }
        if (from >= 0) {
            m_choosing = true;
            m_wave->setSelection(from, together ? to : from);
            m_wave->setCursorFrame(from);
            m_choosing = false;
            if (!m_player->isPlaying() && (from < int64_t(m_wave->viewStart()) || from > int64_t(m_wave->viewStart()) + m_wave->visibleFrames()))
                m_wave->scrollToFrame(from);
        }
    }
    updateActions();
}

std::vector<int> MainWindow::targetBlocks() const
{
    if (!m_chosen.empty())
        return m_chosen;
    const int id = blockAt(m_project->clips(), here());
    return id ? std::vector<int>{id} : std::vector<int>{};
}

void MainWindow::blockFromSelection()
{
    if (!m_wave->hasSelection())
        return;
    int id = 0;
    editBlocks(tr("Make a block"), [&](ClipList& c, BlockData& d) { id = blockFromRange(c, d, m_wave->selStart(), m_wave->selEnd()); });
    if (id)
        chooseBlocks({id});
}

void MainWindow::joinChosen()
{
    const std::vector<int> ids = targetBlocks();
    editBlocks(tr("Join blocks"), [&](ClipList& c, BlockData&) {
        if (!joinBlocks(c, ids))
            m_message->setText(tr("Choose blocks that lie side by side."));
    });
}

void MainWindow::groupChosen()
{
    const std::vector<int> ids = targetBlocks();
    int g = 0;
    editBlocks(tr("Group"), [&](ClipList& c, BlockData& d) { g = groupBlocks(c, d, ids, tr("Group")); });
    if (g)
        m_message->setText(tr("In one group: %1").arg(m_project->blocks().group(g)->name));
}

void MainWindow::ungroupChosen()
{
    const std::vector<int> ids = targetBlocks();
    editBlocks(tr("Ungroup"), [&](ClipList&, BlockData& d) { ungroupBlocks(d, ids); });
}

void MainWindow::bounceChosen()
{
    const Sequence& q = m_project->sequence();
    const DeckState& deck = q.decks[size_t(q.active)];
    const std::vector<int> ids = withGroups(deck.clips, deck.blocks, targetBlocks());
    BouncePiece piece;
    if (const BounceProblem problem = cutBounce(deck, ids, m_project->sources(), false, &piece); problem != BounceProblem::None) {
        if (problem == BounceProblem::BlocksBetween)
            QMessageBox::information(this, tr("Block bounce"), tr("Other blocks lie between the chosen ones. Choose those too, or move them away first."));
        return;
    }
    chooseBlocks(ids);
    BounceDialog d(this, int(ids.size()), q.dual ? (q.active == 0 ? tr("deck A") : tr("deck B")) : QString(), hasDeckEffects(deck), blockSpans(deck.clips).size() > ids.size());
    if (d.exec() == QDialog::Accepted)
        bounceBlocks(ids, d.withDeck());
}

bool MainWindow::bounceBlocks(const std::vector<int>& ids, bool withDeck)
{
    BouncePiece piece;
    if (cutBounce(m_project->sequence().decks[size_t(m_project->sequence().active)], ids, m_project->sources(), withDeck, &piece) != BounceProblem::None)
        return false;
    if (m_player->isPlaying())
        stopPlay();
    // Beside the project; without one yet, in the music folder
    const QFileInfo project(m_project->path());
    QDir folder(m_project->path().isEmpty() ? QDir(QStandardPaths::writableLocation(QStandardPaths::MusicLocation)).filePath(QStringLiteral("Tapecut bounce"))
                                            : project.absoluteDir().filePath(project.completeBaseName() + QStringLiteral(" bounce")));
    if (!folder.mkpath(QStringLiteral("."))) {
        QMessageBox::warning(this, tr("Block bounce"), tr("The folder cannot be made: %1").arg(QDir::toNativeSeparators(folder.absolutePath())));
        return false;
    }
    QString base = piece.name.simplified();
    for (const QChar c : QStringLiteral("\\/:*?\"<>|"))
        base.replace(c, QLatin1Char('_'));
    base = base.left(60);
    while (base.endsWith(QLatin1Char('.')) || base.endsWith(QLatin1Char(' ')))
        base.chop(1);
    if (base.isEmpty())
        base = QStringLiteral("bounce");
    QString path = folder.filePath(base + QStringLiteral("_bounce.wav"));
    for (int n = 2; QFileInfo::exists(path); ++n)
        path = folder.filePath(QStringLiteral("%1_bounce_%2.wav").arg(base).arg(n));
    ExportResult r;
    std::shared_ptr<Source> made;
    QString why;
    const int rate = m_project->rate();
    if (!runBusy(tr("Making one waveform of the blocks…"), [&, sources = m_project->sources(), repairs = m_project->repairs(), shape = m_project->crossfadeShape(),
                                                            threads = AppSettings::exportThreads()](std::atomic<int>& pr, std::atomic<bool>& c) {
            r = writeBounce(piece, sources, repairs, shape, rate, threads, path, [&](double v) { pr = int(v * 700); }, &c);
            if (r.ok)
                made = loadSource(path, rate, AppSettings::cacheDir(), {[&](double v) { pr = 700 + int(v * 290); }, &c}, &why);
        }) || !made) {
        if (!r.error.isEmpty() || !why.isEmpty())
            QMessageBox::warning(this, tr("Block bounce"), r.error.isEmpty() ? why : r.error);
        return false;
    }
    const int source = m_project->addSource(made);
    m_project->replaceSources(m_project->sources()); // the plan sees the new source
    Sequence after = m_project->sequence();
    DeckState& deck = after.decks[size_t(after.active)];
    const int id = placeBounce(deck.clips, deck.blocks, deck.autom, piece, source);
    if (withDeck)
        resetDeck(deck);
    m_project->applySequence(tr("Block bounce"), std::move(after));
    chooseBlocks({id});
    m_message->setText((withDeck ? tr("Bounced to one waveform; the effects of the blocks and of the deck are in it and start afresh. File: %1")
                                 : tr("Bounced to one waveform; the effects of the blocks are in it and start afresh. File: %1")).arg(QDir::toNativeSeparators(path)));
    return true;
}

void MainWindow::moveBlocksBefore(int before)
{
    const std::vector<int> ids = targetBlocks();
    if (ids.empty())
        return;
    const auto order = orderMoved(m_project->clips(), ids, before);
    std::vector<int> now;
    for (const BlockSpan& s : blockSpans(m_project->clips()))
        now.push_back(s.id);
    if (order == now)
        return;
    editBlocks(tr("Move blocks"), [&](ClipList& c, BlockData&) { c = arrangeBlocks(c, order, true); });
    chooseBlocks(ids);
}

void MainWindow::shiftBlocks(int64_t delta)
{
    const std::vector<int> ids = targetBlocks();
    if (ids.empty())
        return;
    std::vector<int> covered;
    const int64_t join = int64_t(std::max(10.0, AppSettings::joinMs()) * m_project->rate() / 1000.0);
    editBlocks(tr("Move blocks"), [&](ClipList& c, BlockData&) { moveBlocks(c, ids, delta, join, &covered); });
    chooseBlocks(ids);
    if (!covered.empty()) {
        m_message->setText(tr("Completely covered, and so no longer in the program: %1 blocks. Ctrl+Z brings them back.").arg(covered.size()));
        return;
    }
    for (int id : ids)
        for (bool start : {true, false})
            if (blockEdge(m_project->clips(), id, start).mode == EdgeMode::Crossfade) {
                m_message->setText(tr("Crossfaded where the blocks overlap. Click the crossfade to change its curve or length, or to turn it off."));
                return;
            }
    m_message->setText(tr("Moved. The empty space is silent; “Close the gaps” in the Blocks menu removes it."));
}

static QIcon crossfadeIcon(FadeShape shape)
{
    QPixmap pm(56, 40);
    pm.fill(Qt::transparent);
    pm.setDevicePixelRatio(2);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    for (bool in : {true, false}) {
        QPainterPath path;
        for (int x = 0; x <= 24; ++x) {
            const QPointF at(2 + x, 18 - 16 * fadeCurve(shape, in ? x / 24.0 : 1 - x / 24.0));
            x == 0 ? path.moveTo(at) : path.lineTo(at);
        }
        p.setPen(QPen(in ? Theme::colors().accent : Theme::colors().fade, 1.8));
        p.drawPath(path);
    }
    return QIcon(pm);
}

void MainWindow::changeCrossfade(int join, int64_t frames, int shape)
{
    editBlocks(tr("Crossfade"), [&](ClipList& c, BlockData&) { setCrossfade(c, join, frames, shape, m_project->sources()); });
}

void MainWindow::fillCrossfadeMenu(QMenu* menu, int join)
{
    const ClipList& clips = m_project->clips();
    if (join <= 0 || join >= int(clips.size()))
        return;
    const Clip at = clips[size_t(join)];
    const double rate = m_project->rate();
    const bool on = at.xfade > 0;
    // Turned on again: as long as the two sides were laid over each other, or half a second
    const int64_t length = on ? at.xfade : int64_t(rate / 2);
    QAction* title = menu->addAction(on ? tr("Crossfade: %1 s").arg(double(at.xfade) / rate, 0, 'f', 3) : tr("No crossfade here"));
    title->setEnabled(false);
    menu->addSeparator();
    const auto choice = [&](const QString& text, bool checked, int64_t frames, int shape) {
        QAction* a = menu->addAction(checked ? text + QStringLiteral("　✓") : text); // the icon takes the place of a check mark
        QFont f = menu->font();
        f.setBold(checked);
        a->setFont(f);
        connect(a, &QAction::triggered, this, [this, join, at, frames, shape]() {
            const ClipList& now = m_project->clips();
            if (join < int(now.size()) && now[size_t(join)] == at) // still the same place
                changeCrossfade(join, frames, shape);
        });
        return a;
    };
    choice(tr("Off (changes over at once)"), !on, 0, -1);
    menu->addSeparator();
    choice(tr("Curve as in the settings"), on && at.xShape < 0, length, -1)->setIcon(crossfadeIcon(m_project->crossfadeShape()));
    for (int s = 0; s < kFadeShapeCount; ++s)
        choice(fadeShapeName(FadeShape(s)), on && at.xShape == s, length, s)->setIcon(crossfadeIcon(FadeShape(s)));
    menu->addSeparator();
    QAction* longer = menu->addAction(tr("Change the length…"));
    longer->setEnabled(on);
    connect(longer, &QAction::triggered, this, [this, join, at, rate]() {
        bool ok = false;
        const double sec = QInputDialog::getDouble(this, tr("Crossfade"), tr("Length in seconds:"), double(at.xfade) / rate, 0.01, 60, 3, &ok);
        const ClipList& now = m_project->clips();
        if (ok && join < int(now.size()) && now[size_t(join)] == at)
            changeCrossfade(join, int64_t(sec * rate), at.xShape);
    });
}

void MainWindow::closeAllGaps()
{
    int64_t a = 0, b = m_project->length();
    if (m_wave->hasSelection()) { // those in the selection, when there are any
        ClipList c = m_project->clips();
        if (closeGaps(c, m_wave->selStart(), m_wave->selEnd())) {
            a = m_wave->selStart();
            b = m_wave->selEnd();
        }
    }
    editBlocks(tr("Close the gaps"), [&](ClipList& c, BlockData&) { closeGaps(c, a, b); });
}

void MainWindow::showMemo()
{
    if (!m_memo) {
        m_memo = new MemoWindow(m_project, this);
        connect(m_memo, &MemoWindow::saveRequested, this, [this]() { aSave->trigger(); });
    }
    m_memo->show();
    m_memo->raise();
    m_memo->activateWindow();
}

void MainWindow::moveChosen(int direction)
{
    const std::vector<int> ids = targetBlocks();
    const auto spans = blockSpans(m_project->clips());
    const auto in = [&](size_t i) { return std::find(ids.begin(), ids.end(), spans[i].id) != ids.end(); };
    size_t first = spans.size(), last = 0;
    for (size_t i = 0; i < spans.size(); ++i)
        if (in(i)) {
            first = std::min(first, i);
            last = i;
        }
    if (first == spans.size() || (direction < 0 ? first == 0 : last + 1 >= spans.size()))
        return;
    moveBlocksBefore(direction < 0 ? spans[first - 1].id : last + 2 < spans.size() ? spans[last + 2].id : 0);
}

void MainWindow::colorChosen(int color)
{
    const std::vector<int> ids = targetBlocks();
    editBlocks(tr("Block color"), [&](ClipList&, BlockData& d) {
        for (int id : ids)
            if (Block* b = d.find(id)) {
                b->color = color;
                if (BlockGroup* g = d.group(b->group))
                    g->color = color;
            }
    });
}

void MainWindow::renameBlock(int id)
{
    const std::vector<int> ids = targetBlocks();
    if (id == 0 && !ids.empty())
        id = ids.front();
    if (id == 0)
        return;
    showSide(true);
    m_side->showBlocks();
    m_side->blocks()->renameBlock(id);
}

void MainWindow::exportBlocksDialog()
{
    const auto units = blockUnits(m_project->clips(), m_project->blocks());
    if (units.empty())
        return;
    ExportDialog d(this, *m_project, units, m_chosen);
    if (d.exec() != QDialog::Accepted)
        return;
    std::vector<UnitFiles> files;
    for (auto& [index, targets] : d.unitTargets())
        files.push_back({units[size_t(index)], targets});
    exportUnits(files, nullptr, d.highQuality());
}

bool MainWindow::exportUnits(const std::vector<UnitFiles>& units, QString* report, bool highQuality)
{
    std::atomic<int> progress{0}, current{0};
    std::atomic<bool> cancel{false};
    int64_t total = 0, done = 0;
    for (const UnitFiles& u : units)
        total += u.unit.length;
    QString error;
    QStringList written;
    const ClipList clips = m_project->clips();
    const SourceMap sources = m_project->sources();
    const Sequence sequence = m_project->sequence();
    ui::runWithProgress(this, tr("Exporting…"), progress, cancel, [&]() {
        for (size_t i = 0; i < units.size() && !cancel; ++i) {
            const UnitFiles& u = units[i];
            current = int(i);
            ExportJob job;
            // On its own: whole at both ends, without the sound of its neighbours
            Sequence one = sequence;
            DeckState& deck = one.decks[size_t(one.active)];
            deck.clips = arrangeBlocks(clips, u.unit.ids);
            deck.mute = false;
            one.decks[size_t(1 - one.active)] = {};
            job.plan = std::make_shared<RenderPlan>(deck.clips, sources, AppSettings::crossfadeShape(), m_project->repairs());
            job.params = std::make_shared<ChainParams>(deck.params);
            if (const ProgramPtr p = makeProgram(one, sources, AppSettings::crossfadeShape(), m_project->repairs())) { // with the effects of its deck and the master
                job.program = p;
                job.plan = p->dry;
                job.params = p->last();
            }
            job.projectRate = m_project->rate();
            job.to = job.plan->length();
            job.targets = u.targets;
            job.highQuality = highQuality;
            job.threads = AppSettings::exportThreads();
            const ExportResult r = runExport(job, [&](double v) { progress = int((double(done) + v * double(u.unit.length)) * 1000.0 / double(std::max<int64_t>(1, total))); }, &cancel);
            done += u.unit.length;
            if (!r.ok) {
                error = r.cancelled ? QString() : r.error;
                return;
            }
            for (const ExportTarget& t : u.targets)
                written << t.path;
        }
    }, [&]() { return tr("Exporting %1 (%2 of %3)…").arg(units[size_t(current)].unit.name).arg(current + 1).arg(units.size()); });
    const QString text = cancel ? tr("Export cancelled. Files finished before: %1").arg(written.size())
                         : error.isEmpty() ? tr("Exported %1 files, one for each group or block.").arg(written.size()) : error;
    m_message->setText(text);
    if (report) {
        *report = text;
        return error.isEmpty() && !cancel;
    }
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("Export"), error);
        return false;
    }
    if (cancel)
        return false;
    QMessageBox box(QMessageBox::Information, tr("Export"), text, QMessageBox::Ok, this);
    QPushButton* openFolder = box.addButton(tr("Open the folder"), QMessageBox::ActionRole);
    box.exec();
    if (box.clickedButton() == openFolder && !written.isEmpty())
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(written.front()).absolutePath()));
    return true;
}

// ---------------------------------------------------------------- markers

void MainWindow::addMarker(int64_t at)
{
    if (m_project->length() == 0)
        return;
    if ((at >= 0 ? at : here()) > m_project->length()) {
        m_message->setText(tr("Nothing is here yet. Markers go up to the end of the program."));
        return;
    }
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
    m_side->setFolded(!on);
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
    s.remove("window/split"); // up to 1.4.0
    e->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e)
{
    if (e->mimeData()->hasUrls())
        e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* e)
{
    if (const QPoint at = m_waves[1]->mapFrom(this, e->position().toPoint()); m_project->sequence().dual)
        activateDeck(m_waves[1]->rect().contains(at) ? 1 : m_waves[0]->rect().contains(m_waves[0]->mapFrom(this, e->position().toPoint())) ? 0 : m_project->sequence().active);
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
