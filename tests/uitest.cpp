// SPDX-License-Identifier: GPL-3.0-only
// Screen test: tapecut_uitest <work dir> [en|ja] [dark|light]
// Makes a test WAV, imports it into the main window without dialogs, edits a little, saves pictures of the
// window and the dialogs, exports, and saves / reopens the project.

#include "app/AppSettings.h"
#include "app/DialogFit.h"
#include "app/Theme.h"
#include "core/AudioFile.h"
#include "dsp/Analysis.h"
#include "dsp/Declick.h"
#include "core/Exporter.h"
#include "ui/AutomationBar.h"
#include "ui/Decks.h"
#include "ui/Dialogs.h"
#include "ui/EffectsPanel.h"
#include "ui/MainWindow.h"
#include "ui/MeterPanel.h"
#include "ui/Hardware.h"
#include "ui/Busy.h"
#include "ui/ProgressDialog.h"
#include "ui/BlockPanel.h"
#include "ui/SidePanel.h"
#include "ui/MemoWindow.h"
#include "ui/Presets.h"
#include "ui/RestoreDialog.h"
#include "ui/TimeShiftDialog.h"
#include "ui/ToolPalette.h"
#include "ui/WaveformView.h"

#include <thread>
#include <atomic>
#include <QTreeWidget>
#include <QPlainTextEdit>
#include <QAbstractButton>
#include <QMouseEvent>
#include <QMessageBox>
#include <QTimer>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QThread>
#include "dsp/Spectrum.h"
#include <QMenuBar>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QMap>
#include <QSplitter>
#include <QStyleOptionComboBox>
#include <QTabBar>
#include <QToolButton>
#include <QTranslator>

#include <windows.h>

#include <cmath>
#include <cstdio>

using namespace tc;

static int g_fail = 0;
#define CHECK(c)                                                       \
    do {                                                               \
        if (!(c)) {                                                    \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                  \
        }                                                              \
    } while (0)

static QString makeTone(const QString& path, int rate, int seconds)
{
    WriteFormat f;
    f.type = FileType::Wav;
    f.sampleRate = rate;
    f.channels = 2;
    f.sampleFormat = SampleFormat::Int24;
    QString err;
    auto w = createWriter(path, f, &err);
    if (!w)
        return err;
    const int n = rate * seconds;
    std::vector<float> buf(static_cast<size_t>(rate) * 2);
    uint32_t seed = 1;
    for (int t0 = 0; t0 < n; t0 += rate) {
        for (int i = 0; i < rate; ++i) {
            const double t = double(t0 + i) / rate;
            // speech-like bursts over a little hiss, quiet first second
            double env = t < 1.0 ? 0.0 : 0.5 + 0.5 * std::sin(t * 2.1) * std::sin(t * 0.7);
            for (double at : {7.1, 15.7, 33.9}) // quieter around the knocks
                env *= 1.0 - 0.75 * std::clamp((2.1 - std::abs(t - at)) * 5.0, 0.0, 1.0);
            seed = seed * 1664525u + 1013904223u;
            const double noise = (double(seed >> 9) / double(1 << 23) - 0.5) * 0.01;
            // three short knocks
            double knock = 0;
            for (double at : {7.1, 15.7, 33.9})
                if (t >= at && t < at + 0.006)
                    knock += 0.85 * std::exp(-(t - at) * 600.0) * std::sin(2 * M_PI * 1800 * (t - at));
            // four electric clicks of 1 to 4 samples
            const int at = t0 + i;
            double click = 0;
            for (int c : {rate * 5, rate * 23, rate * 29 + 100, rate * 36})
                if (at >= c && at < c + 1 + (c / rate) % 4)
                    click = (at - c) % 2 == 0 ? 0.9 : -0.7;
            buf[size_t(i) * 2] = float(env * 0.6 * std::sin(2 * M_PI * 220 * t) * std::sin(2 * M_PI * 3 * t) + noise + knock + click);
            buf[size_t(i) * 2 + 1] = float(env * 0.5 * std::sin(2 * M_PI * 330 * t + 0.4) + noise + knock * 0.9 + click * 0.8);
        }
        if (!w->write(buf.data(), rate))
            return w->error();
    }
    return w->finish() ? QString() : w->error();
}

// Screenshots go into the manual: no user name, and the app's own folder names.
static void hideUserName(QWidget* root)
{
    const QString user = QDir::home().dirName();
    const QString other = qApp->property("tc_lang").toString() == QLatin1String("ja") ? QString::fromUtf8("ユーザー名") : QStringLiteral("user");
    const auto fix = [&](QString t) {
        t.replace(QRegularExpression(QStringLiteral("TapecutTest[-a-z]*")), QStringLiteral("Tapecut"));
        t.replace(QLatin1Char('/') + user + QLatin1Char('/'), QLatin1Char('/') + other + QLatin1Char('/'));
        t.replace(QLatin1Char('\\') + user + QLatin1Char('\\'), QLatin1Char('\\') + other + QLatin1Char('\\'));
        return t;
    };
    for (QLineEdit* e : root->findChildren<QLineEdit*>())
        e->setText(fix(e->text()));
    for (QLabel* l : root->findChildren<QLabel*>())
        l->setText(fix(l->text()));
}

// Every text on a button, a list box, a tab or a one-line label is shown whole, without dots.
static void checkTexts(QWidget* root, const QString& where)
{
    const auto bad = [&](const QWidget* x, const QString& text) {
        ++g_fail;
        std::printf("FAIL text cut in %s: \"%s\" (%s, width %d of %d)\n", qPrintable(where), qPrintable(text), x->metaObject()->className(), x->width(), x->sizeHint().width());
    };
    for (QAbstractButton* b : root->findChildren<QAbstractButton*>()) {
        if (!b->isVisible() || b->text().isEmpty() || b->property("kind").toString() == QLatin1String("help")) // the round “?” has a fixed size
            continue;
        auto* t = qobject_cast<QToolButton*>(b);
        if (t && t->toolButtonStyle() == Qt::ToolButtonIconOnly && !t->icon().isNull())
            continue;
        const QString text = t && t->defaultAction() ? t->defaultAction()->iconText() : b->text();
        if (b->width() < b->sizeHint().width() || text.endsWith(QChar(0x2026)) || text.endsWith(QLatin1String("...")))
            bad(b, text);
    }
    for (QComboBox* c : root->findChildren<QComboBox*>()) {
        if (!c->isVisible())
            continue;
        QStyleOptionComboBox o;
        o.initFrom(c);
        const int room = c->style()->subControlRect(QStyle::CC_ComboBox, &o, QStyle::SC_ComboBoxEditField, c).width();
        for (int i = 0; i < c->count() && i < 40; ++i)
            if (c->fontMetrics().horizontalAdvance(c->itemText(i)) > room)
                bad(c, c->itemText(i));
    }
    for (QTabBar* t : root->findChildren<QTabBar*>())
        if (t->isVisible() && t->sizeHint().width() > t->width())
            bad(t, t->tabText(0));
    for (QLabel* l : root->findChildren<QLabel*>())
        if (l->isVisible() && !l->wordWrap() && !l->text().isEmpty() && l->width() < l->sizeHint().width())
            bad(l, l->text());
}

static void shot(QWidget* w, const QString& path)
{
    QApplication::processEvents();
    QApplication::processEvents();
    checkTexts(w, QFileInfo(path).completeBaseName());
    w->grab().save(path);
    if (auto* d = qobject_cast<QDialog*>(w); d && d->isVisible()) {
        for (QLabel* l : d->findChildren<QLabel*>())
            if (l->isVisible() && l->font().pointSizeF() > 0 && l->font().pointSizeF() < dialogFont().pointSizeF() - 0.1) {
                ++g_fail;
                std::printf("FAIL small letters in %s: %s\n", qPrintable(QFileInfo(path).completeBaseName()), qPrintable(l->text()));
            }
        // In the middle of this screen, then on smaller ones: all inside, the buttons in sight
        const auto fits = [&](const QRect& r, const char* what) {
            QApplication::processEvents();
            QApplication::processEvents();
            const QRect f = d->frameGeometry();
            bool ok = r.contains(f) && std::abs(f.center().x() - r.center().x()) <= 2 && std::abs(f.center().y() - r.center().y()) <= 2;
            for (QDialogButtonBox* b : d->findChildren<QDialogButtonBox*>())
                ok = ok && b->isVisible() && d->rect().contains(QRect(b->mapTo(d, QPoint(0, 0)), b->size()));
            if (!ok) {
                ++g_fail;
                std::printf("FAIL %s does not fit %s: %d,%d %dx%d\n", qPrintable(QFileInfo(path).completeBaseName()), what, f.x(), f.y(), f.width(), f.height());
            }
        };
        fits(d->screen()->availableGeometry(), "this screen");
        for (const QSize& s : {QSize(1280, 672), QSize(1024, 552), QSize(911, 464)}) { // 1080p at 150 %, small laptops, 1366 x 768 at 150 %
            const QRect r(QPoint(40, 30), s);
            fitDialog(d, r);
            fits(r, qPrintable(QStringLiteral("%1 x %2").arg(s.width()).arg(s.height())));
        }
        d->grab().save(QString(path).replace(QStringLiteral(".png"), QStringLiteral("-small.png")));
    }
    std::printf("picture %s\n", qPrintable(QDir::toNativeSeparators(path)));
}

int main(int argc, char* argv[])
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    QApplication app(argc, argv);
    // Settings and presets of its own, so that several can run at the same time
    const QString testName = QStringLiteral("TapecutTest-%1-%2").arg(argc > 2 ? QString::fromLatin1(argv[2]) : QStringLiteral("x"), argc > 3 ? QString::fromLatin1(argv[3]) : QStringLiteral("x"));
    QApplication::setApplicationName(testName);
    QApplication::setOrganizationName(testName);
    if (argc < 2) {
        std::printf("usage: tapecut_uitest <work dir> [en|ja] [dark|light]\n");
        return 2;
    }
    const QString dir = QString::fromLocal8Bit(argv[1]);
    const QString lang = argc > 2 ? QString::fromLocal8Bit(argv[2]) : QStringLiteral("en");
    const bool dark = argc > 3 ? QString::fromLocal8Bit(argv[3]) != QLatin1String("light") : true;
    QDir().mkpath(dir);
    app.setProperty("tc_lang", lang);
    QTranslator own, qtTexts;
    if (lang == QLatin1String("ja")) {
        CHECK(own.load(QStringLiteral(":/i18n/tapecut_ja.qm")));
        QApplication::installTranslator(&own);
        if (qtTexts.load(QStringLiteral(":/i18n/qtbase_ja.qm")))
            QApplication::installTranslator(&qtTexts);
    }
    Theme::apply(app, dark ? Theme::Mode::Dark : Theme::Mode::Light);
    const QString tag = lang + (dark ? QStringLiteral("-dark") : QStringLiteral("-light"));

    std::printf("step: tone\n");
    const QString wav = QDir(dir).filePath(QStringLiteral("tone48c.wav"));
    { // always made anew: an older one may hold another sound
        const QString e = makeTone(wav, 48000, 40);
        CHECK(e.isEmpty());
    }

    installDialogFit(app);
    std::printf("step: window\n");
    MainWindow w;
    std::printf("step: show\n");
    w.resize(1860, 940);
    w.show();
    QApplication::processEvents();
    std::printf("step: import\n");
    CHECK(w.importFiles({wav}, false));
    std::printf("step: imported\n");
    CHECK(w.project()->rate() == 48000);
    CHECK(w.project()->length() == 48000 * 40);
    WaveformView* v = w.waveform();
    // A cut with the join, then a fade-in by command and a selection.
    v->setSelection(48000 * 10, 48000 * 12);
    QApplication::processEvents();
    const int64_t before = w.project()->length();
    QMetaObject::invokeMethod(&w, [&]() {
        for (QAction* a : w.actions())
            if (a->shortcut() == QKeySequence(Qt::Key_Delete))
                a->trigger();
    });
    QApplication::processEvents();
    CHECK(w.project()->length() == before - 48000 * 2);
    v->setSelection(0, 48000 * 2);
    for (QAction* a : w.actions())
        if (a->shortcut() == QKeySequence(QStringLiteral("Alt+I")))
            a->trigger();
    CHECK(w.project()->clips().front().fadeIn == 48000 * 2);
    // Markers: named, kept on their sound through a cut before them
    {
        const bool ja = lang == QLatin1String("ja");
        const auto u = [](const char* s) { return QString::fromUtf8(s); };
        w.project()->applyMarkers(QStringLiteral("test"), {{48000 * 3, ja ? u("オープニング") : u("Opening")},
                                                           {48000 * 14, ja ? u("質問 1") : u("Question 1")},
                                                           {48000 * 24, ja ? u("言い直し") : u("Retake")},
                                                           {48000 * 31, ja ? u("質問 2") : u("Question 2")}});
        CHECK(w.project()->markers().size() == 4);
        const int64_t m2 = w.project()->markers()[1].at;
        v->setSelection(48000 * 5, 48000 * 6);
        for (QAction* a : w.actions())
            if (a->shortcut() == QKeySequence(Qt::Key_Delete))
                a->trigger();
        CHECK(w.project()->markers()[1].at == m2 - 48000);
        w.project()->undoStack()->undo();
        CHECK(w.project()->markers()[1].at == m2);
        // Save and load keep them
        const QString proj = QDir(dir).filePath(QStringLiteral("markers.tapecut"));
        QString err;
        CHECK(w.project()->save(proj, &err));
        Project probe;
        std::vector<Project::FileSource> files;
        CHECK(probe.load(proj, &files, &err));
        CHECK(probe.markers() == w.project()->markers());
        w.side()->showMarkers();
        w.side()->markers()->setPosition(48000 * 20);
    }
    // A preset: saved by file, used again
    {
        ChainParams p = w.project()->params();
        p.compOn = true;
        p.compRatio = 4;
        QFile f(QDir(presetFolder(effectPresets())).filePath(QStringLiteral("Interview.tcpreset")));
        CHECK(f.open(QIODevice::WriteOnly));
        QJsonObject root;
        root[u"app"] = QStringLiteral("Tapecut");
        root[u"effects"] = chainParamsToJson(p);
        f.write(QJsonDocument(root).toJson());
        f.close();
        CHECK(presetNames(effectPresets(), PresetPlace::App, w.project()).contains(QStringLiteral("Interview")));
        PresetBar* bar = w.effects()->presets();
        CHECK(bar->load(QStringLiteral("Interview"), PresetPlace::App));
        CHECK(w.project()->params().compOn && w.project()->params().compRatio == 4);
        w.project()->undoStack()->undo();
        const auto name = [&](const char* j, const char* e) { return QString(tag).startsWith(QStringLiteral("ja")) ? QString::fromUtf8(j) : QString::fromLatin1(e); };
        CHECK(!w.project()->params().compOn);
        // One in the project, and a memo: both kept in its file
        CHECK(writePreset(effectPresets(), PresetPlace::Project, w.project(), name("対談の部屋", "Talk room"), chainParamsToJson(p), nullptr));
        CHECK(w.project()->isModified());
        QTimer::singleShot(300, &w, [&]() {
            QWidget* d = QApplication::activeModalWidget();
            CHECK(d && d->objectName() == u"savePreset");
            if (d) {
                shot(d, QDir(dir).filePath(QStringLiteral("dlg-preset-%1.png").arg(tag)));
                d->close();
            }
        });
        bar->saveDialog();
        QMenu menu;
        bar->fillMenu(&menu);
        CHECK(menu.actions().size() == 4);
        for (QAction* a : w.actions())
            if (a->shortcut() == QKeySequence(QStringLiteral("Ctrl+Shift+N")))
                a->trigger();
        auto* memo = w.findChild<MemoWindow*>();
        CHECK(memo && memo->isVisible());
        if (memo) {
            memo->text()->setPlainText(name("1:20 からの咳を切る\n後半の BGM は 3 dB 下げる\n納品は 48 kHz / 24 ビット", "Cut the cough at 1:20\nMusic in the second half: 3 dB down\nDeliver as 48 kHz / 24-bit"));
            memo->resize(640, 360);
            shot(memo, QDir(dir).filePath(QStringLiteral("dlg-memo-%1.png").arg(tag)));
            memo->close();
        }
        const QString file = QDir(dir).filePath(QStringLiteral("extras.tapecut"));
        QString err;
        CHECK(w.project()->save(file, &err) && !w.project()->isModified());
        Project probe;
        std::vector<Project::FileSource> files;
        CHECK(probe.load(file, &files, &err) && probe.memo() == w.project()->memo() && !probe.memo().isEmpty());
        CHECK(readPreset(effectPresets(), PresetPlace::Project, &probe, name("対談の部屋", "Talk room")) == chainParamsToJson(p));
        CHECK(removePreset(effectPresets(), PresetPlace::Project, w.project(), name("対談の部屋", "Talk room")) && w.project()->presets(QStringLiteral("effects")).isEmpty());
        w.project()->setMemo(QString());
    }
    // New effects are saved with the project and in presets
    {
        ChainParams p = w.project()->params();
        p.deOn = p.drOn = true;
        p.deFreqHz = 7000;
        p.drThresholdDb = -90;
        p.deListen = true;
        const QJsonObject o = chainParamsToJson(p);
        const ChainParams back = chainParamsFromJson(o);
        CHECK(back.deOn && back.drOn && back.deFreqHz == 7000 && back.drThresholdDb == -90);
        CHECK(!back.deListen); // LISTEN is only for setting up
    }
    // Normalize (average): the selection becomes -20 LUFS, one undo step
    {
        v->setSelection(48000 * 2, 48000 * 8);
        const auto keep = w.project()->clips();
        CHECK(w.normalizeAverageTo(true, -20.0, false));
        const RangeLevels lv = measureRange(*w.project()->plan(), w.project()->params(), 48000, 48000 * 2, 48000 * 8);
        CHECK(std::abs(lv.lufs + 20.0) < 0.1);
        w.project()->undoStack()->undo();
        CHECK(w.project()->clips() == keep);
        CHECK(w.normalizeAverageTo(false, -30.0, true)); // RMS, with the limiter
        CHECK(w.project()->params().limOn);
        w.project()->undoStack()->undo();
        CHECK(w.project()->clips() == keep && !w.project()->params().limOn);
    }
    // Momentary peaks: the four clicks and three knocks of the test tone go; undo, save and load
    {
        v->setSelection(0, 0);
        const auto topOf = [&](double from, double to) {
            const int64_t a = int64_t(from * 48000), b = int64_t(to * 48000);
            std::vector<float> L(size_t(b - a)), R(L.size());
            w.project()->plan()->render(a, int(b - a), L.data(), R.data());
            float t = 0;
            for (float x : L) t = std::max(t, std::abs(x));
            return t;
        };
        auto clicks = findClicks(*w.project()->plan(), 48000, 0, w.project()->length());
        const auto hits = findHits(*w.project()->plan(), 48000, 0, w.project()->length(), clicks);
        clicks.insert(clicks.end(), hits.begin(), hits.end());
        std::stable_sort(clicks.begin(), clicks.end(), [](const Click& x, const Click& y) { return x.at < y.at; });
        for (const Click& c : clicks)
            std::printf("  %s %.3f s ch%d score %.1f\n", c.kind == Click::Kind::Hit ? "hit" : "click", double(c.at) / 48000, c.patch.channel, c.scoreDb);
        const float topBefore = topOf(20.9, 21.1); // 23.0 s in the file, after a 2 s cut
        CHECK(topBefore > 0.8f);
        {
            QSettings().remove(QStringLiteral("declick"));
            DeclickDialog d(clicks, 48000, &w);
            CHECK(d.placeCount() == 7 && d.marks().size() == 7);
            v->setClickMarks(d.marks());
            CHECK(v->clickMarkCount() == 7);
            d.show();
            shot(&d, QDir(dir).filePath(QStringLiteral("dlg-declick-%1.png").arg(tag)));
            const double start = v->viewStart(), fpp = v->framesPerPixel();
            v->setView(21.0 * 48000 - 1500, 3000.0 / v->width());
            shot(v, QDir(dir).filePath(QStringLiteral("click-before-%1.png").arg(tag)));
            v->setClickMarks({});
            CHECK(w.declickWith({5, true, false, 5.0}) == 4);
            w.project()->undoStack()->undo();
            CHECK(w.declickWith() == 7);
            shot(v, QDir(dir).filePath(QStringLiteral("click-after-%1.png").arg(tag)));
            v->setView(7.0 * 48000, 0.2 * 48000 / v->width());
            shot(v, QDir(dir).filePath(QStringLiteral("hit-after-%1.png").arg(tag)));
            w.project()->undoStack()->undo();
            shot(v, QDir(dir).filePath(QStringLiteral("hit-before-%1.png").arg(tag)));
            w.project()->undoStack()->redo();
            v->setView(start, fpp);
        }
        CHECK(topOf(20.9, 21.1) < 0.65f);
        CHECK(w.declickWith() == 0); // nothing left
        const QString proj = QDir(dir).filePath(QStringLiteral("clicks.tapecut"));
        QString err;
        CHECK(w.project()->save(proj, &err));
        {
            Project probe;
            std::vector<Project::FileSource> files;
            CHECK(probe.load(proj, &files, &err));
            probe.replaceSources(w.project()->sources());
            std::vector<float> L1(48000), R1(48000), L2(48000), R2(48000);
            probe.plan()->render(48000 * 205 / 10, 48000, L1.data(), R1.data());
            w.project()->plan()->render(48000 * 205 / 10, 48000, L2.data(), R2.data());
            CHECK(L1 == L2 && R1 == R2 && !probe.repairsDropped());
        }
        w.project()->undoStack()->undo();
        CHECK(topOf(20.9, 21.1) == topBefore);
        CHECK(!w.project()->repairs());
    }
    // The progress window: looks, order, cancelling
    {
        ProgressDialog d(QStringLiteral("Reading a-very-long-file-name-of-a-recording-made-at-the-city-hall-2026-12-23-part-01.wav…"), &w);
        for (int v : {0, 30, 450, 1000}) {
            ProgressDialog one(QStringLiteral("Reading tone48c.wav…"), &w);
            one.show();
            const int width = one.width();
            one.setValue(v);
            CHECK(one.percent() == v / 10 && one.width() == width);
            shot(&one, QDir(dir).filePath(QStringLiteral("progress%1-%2.png").arg(v).arg(tag)));
        }
        d.show();
        d.setValue(1000);
        shot(&d, QDir(dir).filePath(QStringLiteral("progress-long-%1.png").arg(tag)));
        for (bool longText : {false, true}) {
            QMessageBox box(QMessageBox::Question, QStringLiteral("Tapecut"),
                            longText ? MainWindow::tr("Exported %1 (%2) in %3 s — %4 × real time. Highest peak %5 dBFS.").arg(QStringLiteral("a-long-file-name.wav, a-long-file-name.mp3"), QStringLiteral("0:38.000"), QStringLiteral("1.2"), QStringLiteral("30"), QStringLiteral("-1.0"))
                                     : MainWindow::tr("Save the changes to the project?"),
                            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, &w);
            box.show();
            shot(&box, QDir(dir).filePath(QStringLiteral("box%1-%2.png").arg(int(longText)).arg(tag)));
        }
        d.setValue(500);
        CHECK(d.percent() == 100); // never back
        d.close();
        std::atomic<int> pr{0};
        std::atomic<bool> stop{false};
        int seen = 0;
        QTimer look;
        QObject::connect(&look, &QTimer::timeout, &w, [&]() {
            for (auto* p : w.findChildren<ProgressDialog*>())
                if (p != &d && p->isVisible())
                    seen = std::max(seen, p->percent());
        });
        look.start(10);
        { // Work is told at the bottom of the window; when it is over the text goes
            auto* label = w.findChild<BusyLabel*>();
            const auto pass = [](int ms) {
                QElapsedTimer e;
                e.start();
                while (e.elapsed() < ms)
                    QApplication::processEvents(QEventLoop::AllEvents, 10);
            };
            pass(1000);
            CHECK(label && label->text().isEmpty());
            Busy::set(QStringLiteral("test"), QStringLiteral("ノイズを調べています…"), 420);
            pass(400);
            CHECK(label->text() == QStringLiteral("ノイズを調べています…") && label->percent() == 42);
            shot(&w, QDir(dir).filePath(QStringLiteral("busy-%1.png").arg(tag)));
            Busy::clear(QStringLiteral("test"));
            pass(1000);
            CHECK(label->text().isEmpty());
        }
        CHECK(ui::runWithProgress(&w, QStringLiteral("x"), pr, stop, [&]() {
            for (int i = 0; i <= 1000; i += 100) {
                pr = i;
                std::this_thread::sleep_for(std::chrono::milliseconds(70));
            }
        }));
        CHECK(seen == 100);
        QTimer::singleShot(600, &w, [&]() {
            for (auto* p : w.findChildren<ProgressDialog*>())
                if (p != &d)
                    p->reject();
        });
        pr = 0;
        CHECK(!ui::runWithProgress(&w, QStringLiteral("x"), pr, stop, [&]() {
            for (int i = 0; i < 100 && !stop; ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }));
        CHECK(stop);
    }
    // Time shift: part of the program, markers with it, listening before it is done, and back
    {
        const ClipList before = w.project()->clips();
        const MarkerList marks = w.project()->markers();
        const int64_t len = w.project()->length(), a = 10 * 48000, b = 20 * 48000;
        w.project()->applyMarkers(QStringLiteral("m"), {{5 * 48000, QStringLiteral("a")}, {15 * 48000, QStringLiteral("b")}, {25 * 48000, QStringLiteral("c")}});
        v->setSelection(a, b);
        CHECK(w.timeShiftTo(8 * 48000));
        CHECK(w.project()->length() == len - 2 * 48000);
        CHECK(v->selStart() == a && v->selEnd() == 18 * 48000);
        const MarkerList& m = w.project()->markers();
        CHECK(m.size() == 3 && m[0].at == 5 * 48000 && std::llabs(m[1].at - 14 * 48000) <= 1 && m[2].at == 23 * 48000);
        v->zoomFit();
        shot(&w, QDir(dir).filePath(QStringLiteral("shifted-%1.png").arg(tag)));
        {
            const OriginalProgram o = originalProgram(w.project()->clips(), w.project()->sources());
            TimeShiftRange r;
            r.original = o.clips;
            r.from = o.fromNow(a);
            r.to = o.fromNow(18 * 48000);
            r.length = 8 * 48000;
            r.rest = w.project()->length() - r.length;
            r.whole = false;
            r.sources = w.project()->sources();
            r.params = w.project()->paramsPtr();
            TimeShiftDialog d(r, &w);
            CHECK(r.to - r.from == 10 * 48000 && std::abs(d.speed() - 125.0) < 1e-9); // opens with the speed it has
            d.setSpeed(90.0);
            CHECK(d.outLength() == 533333);
            auto* length = d.findChildren<QDoubleSpinBox*>().at(1);
            length->setValue(length->valueFromText(QStringLiteral("0:11.5")));
            CHECK(d.outLength() == 552000);
            d.setSpeed(90.0);
            d.show();
            shot(&d, QDir(dir).filePath(QStringLiteral("dlg-timeshift-%1.png").arg(tag)));
            const auto wait = [&](const std::function<bool()>& done) {
                QElapsedTimer t;
                t.start();
                while (!done() && t.elapsed() < 6000)
                    QApplication::processEvents(QEventLoop::AllEvents, 20);
                return done();
            };
            const int64_t at = r.from + 2 * 48000;
            d.play(at);
            CHECK(wait([&]() { return d.position() > at + 9600; }));
            d.setSpeed(150.0); // goes on from there at the new speed
            const int64_t here = d.position();
            CHECK(here < r.to - 48000 && wait([&]() { return d.position() > here + 24000; }));
            d.setVoice(false); // the other way of making it
            const int64_t music = d.position();
            CHECK(d.isPlaying() && wait([&]() { return d.position() > music + 9600; }));
            d.setVoice(true);
            d.setCompare(true);
            const int64_t there = d.position();
            CHECK(d.isPlaying() && wait([&]() { return d.position() > there + 9600; }));
            d.stop();
            CHECK(!d.isPlaying() && d.position() > at && d.position() <= r.to);
            d.reject();
        }
        CHECK(w.timeShiftTo(10 * 48000)); // the recorded length: the original
        CHECK(w.project()->clips() == before);
        for (int i = 0; i < 3; ++i)
            w.project()->undoStack()->undo();
        CHECK(w.project()->clips() == before && w.project()->markers() == marks);
        v->setSelection(0, 0);
    }
    // DC offset: saved with the project; the notch effect of older projects becomes this
    {
        const QString offsetWav = QDir(dir).filePath(QStringLiteral("offset.wav")), proj = QDir(dir).filePath(QStringLiteral("offset.tapecut"));
        QString err;
        WriteFormat f;
        f.type = FileType::Wav;
        f.sampleRate = 48000;
        f.channels = 2;
        f.sampleFormat = SampleFormat::Float32;
        auto out = createWriter(offsetWav, f, &err);
        std::vector<float> x(48000 * 2 * 4);
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = float(0.2 * std::sin(2 * M_PI * 440 * double(i / 2) / 48000) + (i % 2 ? -0.03 : 0.02));
        CHECK(out && out->write(x.data(), 48000 * 4) && out->finish());
        const auto src = loadSource(offsetWav, 48000, QDir(dir).filePath(QStringLiteral("cache")), {}, &err);
        CHECK(src != nullptr);
        const auto offsetOf = [](const Project& p, int c) {
            std::vector<float> L(48000), R(48000);
            p.plan()->render(48000, 48000, L.data(), R.data());
            double t = 0;
            for (float v : c ? R : L) t += v;
            return t / 48000;
        };
        Project p;
        const int id = p.addSource(src);
        p.replaceSources(p.sources());
        p.applyClips(QStringLiteral("test"), ClipList{Clip{id, 0, src->frames}});
        CHECK(std::abs(offsetOf(p, 0) - 0.02) < 1e-4);
        CHECK(p.save(proj, &err));
        QFile file(proj); // as 1.3.0 saved it with the notch on
        CHECK(file.open(QIODevice::ReadOnly));
        QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
        QJsonObject fx = root.value(QStringLiteral("effects")).toObject();
        fx[QStringLiteral("dcOn")] = true;
        root[QStringLiteral("effects")] = fx;
        CHECK(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(root).toJson());
        file.close();
        for (int round = 0; round < 2; ++round) { // the second time from the repairs in the file
            Project q;
            std::vector<Project::FileSource> files;
            CHECK(q.load(proj, &files, &err));
            q.replaceSources(p.sources());
            CHECK(std::abs(offsetOf(q, 0)) < 1e-5 && std::abs(offsetOf(q, 1)) < 1e-5);
            CHECK(q.save(proj, &err));
        }
    }
    // Processing menu: fades, gain, normalize and click removal, no longer under Edit
    {
        const QList<QAction*> bar = w.menuBar()->actions();
        CHECK(bar.size() == 12 && bar[10]->menu()->actions().size() == 1); // Window
        QMenu *edit = bar[1]->menu(), *proc = bar[7]->menu(); // between Channels and Effects
        int items = 0;
        for (QAction* a : proc->actions())
            if (!a->isSeparator()) {
                ++items;
                CHECK(!edit->actions().contains(a));
            }
        CHECK(items == 11);
        proc->popup(w.mapToGlobal(QPoint(120, 40)));
        shot(proc, QDir(dir).filePath(QStringLiteral("menu-processing-%1.png").arg(tag)));
        proc->close();
        edit->popup(w.mapToGlobal(QPoint(60, 40)));
        shot(edit, QDir(dir).filePath(QStringLiteral("menu-edit-%1.png").arg(tag)));
        edit->close();
    }
    // Level of L and R: saved with the project
    {
        ChainParams p;
        p.trimLDb = -1.5;
        p.trimRDb = 2;
        p.panL = -20;
        p.panR = 35;
        const ChainParams back = chainParamsFromJson(chainParamsToJson(p));
        CHECK(back.trimLDb == -1.5 && back.trimRDb == 2 && back.panL == -20 && back.panR == 35);
    }
    // Shortcuts: each key has one meaning, and the menus' letters stay free
    {
        QMap<QString, QString> used;
        for (QAction* a : w.actions())
            for (const QKeySequence& k : a->shortcuts()) {
                const QString key = k.toString();
                if (used.contains(key)) {
                    ++g_fail;
                    std::printf("FAIL shortcut %s: %s / %s\n", qPrintable(key), qPrintable(used[key]), qPrintable(a->text()));
                }
                used[key] = a->text();
            }
        for (const char* k : {"Alt+F", "Alt+E", "Alt+V", "Alt+P", "Alt+C", "Alt+R", "Alt+T", "Alt+H"})
            CHECK(!used.contains(QLatin1String(k)));
        for (const char* k : {"Ctrl+K", "M", "J", "K", "L", "G", "Ctrl+M", "Shift+Del", "Ctrl+Shift+A", "X", "Up", "Down", "Ctrl+Alt+Left", "Shift+M", "=", "-", "\\"})
            CHECK(used.contains(QLatin1String(k)));
        std::printf("shortcuts: %d\n", int(used.size()));
    }
    // The key of an action, as a press of it
    const auto press = [&](const char* key) {
        for (QAction* a : w.actions())
            if (a->shortcuts().contains(QKeySequence(QLatin1String(key))))
                a->trigger();
    };
    // Keys as Windows sends them, on the keyboard layout in use: signs such as = ; ' / move between layouts
    {
        w.activateWindow();
        v->setFocus();
        QApplication::processEvents();
        const HWND hwnd = reinterpret_cast<HWND>(w.winId());
        const auto down = [&](wchar_t ch, bool ctrl, bool shift, bool alt, const char* seq) {
            const SHORT vks = VkKeyScanW(ch);
            if (vks == -1)
                return; // not on this keyboard
            const UINT vk = vks & 0xFF;
            QAction* want = nullptr;
            for (QAction* a : w.actions())
                if (a->shortcuts().contains(QKeySequence(QLatin1String(seq))))
                    want = a;
            if (!want || !want->isEnabled()) {
                ++g_fail;
                std::printf("FAIL no usable action for %s\n", seq);
                return;
            }
            int hits = 0;
            const auto link = QObject::connect(want, &QAction::triggered, &w, [&hits]() { ++hits; });
            BYTE ks[256] = {}, old[256];
            GetKeyboardState(old);
            const bool sh = shift || (vks & 0x100);
            ks[VK_CONTROL] = ks[VK_LCONTROL] = ctrl ? 0x80 : 0;
            ks[VK_SHIFT] = ks[VK_LSHIFT] = sh ? 0x80 : 0;
            ks[VK_MENU] = ks[VK_LMENU] = alt ? 0x80 : 0;
            ks[vk] = 0x80;
            SetKeyboardState(ks);
            const LPARAM lp = 1 | (LPARAM(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)) << 16) | (alt ? (1 << 29) : 0);
            SendMessageW(hwnd, alt && !ctrl ? WM_SYSKEYDOWN : WM_KEYDOWN, vk, lp);
            QApplication::processEvents();
            ks[vk] = 0;
            SetKeyboardState(ks);
            SendMessageW(hwnd, alt && !ctrl ? WM_SYSKEYUP : WM_KEYUP, vk, lp | (LPARAM(3) << 30));
            SetKeyboardState(old);
            QApplication::processEvents();
            QObject::disconnect(link);
            std::printf("key %s: %s\n", seq, hits == 1 ? "works" : "NOT RECEIVED");
            if (hits != 1)
                ++g_fail;
        };
        v->setSelection(48000 * 20, 48000 * 21);
        const int edits = w.project()->undoStack()->index();
        down(L'=', false, false, false, "=");
        down(L'-', false, false, false, "-");
        down(L'=', false, false, true, "Alt+=");
        down(L'-', false, false, true, "Alt+-");
        down(L'\\', false, false, false, "\\");
        v->setSelection(48000 * 20, 48000 * 21);
        down(L'/', true, true, false, "Ctrl+Shift+/");
        v->setSelection(48000 * 20, 48000 * 21);
        down(L';', false, false, false, ";");
        v->setSelection(48000 * 20, 48000 * 21);
        down(L'\'', false, false, false, "'");
        down(L'k', true, false, false, "Ctrl+K");
        down(L'i', false, false, true, "Alt+I");
        down(L'd', true, true, false, "Ctrl+Shift+D");
        while (w.project()->undoStack()->index() > edits)
            w.project()->undoStack()->undo();
        w.waveform()->setVerticalZoom(1.0);
        w.waveform()->zoomFit();
    }
    // X: the clip under the cursor; Ctrl+arrows: markers, cuts and selection edges
    {
        const ClipList& cl = w.project()->clips();
        v->setSelection(0, 0);
        v->setCursorFrame(100);
        press("X");
        CHECK(v->selStart() == 0 && v->selEnd() == cl.front().length);
        v->setSelection(0, 0);
        v->setCursorFrame(48000);
        const int64_t marker = w.project()->markers().front().at;
        press("Ctrl+Right");
        CHECK(v->cursor() == std::min(marker, cl.front().length));
        press("Ctrl+Left");
        CHECK(v->cursor() == 0);
        press("Down");
        CHECK(v->cursor() == cl.front().length);
        press("Up");
        CHECK(v->cursor() == 0);
    }
    v->setSelection(48000 * 20, 48000 * 26);
    v->setCursorFrame(48000 * 20);
    // Time left: from the cursor to the end
    {
        bool found = false;
        const QString left = timeText(w.project()->length() - 48000 * 20, 48000);
        for (QLabel* l : w.findChildren<QLabel*>())
            found = found || (l->text().endsWith(left) && l->property("role").toString() == QLatin1String("remain"));
        CHECK(found);
    }
    // Effects off for now: red button, the settings stay
    {
        const ChainParams keep = w.project()->params();
        press("Ctrl+B");
        CHECK(chainParamsToJson(w.project()->params()) == chainParamsToJson(keep));
        shot(w.effects(), QDir(dir).filePath(QStringLiteral("bypass-%1.png").arg(tag)));
        press("Ctrl+B");
    }
    // As narrow as the window gets: still every text whole
    {
        const QSize was = w.size();
        w.resize(800, 700);
        shot(&w, QDir(dir).filePath(QStringLiteral("narrow-%1.png").arg(tag)));
        std::printf("narrowest window: %d x %d\n", w.width(), w.height());
        CHECK(w.width() <= 1900);
        CHECK(w.meters()->isCompact()); // the meters give way in a small window ...
        w.resize(was);
        QApplication::processEvents();
        CHECK(!w.meters()->isCompact()); // ... and come back
    }
    // The tools: one row, in four places, dragged by their grip
    {
        auto* tools = w.findChild<ToolPalette*>();
        CHECK(tools != nullptr);
        QWidget* grip = tools->findChild<QWidget*>(QStringLiteral("toolGrip"));
        const auto oneRow = [&](bool upright) {
            const auto bs = tools->findChildren<QToolButton*>();
            CHECK(bs.size() == 10);
            for (QToolButton* b : bs)
                CHECK(tools->rect().contains(b->geometry()) && (upright ? b->x() == bs[0]->x() : b->y() == bs[0]->y()));
        };
        const auto place = [&](int i) {
            for (QAction* a : w.actions())
                if (a->isCheckable() && a->text() == QCoreApplication::translate("tc::MainWindow", i == 0 ? "Left of the waveform" : i == 1 ? "Above the waveform" : i == 2 ? "Below the waveform" : "Floating"))
                    a->trigger();
            QApplication::processEvents();
        };
        const auto drag = [&](const QPoint& to) {
            const QPoint from = grip->mapToGlobal(QPoint(8, 8));
            const auto send = [&](QEvent::Type ty, const QPoint& g, Qt::MouseButtons held) {
                QMouseEvent e(ty, grip->mapFromGlobal(g), g, ty == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, held, Qt::NoModifier);
                QApplication::sendEvent(grip, &e);
            };
            send(QEvent::MouseButtonPress, from, Qt::LeftButton);
            send(QEvent::MouseMove, (from + to) / 2, Qt::LeftButton);
            send(QEvent::MouseMove, to, Qt::LeftButton);
            QApplication::processEvents();
            send(QEvent::MouseButtonRelease, to, Qt::NoButton);
            QApplication::processEvents();
        };
        const auto wavePoint = [&](double x, double y) { return w.findChild<WaveformView*>()->mapToGlobal(QPoint(int(w.findChild<WaveformView*>()->width() * x), int(w.findChild<WaveformView*>()->height() * y))); };
        const QSize was = w.size();
        for (int i = 0; i < 4; ++i) {
            place(i);
            oneRow(i == 0 || i == 3);
            CHECK(tools->isVisible() && tools->isWindow() == (i == 3) && AppSettings::toolPlace() == i);
            shot(&w, QDir(dir).filePath(QStringLiteral("place%1-%2.png").arg(i).arg(tag)));
            w.resize(800, 700);
            QApplication::processEvents();
            std::printf("tools at place %d: smallest window %d x %d\n", i, w.width(), w.height());
            w.resize(was);
            QApplication::processEvents();
        }
        shot(tools, QDir(dir).filePath(QStringLiteral("palette-%1.png").arg(tag)));
        drag(w.findChild<WaveformView*>()->parentWidget()->parentWidget()->mapToGlobal(QPoint(300, 10)));
        CHECK(!tools->isWindow() && AppSettings::toolPlace() == 1);
        oneRow(false);
        drag(wavePoint(0.5, 0.5));
        CHECK(tools->isWindow() && AppSettings::toolPlace() == 3);
        oneRow(false); // out as it was
        for (QAction* a : w.actions())
            if (a->text() == QCoreApplication::translate("tc::MainWindow", "Turn the floating tools"))
                a->trigger();
        QApplication::processEvents();
        CHECK(tools->isWindow());
        oneRow(true);
        tools->findChildren<QToolButton*>()[4]->click(); // the tools work from there
        CHECK(w.findChild<WaveformView*>()->tool() == WaveformView::Tool::Razor);
        tools->findChildren<QToolButton*>()[1]->click();
        drag(wavePoint(0.5, 1.0) + QPoint(0, 20));
        CHECK(!tools->isWindow() && AppSettings::toolPlace() == 2);
        drag(w.effects()->mapToGlobal(QPoint(5, 60)));
        CHECK(!tools->isWindow() && AppSettings::toolPlace() == 0);
        oneRow(true);
    }
    shot(&w, QDir(dir).filePath(QStringLiteral("main-%1.png").arg(tag)));
    // Media explorer on the work folder
    {
        // A folder of recordings (generated tones), shown under a plain path
        const QString rec = QDir(dir).filePath(QStringLiteral("rec"));
        QDir().mkpath(rec);
        const bool ja = lang == QLatin1String("ja");
        const QStringList names = ja ? QStringList{QString::fromUtf8("インタビュー_01.wav"), QString::fromUtf8("インタビュー_02.wav"),
                                                   QString::fromUtf8("会場の音.wav"), QString::fromUtf8("ジングル.wav")}
                                     : QStringList{QStringLiteral("interview_01.wav"), QStringLiteral("interview_02.wav"),
                                                   QStringLiteral("room tone.wav"), QStringLiteral("jingle.wav")};
        const int rates[] = {48000, 48000, 48000, 44100};
        const int secs[] = {95, 62, 30, 8};
        QDir(rec).mkpath(ja ? QString::fromUtf8("素材") : QStringLiteral("extras"));
        for (int i = 0; i < 4; ++i)
            if (!QFileInfo::exists(QDir(rec).filePath(names[i])))
                CHECK(makeTone(QDir(rec).filePath(names[i]), rates[i], secs[i]).isEmpty());
        w.side()->showMedia();
        w.side()->media()->setFolder(rec);
        for (QLineEdit* e : w.side()->findChildren<QLineEdit*>())
            if (e->text() == QDir::toNativeSeparators(rec))
                e->setText(ja ? QString::fromUtf8("D:\\録音\\2026-12 インタビュー") : QStringLiteral("D:\\Recordings\\2026-12 interviews"));
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 1200)
            QApplication::processEvents(QEventLoop::AllEvents, 30);
        shot(w.side(), QDir(dir).filePath(QStringLiteral("media-%1.png").arg(tag)));
        w.side()->showMarkers();
        QApplication::processEvents();
        shot(w.side(), QDir(dir).filePath(QStringLiteral("markers-%1.png").arg(tag)));
    }
    // Effects with their meters moving (gain reduction values as if playing)
    {
        ChainParams p = w.project()->params();
        p.gateOn = p.compOn = p.limOn = p.eqOn = true;
        p.deOn = p.drOn = true;
        p.trimLDb = -1.5;
        p.trimRDb = 0.5;
        p.eq[2].on = true;
        p.eq[2].gainDb = 4;
        w.project()->applyParams(QStringLiteral("test"), p);
        w.pauseMeterUpdates(true);
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 900) {
            w.effects()->setGainReduction(12, 6, 3, true, 5, true);
            QApplication::processEvents(QEventLoop::AllEvents, 30);
        }
        CHECK(w.effects()->tabCount() == 7);
        for (int tab = 0; tab < w.effects()->tabCount(); ++tab) {
            w.effects()->showTab(tab);
            if (tab == 3) { // the spectrum, as while playing
                SpectrumTap tap;
                std::vector<float> l(1024), r(1024);
                for (int k = 0; k < 40; ++k) {
                    w.project()->playPlan()->render(48000 * 4 + k * 1024, 1024, l.data(), r.data());
                    tap.write(l.data(), r.data(), 1024, 2);
                    QThread::msleep(15);
                    w.effects()->showSpectrum(&tap);
                }
                CHECK(w.effects()->spectrumTop(0) > -60 && w.effects()->spectrumTop(1) > -60);
            }
            shot(w.effects(), QDir(dir).filePath(QStringLiteral("fx%1-%2.png").arg(tab).arg(tag)));
            for (QScrollArea* a : w.effects()->findChildren<QScrollArea*>()) // shown whole, without scrolling
                if (a->isVisible() && a->verticalScrollBar()->maximum() > 0) {
                    ++g_fail;
                    std::printf("FAIL effect tab %d is cut by %d\n", tab, a->verticalScrollBar()->maximum());
                }
        }
        // 1CH: the pans rest in the centre; the 2CH settings come back
        {
            ChainParams m = w.project()->params();
            m.outChannels = 1;
            m.panL = -60;
            w.project()->applyParams(QStringLiteral("test"), m);
            w.effects()->showTab(0);
            shot(w.effects(), QDir(dir).filePath(QStringLiteral("fx0-1ch-%1.png").arg(tag)));
            CHECK(w.project()->params().panL == -60);
            w.project()->undoStack()->undo();
        }
        w.pauseMeterUpdates(false);
        w.effects()->setGainReduction(0, 0, 0, false);
        w.project()->undoStack()->undo();
        CHECK(!w.project()->params().compOn);
    }
    // Vertical zoom: steps, fit, back to 1
    {
        v->zoomVerticalStep(4); // +12 dB
        CHECK(std::abs(v->verticalZoom() - std::pow(10.0, 12.0 / 20.0)) < 0.01);
        QApplication::processEvents();
        shot(&w, QDir(dir).filePath(QStringLiteral("vzoom-%1.png").arg(tag)));
        v->fitVertical();
        CHECK(v->verticalZoom() > 1.0);
        v->setVerticalZoom(1.0);
        CHECK(v->verticalZoom() == 1.0);
    }
    // Blocks and groups, in a window of its own
    {
        const bool ja = lang == QLatin1String("ja");
        const auto name = [&](const char* j, const char* e) { return ja ? QString::fromUtf8(j) : QString::fromLatin1(e); };
        MainWindow b;
        b.resize(1860, 940);
        b.show();
        QStringList paths;
        const int secs[] = {12, 6, 9};
        const QStringList names{name("オープニング.wav", "Opening.wav"), name("ジングル.wav", "Jingle.wav"), name("対談.wav", "Talk.wav")};
        for (int i = 0; i < 3; ++i) {
            paths << QDir(dir).filePath(names[i]);
            CHECK(makeTone(paths.back(), 48000, secs[i]).isEmpty());
        }
        CHECK(b.importFiles({paths[0], paths[2]}, false));
        Project* p = b.project();
        const auto spans = [&]() { return blockSpans(p->clips()); };
        const auto key = [&](const char* k) {
            for (QAction* a : b.actions())
                if (a->shortcuts().contains(QKeySequence(QLatin1String(k))))
                    a->trigger();
            QApplication::processEvents();
        };
        const auto named = [&](int i) { return p->blocks().find(spans()[size_t(i)].id)->name; };
        CHECK(spans().size() == 2 && named(1) == QFileInfo(paths[2]).completeBaseName());
        // Split, and another file into the middle by copy and paste
        b.waveform()->setSelection(0, 0);
        b.waveform()->setCursorFrame(48000 * 5);
        key("Ctrl+K");
        CHECK(spans().size() == 3 && spans()[1].from == 48000 * 5);
        b.waveform()->setCursorFrame(0); // at the start or end: after everything
        CHECK(b.importFiles({paths[1]}, false));
        CHECK(spans().size() == 4);
        // Dragged by its name to the first place
        WaveformView* bv = b.waveform();
        bv->zoomFit();
        const auto mouse = [&](QEvent::Type t, int x, Qt::MouseButtons buttons, Qt::KeyboardModifiers m = Qt::NoModifier) {
            const QPointF pos(x, 34);
            QMouseEvent e(t, pos, bv->mapToGlobal(pos), t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons, m);
            QApplication::sendEvent(bv, &e);
        };
        const auto click = [&](int i, Qt::KeyboardModifiers m = Qt::NoModifier) {
            const auto s = spans()[size_t(i)];
            const int x = bv->xOf(double(s.from + s.to) / 2);
            mouse(QEvent::MouseButtonPress, x, Qt::LeftButton, m);
            mouse(QEvent::MouseButtonRelease, x, Qt::NoButton, m);
        };
        click(3);
        CHECK(b.chosenBlocks() == std::vector<int>{spans()[3].id} && bv->selStart() == spans()[3].from && bv->selEnd() == p->length());
        const int jingle = spans()[3].id;
        mouse(QEvent::MouseButtonPress, bv->xOf(double(spans()[3].from + 48000)), Qt::LeftButton);
        mouse(QEvent::MouseMove, bv->xOf(double(spans()[3].from)) - 40, Qt::LeftButton);
        mouse(QEvent::MouseMove, bv->xOf(double(spans()[1].from)) + 5, Qt::LeftButton, Qt::ControlModifier);
        mouse(QEvent::MouseButtonRelease, bv->xOf(double(spans()[1].from)) + 5, Qt::NoButton, Qt::ControlModifier);
        CHECK(spans()[1].id == jingle && spans().size() == 4 && p->length() == 48000 * 27);
        // Freely in time: over the block after it (crossfade), and past the end (a gap)
        {
            const ClipList was = p->clips();
            const auto spansWere = spans();
            const auto drag = [&](int i, double seconds, const char* picture) {
                const auto s = spans()[size_t(i)];
                const int x = bv->xOf(double(s.from + s.to) / 2), to = x + int(std::lround(seconds * 48000 / bv->framesPerPixel()));
                mouse(QEvent::MouseButtonPress, x, Qt::LeftButton);
                mouse(QEvent::MouseMove, (x + to) / 2, Qt::LeftButton, Qt::AltModifier);
                mouse(QEvent::MouseMove, to, Qt::LeftButton, Qt::AltModifier);
                if (picture)
                    shot(&b, QDir(dir).filePath(QString::fromLatin1(picture).arg(tag)));
                mouse(QEvent::MouseButtonRelease, to, Qt::NoButton, Qt::AltModifier);
            };
            bv->setView(0, bv->framesPerPixel() * 1.3);
            drag(1, 2.0, "blocks-drag-%1.png");
            auto s = spans();
            CHECK(s.size() == 4 && s[1].id == jingle && s[2].from > spansWere[2].from && s[3].from == spansWere[3].from && p->length() == 48000 * 27);
            CHECK(blockEdge(p->clips(), jingle, false).mode == EdgeMode::Crossfade && std::llabs(blockEdge(p->clips(), jingle, false).frames - 96000) < 2000);
            int64_t ga = 0, gb = 0;
            CHECK(gapAt(p->clips(), spansWere[1].from + 100, &ga, &gb) && ga == spansWere[1].from);
            drag(3, 3.0, nullptr);
            CHECK(p->length() > 48000 * 29);
            b.side()->showBlocks();
            b.chooseBlocks({jingle});
            QApplication::processEvents();
            shot(b.side(), QDir(dir).filePath(QStringLiteral("blocks-gap-side-%1.png").arg(tag)));
            shot(&b, QDir(dir).filePath(QStringLiteral("blocks-gap-%1.png").arg(tag)));
            // The gap chosen by its band, and closed
            mouse(QEvent::MouseButtonPress, bv->xOf(double(ga + gb) / 2), Qt::LeftButton);
            mouse(QEvent::MouseButtonRelease, bv->xOf(double(ga + gb) / 2), Qt::NoButton);
            CHECK(bv->selStart() == ga && bv->selEnd() == gb);
            const int64_t long1 = p->length();
            key("Delete");
            CHECK(std::llabs(long1 - p->length() - (gb - ga)) < 4800 && !gapAt(p->clips(), ga, &ga, &gb));
            while (!(p->clips() == was) && p->undoStack()->canUndo())
                p->undoStack()->undo();
            CHECK(p->clips() == was);
            // With the selection tool the waveform itself is dragged; with the range tool a range is chosen
            key("V");
            const QPointF in(bv->xOf(double(spans()[3].from) + 48000 * 3), 200), out(in.x() + 60, 200);
            const auto body = [&](QEvent::Type t, QPointF pos, Qt::MouseButtons buttons) {
                QMouseEvent e(t, pos, bv->mapToGlobal(pos), t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons, Qt::NoModifier);
                QApplication::sendEvent(bv, &e);
            };
            for (int pass = 0; pass < 2; ++pass) {
                body(QEvent::MouseButtonPress, in, Qt::LeftButton);
                body(QEvent::MouseMove, out, Qt::LeftButton);
                body(QEvent::MouseButtonRelease, out, Qt::NoButton);
                CHECK((p->clips() == was) == (pass == 1));
                if (pass == 0)
                    p->undoStack()->undo();
                key("T");
            }
            bv->zoomFit();
            // The other tools, by mouse alone
            const auto at = [&](int64_t t) { return QPointF(bv->xOf(double(t)), 200); };
            const auto pull = [&](QPointF from, QPointF to) {
                body(QEvent::MouseButtonPress, from, Qt::LeftButton);
                body(QEvent::MouseMove, (from + to) / 2, Qt::LeftButton);
                body(QEvent::MouseMove, to, Qt::LeftButton);
                body(QEvent::MouseButtonRelease, to, Qt::NoButton);
            };
            const auto undone = [&]() {
                p->undoStack()->undo();
                return p->clips() == was;
            };
            const int64_t mid = (spansWere[3].from + spansWere[3].to) / 2;
            key("C");
            CHECK(bv->tool() == WaveformView::Tool::Razor);
            body(QEvent::MouseMove, at(mid), Qt::NoButton);
            shot(&b, QDir(dir).filePath(QStringLiteral("tools-%1.png").arg(tag)));
            pull(at(mid), at(mid));
            CHECK(spans().size() == 5 && undone());
            key("E");
            pull(at(mid / 2 + spansWere[2].from / 2 - 48000), at(mid / 2 + spansWere[2].from / 2 - 48000));
            CHECK(spans().size() == 3 && undone());
            key("P");
            pull(at(mid), at(mid) + QPointF(0, -60));
            CHECK(std::abs(blockGain(p->clips(), spansWere[3].id) - 6.0) < 0.2 && undone());
            key("V");
            pull(at(p->length()) + QPointF(-3, 0), at(p->length() - 96000));
            CHECK(std::llabs(p->length() - 48000 * 25) < 6000 && spans()[3].from == spansWere[3].from); // shorter, not moved
            CHECK(undone());
            { // The same with the Range tool, where the program starts: ends, a cut inside a block, a crossfade
                key("T");
                pull(at(p->length()) + QPointF(-3, 0), at(p->length() - 96000));
                CHECK(std::llabs(p->length() - 48000 * 25) < 6000);
                const int64_t shorter = p->length();
                body(QEvent::MouseMove, at(shorter) + QPointF(-3, 0), Qt::NoButton);
                CHECK(bv->cursorShapeNow() == Qt::SplitHCursor);
                shot(&b, QDir(dir).filePath(QStringLiteral("ends-%1.png").arg(tag)));
                body(QEvent::MouseButtonPress, at(shorter) + QPointF(-3, 0), Qt::LeftButton);
                body(QEvent::MouseMove, at(shorter - 48000), Qt::LeftButton);
                body(QEvent::MouseMove, at(shorter + 24000), Qt::LeftButton);
                shot(&b, QDir(dir).filePath(QStringLiteral("ends-drag-%1.png").arg(tag)));
                body(QEvent::MouseMove, at(shorter + 480000), Qt::LeftButton);
                body(QEvent::MouseButtonRelease, at(shorter + 480000), Qt::NoButton);
                CHECK(p->clips() == was); // out again, no further than the recording
                while (p->clips() != was || p->undoStack()->index() > 0) {
                    if (p->clips() == was)
                        break;
                    p->undoStack()->undo();
                }
                // A range deleted in the middle: pulled out at the cut
                const int64_t whole = p->length();
                bv->setSelection(mid - 24000, mid + 24000);
                key("Delete");
                CHECK(p->length() == whole - 48000);
                pull(at(mid - 24000) + QPointF(-3, 0), at(mid + 24000) + QPointF(-3, 0));
                CHECK(p->length() == whole);
                bool same = p->clips().size() == was.size();
                for (size_t i = 0; same && i < was.size(); ++i)
                    same = p->clips()[i].source == was[i].source && p->clips()[i].srcStart == was[i].srcStart && p->clips()[i].length == was[i].length;
                CHECK(same);
                p->undoStack()->undo();
                p->undoStack()->undo();
                CHECK(p->clips() == was);
                // After the end: the cursor and a range go there; what is put in comes there, with empty space before it
                {
                    bv->setView(double(whole) - 48000 * 10, 48.0 * 16);
                    const auto click = [&](int64_t t) { pull(at(t) + QPointF(0, -20), at(t) + QPointF(0, -20)); };
                    click(whole + 48000 * 3);
                    CHECK(std::llabs(bv->cursor() - (whole + 48000 * 3)) < 2000 && !bv->hasRange());
                    pull(at(whole + 48000 * 2), at(whole + 48000 * 4));
                    CHECK(bv->hasRange() && !bv->hasSelection() && std::llabs(bv->selEnd() - bv->selStart() - 96000) < 4000);
                    shot(&b, QDir(dir).filePath(QStringLiteral("after-end-%1.png").arg(tag)));
                    CHECK(p->clips() == was);
                    // Copy 3 s, paste into that range of 2 s: one second stays out
                    bv->setSelection(48000, 48000 * 4);
                    key("Ctrl+C");
                    bv->setSelection(whole + 48000 * 2, whole + 48000 * 4);
                    bv->setCursorFrame(whole + 48000 * 2);
                    key("Ctrl+V");
                    CHECK(p->length() == whole + 48000 * 4 && p->blocks().find(spans().back().id)->cut);
                    CHECK(blockAt(p->clips(), whole + 48000) == 0);
                    shot(&b, QDir(dir).filePath(QStringLiteral("fit-plus-%1.png").arg(tag)));
                    CHECK(undone());
                    // At the cursor: split there, nothing is lost
                    bv->setSelection(0, 0);
                    bv->setCursorFrame(spansWere[2].from + 48000);
                    key("Ctrl+V");
                    CHECK(p->length() == whole + 48000 * 3 && spans().size() == was.size() + 2 && bv->cursor() == spansWere[2].from + 48000 * 4 && !bv->hasRange());
                    shot(&b, QDir(dir).filePath(QStringLiteral("split-in-%1.png").arg(tag)));
                    CHECK(undone());
                    // From the media list: Space then plays the timeline, it does not listen to the file in the list
                    {
                        const bool asks = AppSettings::confirmSameFormat();
                        AppSettings::setConfirmSameFormat(false);
                        auto* media = b.findChild<MediaPanel*>();
                        auto* list = media->findChild<QTreeWidget*>();
                        b.findChild<SidePanel*>()->showMedia();
                        bv->setSelection(0, 0);
                        bv->setCursorFrame(spansWere[2].from + 48000);
                        media->setFolder(dir);
                        QElapsedTimer reading;
                        reading.start();
                        QTreeWidgetItem* file = nullptr;
                        while (!file && reading.elapsed() < 3000) {
                            QApplication::processEvents(QEventLoop::AllEvents, 20);
                            for (int i = 0; i < list->topLevelItemCount(); ++i)
                                if (QFileInfo(list->topLevelItem(i)->data(0, Qt::UserRole).toString()) == QFileInfo(paths[1]))
                                    file = list->topLevelItem(i);
                        }
                        CHECK(file != nullptr);
                        list->setCurrentItem(file);
                        list->setFocus();
                        CHECK(b.focusWidget() == list);
                        emit media->importRequested({paths[1]});
                        QApplication::processEvents();
                        CHECK(p->length() > whole);
                        CHECK(b.focusWidget() == bv);
                        QKeyEvent space(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
                        QApplication::sendEvent(b.focusWidget(), &space);
                        QElapsedTimer e;
                        e.start();
                        bool listened = false;
                        while (e.elapsed() < 500) {
                            QApplication::processEvents(QEventLoop::AllEvents, 20);
                            listened = listened || media->isPreviewing();
                        }
                        CHECK(!listened);
                        media->stopPreview();
                        // Played right after putting in more than the window shows: the playhead is seen, and it moves
                        b.player()->stop();
                        bv->setView(double(bv->cursor()) - 48000, 16.0);
                        key("Ctrl+V");
                        key("Space");
                        const int64_t from = b.player()->position();
                        e.restart();
                        while (e.elapsed() < 500)
                            QApplication::processEvents(QEventLoop::AllEvents, 20);
                        const int64_t now = b.player()->position();
                        CHECK(b.player()->isPlaying() && now > from + 4800 && bv->xOf(double(now)) >= 0 && bv->xOf(double(now)) < bv->width());
                        key("Space");
                        CHECK(!b.player()->isPlaying());
                        p->undoStack()->undo();
                        AppSettings::setConfirmSameFormat(asks);
                        CHECK(undone());
                    }
                    // Into a longer range: the length stays, the rest is empty
                    bv->setSelection(spansWere[3].from + 24000, spansWere[3].from + 24000 + 48000 * 5);
                    bv->setCursorFrame(spansWere[3].from + 24000);
                    key("Ctrl+V");
                    CHECK(p->length() == whole && blockAt(p->clips(), spansWere[3].from + 24000 + 48000 * 4) == 0);
                    shot(&b, QDir(dir).filePath(QStringLiteral("fit-gap-%1.png").arg(tag)));
                    CHECK(undone());
                    bv->setSelection(0, 0);
                    bv->setCursorFrame(0);
                    bv->zoomFit();
                }
                // Laid over the next one: click the crossfade
                ClipList c = p->clips();
                moveBlocks(c, {spansWere[3].id}, -96000, 480);
                p->applyBlocks(QStringLiteral("x"), c, p->blocks());
                int join = 0;
                for (const BlockSpan& s : blockSpans(p->clips()))
                    join = s.id == spansWere[3].id ? s.first : join;
                const int64_t over = p->clips()[size_t(join)].xfade, len = p->length();
                CHECK(over > 48000);
                const QPointF x = at(clipStart(p->clips(), join) + over / 4);
                pull(x, x);
                auto* menu = b.findChild<QMenu*>(QStringLiteral("crossfadeMenu"));
                CHECK(menu && menu->actions().size() >= 10);
                if (menu) {
                    shot(menu, QDir(dir).filePath(QStringLiteral("crossfade-menu-%1.png").arg(tag)));
                    menu->actions()[4 + 1 + int(FadeShape::SCurve)]->trigger();
                    CHECK(p->clips()[size_t(join)].xShape == int(FadeShape::SCurve) && p->clips()[size_t(join)].xfade == over);
                    shot(&b, QDir(dir).filePath(QStringLiteral("crossfade-%1.png").arg(tag)));
                    delete menu;
                }
                QMenu again;
                b.fillCrossfadeMenu(&again, join);
                again.actions()[2]->trigger(); // off
                CHECK(p->clips()[size_t(join)].xfade == 0 && p->length() == len);
                while (p->clips() != was)
                    p->undoStack()->undo();
                key("V");
            }
            pull(at(spansWere[3].from) + QPointF(3, 0), at(spansWere[3].from + 96000));
            CHECK(p->length() == 48000 * 27 && spans()[3].from > spansWere[3].from + 90000);
            {
                // The gap that came of it: played from the cursor, and each side with its own fade
                int64_t gf = 0, gt = 0;
                CHECK(gapAt(p->clips(), spansWere[3].from + 48000, &gf, &gt));
                key("T");
                const int gx = bv->xOf(double(gf + gt) / 2);
                mouse(QEvent::MouseButtonPress, gx, Qt::LeftButton);
                mouse(QEvent::MouseButtonRelease, gx, Qt::NoButton);
                CHECK(bv->selStart() == gf && bv->selEnd() == gt && bv->cursor() > gf);
                b.side()->showBlocks();
                key("Alt+O");
                CHECK(bv->selStart() == gf && blockEdge(p->clips(), spansWere[2].id, false).mode == EdgeMode::Fade && blockEdge(p->clips(), spansWere[2].id, false).frames == 48000);
                key("Alt+I");
                CHECK(blockEdge(p->clips(), spansWere[3].id, true).mode == EdgeMode::Fade && blockEdge(p->clips(), spansWere[2].id, false).mode == EdgeMode::Fade);
                QApplication::processEvents();
                shot(b.side(), QDir(dir).filePath(QStringLiteral("gap-side-%1.png").arg(tag)));
                shot(&b, QDir(dir).filePath(QStringLiteral("gap-fades-%1.png").arg(tag)));
                const ChainParams keep = p->params();
                ChainParams quiet = keep;
                quiet.masterGainDb = -60;
                p->applyParams(QStringLiteral("quiet"), quiet);
                Player* pl = b.player();
                const auto run = [&](int ms) {
                    QElapsedTimer t;
                    t.start();
                    while (t.elapsed() < ms)
                        QApplication::processEvents(QEventLoop::AllEvents, 20);
                };
                QAction* back = nullptr;
                for (QAction* a : b.actions())
                    if (a->shortcut() == QKeySequence(QStringLiteral("Shift+X")))
                        back = a;
                CHECK(back != nullptr);
                const bool stopWas = back->isChecked();
                // A block is selected, then the cursor is put into the gap on the ruler
                b.chooseBlocks({spansWere[3].id});
                const QPointF tick(gx, 10);
                for (QEvent::Type ty : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                    QMouseEvent e(ty, tick, bv->mapToGlobal(tick), Qt::LeftButton, ty == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                    QApplication::sendEvent(bv, &e);
                }
                const int64_t there = bv->cursor();
                CHECK(there > gf && there < gt && bv->selStart() > there);
                back->setChecked(true);
                key("Space");
                if (pl->isPlaying()) {
                    run(400);
                    const int64_t now = pl->position();
                    CHECK(now > there + 4800 && now < there + 38400);
                    key("Space");
                    CHECK(!pl->isPlaying() && bv->cursor() == there); // back to where it began
                    back->trigger(); // stays where it stops
                    CHECK(!back->isChecked());
                    key("Space");
                    run(400);
                    key("Space");
                    const int64_t stopped = bv->cursor();
                    CHECK(!pl->isPlaying() && stopped > there + 4800 && stopped < there + 38400);
                    key("Space");
                    run(300);
                    CHECK(pl->position() > stopped);
                    key("Space");
                    // Scrubbing over a block: heard while the hand moves, quiet when it rests
                    key("S");
                    const QPointF from = at(spansWere[0].from + 48000 * 2);
                    body(QEvent::MouseButtonPress, from, Qt::LeftButton);
                    CHECK(pl->isScrubbing());
                    float loudest = 0;
                    for (int i = 1; i <= 20; ++i) {
                        body(QEvent::MouseMove, from + QPointF(i * 2, 0), Qt::LeftButton);
                        run(20);
                        const MeterSnapshot m = pl->analyzer()->take();
                        loudest = std::max(loudest, m.peak[0]);
                    }
                    std::printf("scrub: %g, cursor %lld from %lld\n", loudest, (long long)bv->cursor(), (long long)spansWere[0].from);
                    CHECK(loudest > 1e-5f && bv->cursor() > spansWere[0].from + 48000 * 2);
                    run(500);
                    pl->analyzer()->take();
                    run(100);
                    CHECK(pl->analyzer()->take().peak[0] < loudest / 100);
                    body(QEvent::MouseButtonRelease, from + QPointF(40, 0), Qt::NoButton);
                    CHECK(!pl->isPlaying());
                } else {
                    std::printf("stop modes and scrubbing not tested: no playback\n");
                }
                back->setChecked(!stopWas);
                back->trigger();
                while (!(p->clips() == was && p->params().masterGainDb == keep.masterGainDb) && p->undoStack()->canUndo())
                    p->undoStack()->undo();
                CHECK(p->clips() == was);
            }
            key("Z");
            const double fpp = bv->framesPerPixel();
            pull(at(48000 * 4), at(48000 * 8));
            CHECK(bv->framesPerPixel() < fpp / 2);
            key("H");
            const double left = bv->viewStart();
            pull(QPointF(300, 200), QPointF(200, 200));
            CHECK(bv->viewStart() > left);
            key("T");
            bv->zoomFit();
        }
        // Crossfade of whole files: shorter, and back
        b.chooseBlocks({jingle});
        const int64_t len = p->length();
        ClipList c = p->clips();
        setBlockEdge(c, jingle, true, {EdgeMode::Crossfade, 48000}, FadeShape::EqualPower, p->sources());
        setBlockEdge(c, jingle, false, {EdgeMode::Crossfade, 48000}, FadeShape::EqualPower, p->sources());
        p->applyBlocks(QStringLiteral("x"), c, p->blocks());
        CHECK(p->length() < len);
        const int64_t crossed = p->length();
        // Groups by command: two, then joined
        click(0);
        click(1, Qt::ControlModifier);
        CHECK(b.chosenBlocks().size() == 2);
        key("Ctrl+G");
        click(2);
        click(3, Qt::ShiftModifier);
        key("Ctrl+G");
        CHECK(blockUnits(p->clips(), p->blocks()).size() == 2);
        b.side()->showBlocks();
        QApplication::processEvents();
        shot(b.side(), QDir(dir).filePath(QStringLiteral("blocks-%1.png").arg(tag)));
        shot(&b, QDir(dir).filePath(QStringLiteral("blocks-main-%1.png").arg(tag)));
        // Saved and opened
        const QString file = QDir(dir).filePath(QStringLiteral("blocks.tapecut"));
        QString err;
        CHECK(p->save(file, &err));
        const ClipList clips = p->clips();
        const auto units = blockUnits(clips, p->blocks());
        {
            ExportDialog d(&b, *p, units, {});
            hideUserName(&d);
            d.show();
            shot(&d, QDir(dir).filePath(QStringLiteral("dlg-units-%1.png").arg(tag)));
            CHECK(d.unitTargets().size() == 2);
        }
        // Each group as a file, both ways
        for (bool fine : {false, true}) {
            std::vector<MainWindow::UnitFiles> files;
            for (size_t i = 0; i < units.size(); ++i) {
                WriteFormat f;
                f.sampleFormat = SampleFormat::Int16;
                f.sampleRate = fine ? 44100 : 48000;
                files.push_back({units[i], {{QDir(dir).filePath(QStringLiteral("unit%1.wav").arg(i)), f}}});
            }
            QString report;
            CHECK(b.exportUnits(files, &report, fine));
            for (size_t i = 0; i < units.size(); ++i) {
                auto r = openAudio(files[i].targets[0].path, &err);
                CHECK(r && std::llabs(r->info().frames * 480 - units[i].length * (fine ? 441 : 480)) < 960);
            }
        }
        click(1);
        click(2, Qt::ControlModifier);
        key("Ctrl+G");
        CHECK(blockUnits(p->clips(), p->blocks()).size() == 1);
        { // A click on one block of a group: all of them, with Alt only itself
            click(1);
            CHECK(b.chosenBlocks().size() == 4);
            click(1, Qt::AltModifier);
            CHECK(b.chosenBlocks().size() == 1);
            click(1);
        }
        key("Ctrl+Shift+G");
        const size_t unitsNow = blockUnits(p->clips(), p->blocks()).size();
        CHECK(unitsNow == 4);
        // Bounced: the same sound from a file, the settings start afresh
        {
            const int step = p->undoStack()->index();
            const auto now = spans();
            const auto sound = [&]() {
                return p->program() ? renderRange(p->program(), 48000, 0, p->length(), 48000, nullptr) : renderRange(*p->plan(), p->paramsPtr(), 48000, 0, p->length(), 48000, nullptr);
            };
            const auto differs = [](const std::vector<float>& x, const std::vector<float>& y) {
                float most = x.size() == y.size() ? 0.f : 9.f;
                for (size_t i = 0; i < std::min(x.size(), y.size()); ++i)
                    most = std::max(most, std::abs(x[i] - y[i]));
                return most;
            };
            ChainParams fx, whole = p->params();
            fx.masterGainDb = -4;
            p->applyParamsAt({Project::FxTarget::Block, now[1].id}, QStringLiteral("x"), fx, -1);
            fx.masterGainDb = -9;
            p->applyParamsAt({Project::FxTarget::Block, now[2].id}, QStringLiteral("x"), fx, -1);
            { // several blocks chosen: only what is changed goes to the others
                ChainParams more = p->paramsAt({Project::FxTarget::Block, now[1].id});
                more.eqOn = true;
                p->applyParamsAt({Project::FxTarget::Block, now[1].id}, QStringLiteral("x"), more, -1, {now[1].id, now[2].id});
                CHECK(p->blocks().find(now[2].id)->fx->eqOn && p->blocks().find(now[2].id)->fx->masterGainDb == -9 && p->blocks().find(now[1].id)->fx->masterGainDb == -4);
            }
            whole.masterGainDb = -3;
            p->applyParams(QStringLiteral("x"), whole);
            AutoLane line{autoParam(&ChainParams::masterGainDb), 0, true, {{now[1].from, -3, AutoCurve::Line, 0}, {now[2].to, -12, AutoCurve::Line, 0}}};
            p->applyLane({Project::FxTarget::Deck, 0}, QStringLiteral("x"), line);
            const auto before = sound();
            const int ready = p->undoStack()->index();
            CHECK(b.bounceBlocks({now[1].id, now[2].id}, false));
            CHECK(spans().size() == 3 && spans()[1].from == now[1].from && spans()[1].to == now[2].to && p->length() == int64_t(before.size() / 2));
            const Block* made = p->blocks().find(spans()[1].id);
            CHECK(made && !made->fx && p->lane({Project::FxTarget::Deck, 0}, line.param) && b.chosenBlocks() == std::vector<int>{made->id});
            const float same = differs(before, sound());
            const QString bounced = p->source(p->clips()[size_t(spans()[1].first)].source)->path;
            CHECK(QFileInfo::exists(bounced) && bounced.contains(QStringLiteral("_bounce")));
            while (p->undoStack()->index() > ready)
                p->undoStack()->undo();
            CHECK(differs(before, sound()) == 0);
            // All blocks with the settings of the deck: those are at rest afterwards
            CHECK(b.bounceBlocks({now[0].id, now[1].id, now[2].id, now[3].id}, true));
            CHECK(spans().size() == 1 && p->params().masterGainDb == 0 && !p->lane({Project::FxTarget::Deck, 0}, line.param) && !p->program());
            const float all = differs(before, sound());
            std::printf("bounce: differs by %.6f, with the deck %.6f\n", same, all);
            CHECK(same < 2e-4f && all < 2e-4f);
            while (p->undoStack()->index() > step)
                p->undoStack()->undo();
            for (const bool deck : {false, true}) {
                BounceDialog d(&b, 3, deck ? QStringLiteral("デッキ A") : QString(), true, true);
                d.setWithDeck(deck);
                hideUserName(&d);
                d.show();
                checkTexts(&d, QStringLiteral("bounce"));
                shot(&d, QDir(dir).filePath(QStringLiteral("dlg-bounce%1-%2.png").arg(deck ? 1 : 0).arg(tag)));
            }
        }
        // A time shift of everything keeps the blocks, and the way back
        bv->setSelection(0, 0);
        const auto was = spans();
        CHECK(b.timeShiftTo(crossed * 5 / 4));
        CHECK(spans().size() == 4 && spans()[2].id == was[2].id && std::llabs(spans()[2].from - was[2].from * 5 / 4) < 480);
        CHECK(b.timeShiftTo(crossed));
        CHECK(spans().size() == 4 && std::llabs(spans()[2].from - was[2].from) < 480);
        b.chooseBlocks({jingle});
        ClipList none = p->clips();
        CHECK(b.openProject(file));
        CHECK(p->clips() == clips && blockUnits(clips, p->blocks()).size() == 2 && p->blocks().find(jingle)->name == QFileInfo(paths[1]).completeBaseName());
        // An old recording made new: listening, the file, and in its place
        {
            const int64_t a = 48000 * 2, z = 48000 * 9, whole = p->length();
            const auto blocksWere = spans();
            RestoreRange r;
            CHECK(b.analyseRestore(a, z, &r));
            r.path = QDir(dir).filePath(QStringLiteral("restored.wav"));
            QFile::remove(r.path);
            {
                RestoreRange shown = r; // no private folder in the pictures
                shown.path = QStringLiteral("D:/Audio/") + name("昭和の録音_高解像度.wav", "Old tape_hires.wav");
                shown.analysis.bandwidth = 6200;
                shown.analysis.noiseDb = -47;
                shown.analysis.hum = {50.0, 150.0};
                shown.analysis.clicks = 23;
                RestoreDialog d(shown, &b);
                d.setStrength(1);
                d.show();
                shot(&d, QDir(dir).filePath(QStringLiteral("dlg-restore-%1.png").arg(tag)));
                CHECK(d.options() == restorePreset(1));
                const RestoreOptions mine{30, 70, 20, false, true};
                CHECK(writePreset(restorePresets(), PresetPlace::Project, p, QStringLiteral("SP"), restoreOptionsToJson(mine), nullptr));
                CHECK(d.presets()->load(QStringLiteral("SP"), PresetPlace::Project) && d.options() == mine);
                CHECK(removePreset(restorePresets(), PresetPlace::Project, p, QStringLiteral("SP")));
                d.setOptions(restorePreset(1)); // a strength leaves clicks and hum as they are
                d.setStrength(2);
                CHECK(d.options() == restorePreset(2) && d.format().sampleRate >= 48000);
                const auto wait = [&](const std::function<bool()>& done) {
                    QElapsedTimer t;
                    t.start();
                    while (!done() && t.elapsed() < 6000)
                        QApplication::processEvents(QEventLoop::AllEvents, 20);
                    return done();
                };
                d.play(a + 48000);
                CHECK(wait([&]() { return d.position() > a + 48000 + 9600; }));
                d.setCompare(true);
                const int64_t there = d.position();
                CHECK(d.isPlaying() && wait([&]() { return d.position() > there + 9600; }));
                d.setCompare(false);
                d.setStrength(0); // goes on from there
                CHECK(d.isPlaying() && wait([&]() { return d.position() > there + 24000; }));
                d.stop();
                CHECK(!d.isPlaying());
            }
            WriteFormat f;
            f.sampleRate = 96000;
            f.channels = r.channels;
            const int undoAt = p->undoStack()->index();
            CHECK(b.restoreTo(r, restorePreset(1), r.path, f, true));
            CHECK(p->length() == whole && p->undoStack()->index() == undoAt + 1 && spans().size() == blocksWere.size());
            auto in = openAudio(r.path, &err);
            CHECK(in && in->info().sampleRate == 96000 && std::llabs(in->info().frames - 2 * (z - a + 960)) < 4);
            p->undoStack()->undo();
            CHECK(p->clips() == clips);
        }
        p->undoStack()->setClean();
    }
    // Every help page exists in both languages
    for (const char* lang : {"en", "ja"})
        for (const char* t : {"meters", "declick", "timeshift", "restore", "editing", "tools", "decks", "join", "markers", "blocks", "media", "presets", "channels", "noise", "gate", "eq", "deesser", "comp", "limiter", "export", "start"}) {
            QFile f(QStringLiteral(":/help/%1/%2.html").arg(QLatin1String(lang), QLatin1String(t)));
            CHECK(f.open(QIODevice::ReadOnly) && f.size() > 200);
        }
    showHelp(&w, QStringLiteral("comp"));
    QApplication::processEvents();
    for (QWidget* top : QApplication::topLevelWidgets())
        if (top->isVisible() && top->windowTitle().contains(helpTitle(QStringLiteral("comp")))) {
            shot(top, QDir(dir).filePath(QStringLiteral("help-%1.png").arg(tag)));
            top->close();
        }
    // Meters: digital and VU with a signal at the reference level
    {
        MeterSnapshot m;
        m.channels = 2;
        m.peak[0] = 0.5f;
        m.peak[1] = 0.9f;
        m.vu[0] = 0.126f; // -18 dBFS: 0 VU
        m.vu[1] = 0.07f;
        m.correlation = 0.6f;
        m.momentaryLufs = -17.2;
        m.shortTermLufs = -18.4;
        m.integratedLufs = -18.9;
        for (int i = 0; i < 400; ++i) {
            const double a = i * 0.05;
            m.scope.push_back(float(0.3 * std::sin(a)));
            m.scope.push_back(float(0.25 * std::sin(a + 0.5)));
        }
        w.pauseMeterUpdates(true);
        for (int ch = 2; ch >= 1; --ch) {
            w.meters()->setChannels(ch);
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < 700) {
                w.meters()->feed(m);
                QApplication::processEvents(QEventLoop::AllEvents, 30);
            }
            shot(w.meters(), QDir(dir).filePath(QStringLiteral("meter%1ch-%2.png").arg(ch).arg(tag)));
            if (ch == 2)
                shot(&w, QDir(dir).filePath(QStringLiteral("main-meters-%1.png").arg(tag)));
        }
        // Narrow meters: no needles, VU bars at both sides of the digital meter
        auto* split = w.findChild<QSplitter*>(QStringLiteral("meterSplit"));
        CHECK(split);
        const QList<int> wide = split->sizes();
        CHECK(!w.meters()->isCompact());
        for (int ch : {1, 2}) {
            w.meters()->setChannels(ch);
            split->setSizes({wide[0] + wide[1] - 100, 100}); // as narrow as it gets
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < 500) {
                w.meters()->feed(m);
                QApplication::processEvents(QEventLoop::AllEvents, 30);
            }
            CHECK(w.meters()->isCompact());
            for (QWidget* n : w.meters()->findChildren<QWidget*>())
                CHECK(!dynamic_cast<NeedleMeter*>(n) || !n->isVisible());
            shot(w.meters(), QDir(dir).filePath(QStringLiteral("meter-narrow%1ch-%2.png").arg(ch).arg(tag)));
        }
        // The side panel folds with its own button and comes back with the other
        const auto click = [&](const QString& text) {
            for (QToolButton* b : w.findChildren<QToolButton*>())
                if (b->objectName() == text && b->isVisible()) {
                    b->click();
                    QApplication::processEvents();
                    return true;
                }
            return false;
        };
        auto* sidePanel = w.findChild<SidePanel*>();
        const int before2 = v->width();
        CHECK(click(QStringLiteral("panelFold")) && sidePanel->isFolded() && v->width() > before2 + 200);
        shot(&w, QDir(dir).filePath(QStringLiteral("folded-%1.png").arg(tag)));
        CHECK(click(QStringLiteral("panelOpen")) && !sidePanel->isFolded() && v->width() == before2);
        split->setSizes(wide);
        QApplication::processEvents();
        CHECK(!w.meters()->isCompact());
        w.pauseMeterUpdates(false);
        w.meters()->setChannels(w.project()->channels());
        w.meters()->idle();
    }

    // Dialogs
    {
        // The note shown when the first file makes the project (as in the app)
        NewProjectDialog d(&w, 48000, SampleFormat::Int24, 2,
                           QCoreApplication::translate("tc::MainWindow", "A project is made for “%1” (%2). The format follows the file; change it if needed.")
                               .arg(QStringLiteral("interview.wav"), formatSummary(48000, SampleFormat::Int24, 2)));
        d.show();
        shot(&d, QDir(dir).filePath(QStringLiteral("dlg-new-%1.png").arg(tag)));
    }
    {
        QString err;
        auto r = openAudio(wav, &err);
        AudioInfo i = r->info();
        AudioInfo mp3 = i;
        mp3.type = FileType::Mp3;
        mp3.sampleRate = 44100;
        mp3.mp3Kbps = 192;
        std::vector<ImportFile> files = {{wav, i}, {QStringLiteral("C:/music/song.mp3"), mp3}};
        ImportCheckDialog d(&w, files, 48000, SampleFormat::Int16, 1, false, true, true, ImportCheckDialog::Place::Range);
        CHECK(d.place() == ImportCheckDialog::Place::Range);
        d.show();
        shot(&d, QDir(dir).filePath(QStringLiteral("dlg-import-%1.png").arg(tag)));
    }
    {
        ExportDialog d(&w, *w.project(), true, QStringLiteral("tone48_edit"));
        hideUserName(&d);
        d.show();
        shot(&d, QDir(dir).filePath(QStringLiteral("dlg-export-%1.png").arg(tag)));
    }
    {
        ExportDialog d(&w, *w.project(), true, QStringLiteral("tone48_edit"), true);
        CHECK(d.targets().size() == 2 && d.targets()[0].path.endsWith(QStringLiteral("tone48_edit_L.wav")) && d.targets()[1].only == 1);
        hideUserName(&d);
        d.show();
        shot(&d, QDir(dir).filePath(QStringLiteral("dlg-split-%1.png").arg(tag)));
    }
    {
        SettingsDialog d(&w);
        hideUserName(&d);
        d.show();
        shot(&d, QDir(dir).filePath(QStringLiteral("dlg-settings-%1.png").arg(tag)));
    }
    {
        QSettings().remove(QStringLiteral("normalize"));
        NormalizeDialog d(-27.4, -29.8, -2.0, false, -1.0, &w); // a quiet recording with a knock
        d.show();
        QApplication::processEvents();
        shot(&d, QDir(dir).filePath(QStringLiteral("dlg-normalize-%1.png").arg(tag)));
        CHECK(std::abs(d.gainDb() - 11.4) < 1e-6 && d.turnOnLimiter());
    }

    // Export WAV + MP3 at once
    std::vector<ExportTarget> targets;
    WriteFormat wf;
    wf.type = FileType::Wav;
    wf.sampleRate = 48000;
    wf.channels = 2;
    wf.sampleFormat = SampleFormat::Int16;
    targets.push_back({QDir(dir).filePath(QStringLiteral("out-%1.wav").arg(tag)), wf});
    WriteFormat mf = wf;
    mf.type = FileType::Mp3;
    mf.mp3Kbps = 192;
    targets.push_back({QDir(dir).filePath(QStringLiteral("out-%1.mp3").arg(tag)), mf});
    QString report;
    CHECK(w.exportTo(targets, false, &report));
    std::printf("%s\n", qPrintable(report));
    {
        QString err;
        auto r = openAudio(targets[0].path, &err);
        CHECK(r && r->info().frames == w.project()->length());
    }

    // Playback through the default device: the quiet start, at -60 dB, stops by itself at 0.8 s.
    {
        ChainParams p = w.project()->params();
        const ChainParams keep = p;
        p.masterGainDb = -60;
        w.project()->applyParams(QStringLiteral("test"), p);
        Player* pl = w.player();
        pl->setPlan(w.project()->plan());
        pl->setParams(w.project()->paramsPtr());
        QString perr;
        const bool ok = pl->play(48000, 0, -1, -1, 48000 * 8 / 10, &perr);
        if (!ok) {
            std::printf("playback not tested: %s\n", qPrintable(perr));
        } else {
            QElapsedTimer t;
            t.start();
            int64_t mid = 0;
            while (pl->isPlaying() && t.elapsed() < 3000) {
                QApplication::processEvents(QEventLoop::AllEvents, 20);
                if (t.elapsed() > 400 && mid == 0)
                    mid = pl->position();
            }
            std::printf("playback: position at 0.4 s = %lld, stopped after %lld ms\n", (long long)mid, (long long)t.elapsed());
            CHECK(!pl->isPlaying());
            CHECK(mid > 48000 / 10 && mid < 48000 * 8 / 10);
            CHECK(t.elapsed() > 700 && t.elapsed() < 1500);
        }
        w.project()->undoStack()->undo();
        CHECK(w.project()->params().masterGainDb == keep.masterGainDb);
    }

    // Shuttle: twice as fast forward, then backward, very quiet
    {
        ChainParams p = w.project()->params();
        const ChainParams keep = p;
        p.masterGainDb = -60;
        w.project()->applyParams(QStringLiteral("test"), p);
        Player* pl = w.player();
        pl->setPlan(w.project()->plan());
        pl->setParams(w.project()->paramsPtr());
        for (const int speed : {2, 20, -1, -4, -16}) {
            QString perr;
            const int64_t from = 48000 * 10;
            if (!pl->play(48000, from, -1, -1, -1, &perr, speed))
                break;
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < 500)
                QApplication::processEvents(QEventLoop::AllEvents, 20);
            const double moved = double(pl->position() - from) / 48000.0;
            pl->stop();
            std::printf("shuttle x%d: moved %.2f s in 0.5 s\n", speed, moved);
            CHECK(moved / speed > 0.3 && moved / speed < 0.65);
        }
        // The keys: each press the next speed, the other key turns round, K stops there
        {
            WaveformView* v = w.findChild<WaveformView*>();
            const auto tap = [&](const char* k) {
                for (QAction* a : w.actions())
                    if (a->shortcut() == QKeySequence(QLatin1String(k)))
                        a->trigger();
                QApplication::processEvents();
            };
            v->setSelection(0, 0);
            v->setCursorFrame(48000 * 20);
            tap("Space");
            if (pl->isPlaying()) {
                CHECK(v->speedTag().isEmpty());
                for (const int speed : {2, 4, 8, 10, 12, 16, 18, 20, 20}) {
                    v->setCursorFrame(48000 * 20);
                    tap("L");
                    CHECK(v->speedTag().contains(QStringLiteral(" %1").arg(speed)));
                }
                tap("J");
                CHECK(pl->isPlaying() && v->speedTag().contains(QStringLiteral(" 1")));
                tap("J");
                tap("J");
                CHECK(v->speedTag().contains(QStringLiteral(" 4")));
                shot(&w, QDir(dir).filePath(QStringLiteral("speed-%1.png").arg(tag)));
                tap("K");
                CHECK(!pl->isPlaying() && v->speedTag().isEmpty());
                // Drawn along the ruler while it plays: the program does not wait, the sound goes on from there
                const auto pass = [](int ms) {
                    QElapsedTimer e;
                    e.start();
                    while (e.elapsed() < ms)
                        QApplication::processEvents(QEventLoop::AllEvents, 10);
                };
                v->zoomFit();
                v->zoomBy(4, 0);
                v->setCursorFrame(48000);
                tap("Space");
                pass(200);
                int x = 60;
                while (v->markerAt(x) >= 0)
                    ++x;
                const auto ruler = [&](QEvent::Type type) {
                    QMouseEvent e(type, QPoint(x, 6), v->mapToGlobal(QPoint(x, 6)), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
                    QApplication::sendEvent(v, &e);
                };
                ruler(QEvent::MouseButtonPress);
                qint64 slowest = 0;
                bool there = true;
                for (int i = 0; i < 60; ++i) {
                    x += 5;
                    QElapsedTimer e;
                    e.start();
                    ruler(QEvent::MouseMove);
                    slowest = std::max(slowest, e.elapsed());
                    there = there && pl->isPlaying() && pl->position() == v->cursor();
                    pass(6);
                }
                ruler(QEvent::MouseButtonRelease);
                std::printf("ruler while playing: slowest move %lld ms\n", (long long)slowest);
                CHECK(there && slowest < 60);
                const int64_t left = v->cursor();
                pass(700);
                CHECK(pl->isPlaying() && pl->position() > left + 4800 && pl->position() < left + 48000 * 3 / 2);
                // Looking somewhere else while it plays: the view stays there; back at the playhead it follows again
                const double away = v->viewStart() + 2.0 * double(v->visibleFrames());
                v->setView(away, v->framesPerPixel());
                pass(300);
                CHECK(v->looksAway() && std::abs(v->viewStart() - away) < 1);
                v->setView(double(pl->position()) - 48000 * 0.8, 48000.0 / v->width()); // near the right end of the view
                CHECK(!v->looksAway());
                const double before = v->viewStart();
                pass(1200);
                CHECK(v->viewStart() > before + 1);
                // The end of the ruler does not start it from the beginning
                pl->seek(w.project()->length() - 4800, -1, -1, -1);
                pass(900);
                CHECK(!pl->isPlaying());
                v->zoomFit();
            }
        }
        // Backward to the start: ends by itself
        QString perr;
        if (pl->play(48000, 48000 / 2, -1, -1, -1, &perr, -2)) {
            QElapsedTimer t;
            t.start();
            while (pl->isPlaying() && t.elapsed() < 2500)
                QApplication::processEvents(QEventLoop::AllEvents, 20);
            CHECK(!pl->isPlaying());
        }
        w.project()->applyParams(QStringLiteral("test"), keep);
    }

    // Save and reopen
    const QString proj = QDir(dir).filePath(QStringLiteral("test-%1.tapecut").arg(tag));
    QString err;
    CHECK(w.project()->save(proj, &err));
    const auto clips = w.project()->clips();
    CHECK(w.openProject(proj));
    CHECK(w.project()->clips() == clips);
    CHECK(!w.project()->isModified());

    // Two decks, block effects, the master and further sequences
    {
        Project* p = w.project();
        const auto tap = [&](const char* k) {
            for (QAction* a : w.actions())
                if (a->shortcut() == QKeySequence(QLatin1String(k)))
                    a->trigger();
            QApplication::processEvents();
        };
        const auto views = w.findChildren<WaveformView*>();
        CHECK(views.size() == 3); // the third is the master
        WaveformView *up = nullptr, *low = nullptr;
        for (WaveformView* view : views)
            if (view->deck() < 2)
                (view->deck() == 0 ? up : low) = view;
        CHECK(up->isVisible() && !low->isVisible() && w.waveform() == up);
        const QSize least = w.minimumSizeHint();
        tap("Ctrl+Alt+D");
        CHECK(p->sequence().dual && low->isVisible() && p->fxPlace().target == Project::FxTarget::Deck);
        std::printf("decks: window at least %d x %d, with two decks %d x %d\n", least.width(), least.height(), w.minimumSizeHint().width(), w.minimumSizeHint().height());
        // A block over to deck B, at the same time
        const auto spans = blockSpans(p->clips());
        CHECK(!spans.empty());
        const BlockSpan first = spans.front();
        const QString name = p->blocks().find(first.id)->name;
        const int64_t len = p->length();
        up->zoomFit();
        CHECK(std::abs(low->framesPerPixel() - up->framesPerPixel()) < 1e-6);
        const auto click = [](WaveformView* v, const QPoint& at) {
            for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                QMouseEvent e(type, at, v->mapToGlobal(at), Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(v, &e);
            }
            QApplication::processEvents();
        };
        click(up, {up->xOf(double(first.from)) + 14, 24 + 6});
        CHECK(p->fxBlock() == first.id);
        tap("Shift+D");
        CHECK(p->sequence().active == 1 && w.waveform() == low);
        const auto moved = blockSpans(p->clips());
        CHECK(moved.size() == 1 && moved.front().from == first.from && p->blocks().find(moved.front().id)->name == name);
        CHECK(p->length() == len && totalLength(p->sequence().decks[0].clips) == len);
        // The moved block is still chosen, so the effects are its own; those of the deck:
        CHECK(p->fxPlace().target == Project::FxTarget::Block);
        p->setFxPlace({Project::FxTarget::Deck, 0});
        ChainParams quiet = p->fxParams();
        quiet.masterGainDb = -7;
        p->applyFx(QStringLiteral("test"), quiet);
        CHECK(p->sequence().decks[1].params.masterGainDb == -7 && p->sequence().decks[0].params.masterGainDb != -7);
        tap("D");
        CHECK(p->sequence().active == 0 && w.waveform() == up && p->fxParams().masterGainDb != -7);
        click(low, {low->width() - 30, low->height() / 2});
        CHECK(p->sequence().active == 1 && p->fxParams().masterGainDb == -7);
        CHECK(up->cursor() == low->cursor());
        // Dragged up to deck A again, at the same time
        {
            const int x = low->xOf(double(moved.front().from)) + 14;
            const auto send = [&](QEvent::Type type, const QPoint& at) {
                QMouseEvent e(type, at, low->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(low, &e);
            };
            send(QEvent::MouseButtonPress, {x, 6});
            send(QEvent::MouseMove, {x, -20});
            send(QEvent::MouseMove, {x, -40});
            send(QEvent::MouseButtonRelease, {x, -40});
            QApplication::processEvents();
            CHECK(p->sequence().active == 0 && blockSpans(p->sequence().decks[1].clips).empty());
            CHECK(blockSpans(p->clips()).front().from == first.from);
            p->undoStack()->undo();
            CHECK(blockSpans(p->sequence().decks[1].clips).size() == 1);
        }
        // Block effects: a click on a block shows its own
        if (p->sequence().active != 1)
            tap("D");
        click(low, {low->xOf(double(moved.front().from)) + 14, 6});
        CHECK(p->fxPlace().target == Project::FxTarget::Block && p->fxParams().masterGainDb == 0);
        ChainParams own = p->fxParams();
        own.eqOn = true;
        own.masterGainDb = -3;
        p->applyFx(QStringLiteral("test"), own);
        CHECK(p->blocks().find(p->fxBlock())->fx && p->sequence().decks[1].params.masterGainDb == -7);
        checkTexts(&w, QStringLiteral("two decks"));
        shot(&w, QDir(dir).filePath(QStringLiteral("decks-%1.png").arg(tag)));
        p->setFxPlace({Project::FxTarget::Master, 0});
        CHECK(p->fxParams().masterGainDb == 0);
        // Heard: the mix, then the other number of chains while it plays
        up->setCursorFrame(48000);
        tap("Space");
        if (w.player()->isPlaying()) {
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < 300)
                QApplication::processEvents(QEventLoop::AllEvents, 20);
            p->clearBlockFx(); // one stage less
            while (t.elapsed() < 4000 && w.player()->position() <= 48000 * 13 / 10) // slow while other tests run
                QApplication::processEvents(QEventLoop::AllEvents, 20);
            CHECK(w.player()->isPlaying() && w.player()->position() > 48000 * 13 / 10);
            p->undoStack()->undo();
            CHECK(w.player()->isPlaying());
            tap("K");
        }
        // Copy to another sequence
        if (p->sequence().active != 1)
            tap("D");
        low->setSelection(moved.front().from, moved.front().to);
        tap("Ctrl+C");
        const int64_t blockLen = moved.front().to - moved.front().from;
        CHECK(p->sequences().size() == 1);
        for (QAction* a : w.actions())
            if (a->iconText().startsWith(QStringLiteral("＋")))
                a->trigger();
        QApplication::processEvents();
        CHECK(p->sequences().size() == 2 && p->currentSequence() == 1 && p->clips().empty() && !low->isVisible() && w.waveform() == up);
        tap("Ctrl+V");
        CHECK(p->length() == blockLen && blockSpans(p->clips()).size() == 1);
        CHECK(p->blocks().find(blockSpans(p->clips()).front().id)->name == name);
        CHECK(p->blocks().find(blockSpans(p->clips()).front().id)->fx);
        checkTexts(&w, QStringLiteral("second sequence"));
        shot(&w, QDir(dir).filePath(QStringLiteral("sequence-%1.png").arg(tag)));
        tap("Ctrl+PgUp");
        CHECK(p->currentSequence() == 0 && low->isVisible() && p->length() == len);
        // Export: what is heard
        const QString mix = QDir(dir).filePath(QStringLiteral("decks-%1.wav").arg(tag));
        ExportTarget target;
        target.path = mix;
        QString said; // no message box
        CHECK(w.exportTo({target}, false, &said));
        CHECK(QFileInfo(mix).size() > len * 4);
        // Saved and opened again
        const QString file = QDir(dir).filePath(QStringLiteral("decks-%1.tapecut").arg(tag));
        CHECK(p->save(file, &err));
        const Sequence was = p->sequence();
        CHECK(w.openProject(file));
        CHECK(p->sequences().size() == 2 && p->sequence().dual && p->sequence().decks[1].clips == was.decks[1].clips);
        // A test signal: the dialog, and its three places
        {
            ToneDialog d(&w, 48000, 2, AppSettings::vuReferenceDb());
            CHECK(d.tone().levelDb == AppSettings::vuReferenceDb() && d.tone().hz == 1000 && d.tone().frames == 48000 * 60 && d.tone().channels == 2);
            CHECK(d.place() == ToneDialog::Place::Cursor);
            d.show();
            checkTexts(&d, QStringLiteral("test signal"));
            shot(&d, QDir(dir).filePath(QStringLiteral("dlg-tone-%1.png").arg(tag)));
            const Sequence were = p->sequence();
            Tone t = d.tone();
            const int64_t end = blockSpans(p->clips()).empty() ? 0 : blockSpans(p->clips()).back().to;
            w.waveform()->setSelection(0, 0);
            w.waveform()->setCursorFrame(48000 * 5);
            for (const auto place : {ToneDialog::Place::Cursor, ToneDialog::Place::Start, ToneDialog::Place::End}) {
                t.kind = ToneKind(int(place));
                t.channels = place == ToneDialog::Place::Start ? 1 : 2;
                CHECK(w.insertTone(t, place));
                const int64_t at = place == ToneDialog::Place::Cursor ? 48000 * 5 : place == ToneDialog::Place::Start ? 0 : end;
                CHECK(p->blocks().find(blockAt(p->clips(), at + 100))->name == t.name() && !w.waveform()->hasRange() && w.waveform()->cursor() == at + t.frames);
                p->undoStack()->undo();
                CHECK(p->sequence().decks[1].clips == were.decks[1].clips && p->sequence().decks[0].clips == were.decks[0].clips);
                w.waveform()->setSelection(0, 0);
                w.waveform()->setCursorFrame(48000 * 5);
            }
            w.waveform()->setCursorFrame(0);
        }
        // The arrow keys are heard; the meter of the deck moves
        {
            const auto heads = w.findChildren<DeckHead*>();
            CHECK(heads.size() == 3);
            for (int64_t t = 0; t < 4; ++t) {
                tap("Right");
                QElapsedTimer e;
                e.start();
                while (e.elapsed() < 120)
                    QApplication::processEvents(QEventLoop::AllEvents, 20);
            }
            std::printf("arrow keys: deck A %.1f dB, deck B %.1f dB\n", heads[0]->shownDb(1), heads[1]->shownDb(1));
            CHECK(!w.player()->isPlaying() && std::max(heads[0]->shownDb(1), heads[1]->shownDb(1)) > -60);
            shot(&w, QDir(dir).filePath(QStringLiteral("deckmeter-%1.png").arg(tag)));
            // The FX lamps: of the deck and of the master, and while the effects are off for now
            {
                const auto lamp = [&](int k) { return heads[k]->fxLamp()->property("fx").toByteArray(); };
                const int undone = p->undoStack()->index();
                Sequence s = p->sequence();
                s.decks[0].params = s.decks[1].params = s.master = ChainParams{};
                s.decks[0].autom = s.decks[1].autom = s.masterAutom = nullptr;
                p->applySequence(QStringLiteral("x"), s);
                CHECK(lamp(0) == "none" && lamp(1) == "none" && lamp(2) == "none");
                s.decks[0].params.compOn = true;
                s.master.limOn = true;
                p->applySequence(QStringLiteral("x"), s);
                CHECK(lamp(0) == "on" && lamp(1) == "none" && lamp(2) == "on");
                tap("Ctrl+Alt+M");
                shot(&w, QDir(dir).filePath(QStringLiteral("fxlamp-%1.png").arg(tag)));
                checkTexts(&w, QStringLiteral("FX lamps"));
                tap("Ctrl+B");
                CHECK(lamp(0) == "paused" && lamp(2) == "paused");
                shot(&w, QDir(dir).filePath(QStringLiteral("fxlamp-off-%1.png").arg(tag)));
                tap("Ctrl+B");
                CHECK(lamp(0) == "on");
                // Playing: the spectrum of deck B is on the EQ tab, and goes when it stops
                s.master.masterGainDb = -24;
                s.master.volLDb = s.master.volRDb = -50;
                p->applySequence(QStringLiteral("x"), s);
                p->setFxPlace({Project::FxTarget::Deck, 0});
                w.effects()->showTab(3);
                const auto wait = [](int ms) {
                    QElapsedTimer e;
                    e.start();
                    while (e.elapsed() < ms)
                        QApplication::processEvents(QEventLoop::AllEvents, 20);
                };
                tap("Space");
                wait(1500);
                const float playing = w.effects()->spectrumTop(0);
                shot(&w, QDir(dir).filePath(QStringLiteral("spectrum-%1.png").arg(tag)));
                tap("Space");
                wait(1800);
                std::printf("spectrum while playing: %.1f dB, then %.1f dB\n", playing, w.effects()->spectrumTop(0));
                CHECK(playing > -70 && w.effects()->spectrumTop(0) < -95);
                w.effects()->showTab(0);
                tap("Ctrl+Alt+M");
                while (p->undoStack()->index() > undone)
                    p->undoStack()->undo();
            }
        }
        // Automation: points on the line over the waveform
        {
            const int undoTo = p->undoStack()->index();
            if (p->sequence().active != 1)
                tap("D");
            p->setFxPlace({Project::FxTarget::Deck, 0});
            tap("Ctrl+Alt+A");
            auto* bar = w.findChild<AutomationBar*>();
            CHECK(bar && bar->isVisible());
            const int gain = autoParam(&ChainParams::masterGainDb);
            bar->choose(gain);
            QApplication::processEvents();
            const auto place = p->fxPlace();
            const auto lane = [&]() { return p->lane(place, bar->param(), 1); };
            const auto mouse = [&](QEvent::Type type, const QPoint& at, Qt::KeyboardModifiers m = Qt::NoModifier) {
                QMouseEvent e(type, at, low->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, m);
                QApplication::sendEvent(low, &e);
            };
            const auto drag = [&](const QPoint& a, const QPoint& b, Qt::KeyboardModifiers m = Qt::NoModifier) {
                mouse(QEvent::MouseButtonPress, a, m);
                mouse(QEvent::MouseMove, (a + b) / 2, m);
                mouse(QEvent::MouseMove, b, m);
                mouse(QEvent::MouseButtonRelease, b, m);
                QApplication::processEvents();
            };
            const auto on = [&](int x) { return QPoint(x, int(std::lround(low->autoY(lane() ? laneValue(*lane(), double(low->frameAt(x))) : p->sequence().decks[1].params.masterGainDb)))); };
            const int W = low->width(), first = p->undoStack()->index();
            CHECK(!lane());
            drag(on(W / 5), on(W / 5)); // a click: a point where the knob stands
            CHECK(lane() && lane()->points.size() == 1 && lane()->points[0].value == -7 && bar->point() == 0);
            drag(on(W / 2), {W / 2, low->autoRect().top() + 4});
            std::printf("automation: %d px high, point at %.1f dB\n", low->autoRect().height(), lane()->points.back().value);
            CHECK(lane()->points.size() == 2 && lane()->points[1].value > 16 && bar->point() == 1);
            CHECK(p->undoStack()->index() == first + 2); // a point and its drag: one step
            const double before = lane()->points[1].value;
            drag(on(W * 7 / 20), on(W * 7 / 20) + QPoint(0, -30), Qt::AltModifier);
            CHECK(lane()->points.size() == 2 && lane()->points[0].curve == AutoCurve::Bend && lane()->points[0].bend < 0);
            drag(on(W * 7 / 20), on(W * 7 / 20) + QPoint(20, 12), Qt::ControlModifier); // this part of the line
            CHECK(lane()->points.size() == 2 && lane()->points[1].value < before && lane()->points[0].value < -7);
            drag(on(W * 3 / 4), {W * 3 / 4, low->autoRect().bottom() - 8});
            CHECK(lane()->points.size() == 3);
            { // The Selection tool: a frame around points; they are moved and taken away together
                const WaveformView::Tool toolWas = low->tool();
                tap("V");
                const AutoLane whole = *lane();
                const int step = p->undoStack()->index();
                const QRect area = low->autoRect();
                mouse(QEvent::MouseButtonPress, {W * 2 / 5, area.bottom() - 2});
                mouse(QEvent::MouseMove, {W * 3 / 5, area.top() + 20});
                mouse(QEvent::MouseMove, {W * 9 / 10, area.top() + 1});
                shot(&w, QDir(dir).filePath(QStringLiteral("autobox-%1.png").arg(tag)));
                mouse(QEvent::MouseButtonRelease, {W * 9 / 10, area.top() + 1});
                CHECK(low->autoChosen() == std::vector<int>({1, 2}) && *lane() == whole);
                const QPoint at = on(low->xOf(double(whole.points[2].at)));
                drag(at, at + QPoint(30, -10));
                const AutoLane moved2 = *lane();
                CHECK(moved2.points[0] == whole.points[0] && moved2.points[1].at > whole.points[1].at && moved2.points[2].value > whole.points[2].value);
                CHECK(moved2.points[1].at - whole.points[1].at == moved2.points[2].at - whole.points[2].at && low->autoChosen().size() == 2);
                drag(on(low->xOf(double(whole.points[0].at))), on(low->xOf(double(whole.points[0].at))), Qt::ControlModifier); // one more
                CHECK(low->autoChosen().size() == 3);
                drag(on(low->xOf(double(whole.points[0].at))), on(low->xOf(double(whole.points[0].at))), Qt::ControlModifier); // and less
                CHECK(low->autoChosen() == std::vector<int>({1, 2}));
                const ClipList sound = p->clips();
                tap("Delete");
                CHECK(lane()->points.size() == 1 && low->autoChosen().empty() && p->clips() == sound);
                while (p->undoStack()->index() > step)
                    p->undoStack()->undo();
                CHECK(*lane() == whole && low->autoChosen().empty());
                tap(toolWas == WaveformView::Tool::Range ? "T" : "V");
                CHECK(low->tool() == toolWas);
                p->setFxPlace({Project::FxTarget::Deck, 0});
            }
            {
                QMenu menu;
                bar->fillMenu(&menu);
                CHECK(menu.actions().size() >= 5);
            }
            // The knobs follow, and a knob sets a point
            low->setCursorFrame(lane()->points[2].at);
            for (int i = 0; i < 8; ++i) {
                QElapsedTimer e;
                e.start();
                while (e.elapsed() < 20)
                    QApplication::processEvents();
            }
            CHECK(std::abs(p->fxShown().masterGainDb - lane()->points[2].value) < 1e-9 && p->fxParams().masterGainDb == -7);
            checkTexts(&w, QStringLiteral("automation"));
            shot(&w, QDir(dir).filePath(QStringLiteral("automation-%1.png").arg(tag)));
            // Played: the level does what the line says
            const auto y = renderRange(p->program(), 48000, lane()->points[1].at - 480, lane()->points[1].at, 48000, nullptr);
            CHECK(!y.empty());
            drag(on(low->xOf(double(lane()->points[1].at))), on(low->xOf(double(lane()->points[1].at))));
            CHECK(bar->point() == 1);
            tap("Delete");
            CHECK(lane()->points.size() == 2 && bar->point() == -1);
            // Along with its block
            const auto spans = blockSpans(p->clips());
            const AutoLane was = *lane();
            w.waveform()->setSelection(0, 0);
            ClipList clips = p->clips();
            std::vector<int> covered;
            moveBlocks(clips, {spans.front().id}, 48000, 480, &covered);
            p->applyBlocks(QStringLiteral("test"), clips, p->blocks());
            CHECK(std::abs(laneValue(*lane(), double(was.points[1].at + 48000)) - was.points[1].value) < 1e-6);
            p->undoStack()->undo();
            // The master has a track of its own: it comes with its automation
            auto* track = w.findChild<WaveformView*>(QStringLiteral("masterTrack"));
            auto* fx = w.findChild<EffectsPanel*>();
            CHECK(track && !track->isVisible());
            low->zoomFit();
            const double shown = low->framesPerPixel();
            p->setFxPlace({Project::FxTarget::Master, 0});
            QApplication::processEvents();
            CHECK(track->isVisible());
            const auto wait = [&](int ms, const std::function<bool()>& done) {
                QElapsedTimer e;
                e.start();
                while (e.elapsed() < ms && !done())
                    QApplication::processEvents(QEventLoop::AllEvents, 10);
                return done();
            };
            CHECK(wait(8000, [&]() { return w.findChild<MasterSound*>()->ready(); }));
            CHECK(std::abs(low->framesPerPixel() / shown - 1) < 1e-9 && std::abs(track->framesPerPixel() / shown - 1) < 1e-9 && track->viewStart() == 0);
            // Chosen by clicking the effects: a switch is only chosen by the first click
            const auto press = [&](QWidget* on2) {
                for (QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                    const QPoint at = on2->rect().center();
                    QMouseEvent e(type, at, on2->mapToGlobal(at), Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                    QApplication::sendEvent(on2, &e);
                }
                QApplication::processEvents();
            };
            const int steps = p->undoStack()->index(), limiter = autoParam(&ChainParams::limOn);
            for (int i2 = 0; i2 < int(autoParams().size()); ++i2)
                CHECK(fx->paramWidget(i2));
            fx->showParam(limiter);
            press(fx->paramWidget(limiter));
            CHECK(bar->param() == limiter && !p->fxParams().limOn && p->undoStack()->index() == steps);
            press(fx->paramWidget(limiter));
            CHECK(p->fxParams().limOn && bar->param() == limiter);
            p->undoStack()->undo();
            const int threshold = autoParam(&ChainParams::compThresholdDb);
            fx->showParam(threshold);
            press(fx->paramWidget(threshold));
            CHECK(bar->param() == threshold && p->undoStack()->index() == steps);
            shot(&w, QDir(dir).filePath(QStringLiteral("pick-%1.png").arg(tag)));
            press(fx->paramWidget(limiter));
            const auto master = [&]() { return p->lane({Project::FxTarget::Master, 0}, bar->param()); };
            const auto onTrack = [&](QEvent::Type type, const QPoint& at) {
                QMouseEvent e(type, at, track->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(track, &e);
            };
            const QPoint off(W / 4, int(track->autoY(0)));
            onTrack(QEvent::MouseButtonPress, off);
            onTrack(QEvent::MouseMove, off - QPoint(0, 10));
            onTrack(QEvent::MouseMove, {W / 4, track->autoRect().top()});
            onTrack(QEvent::MouseButtonRelease, {W / 4, track->autoRect().top()});
            QApplication::processEvents();
            CHECK(master() && master()->points.size() == 1 && master()->points[0].value == 1 && p->fxPlace().target == Project::FxTarget::Master);
            // Nothing is cut out of a deck while the master is chosen; the time is the same everywhere
            {
                const ClipList was2 = p->clips();
                onTrack(QEvent::MouseButtonPress, {W / 2, 8});
                onTrack(QEvent::MouseMove, {W * 2 / 3, 8});
                onTrack(QEvent::MouseButtonRelease, {W * 2 / 3, 8});
                CHECK(track->hasSelection() && w.waveform()->selStart() == track->selStart() && w.waveform()->selEnd() == track->selEnd());
                tap("Delete");
                CHECK(p->clips() == was2);
                CHECK(p->fxPlace().target == Project::FxTarget::Master);
                CHECK(track->framesPerPixel() == low->framesPerPixel() && track->viewStart() == low->viewStart());
                w.waveform()->setSelection(0, 0);
            }
            checkTexts(&w, QStringLiteral("automation of the master"));
            shot(&w, QDir(dir).filePath(QStringLiteral("master-%1.png").arg(tag)));
            // Shown or hidden with its button; without automation it goes
            tap("Ctrl+Alt+M");
            CHECK(!track->isVisible());
            tap("Ctrl+Alt+M");
            CHECK(track->isVisible());
            tap("Ctrl+Alt+M");
            tap("Ctrl+Alt+A");
            CHECK(!track->isVisible());
            tap("Ctrl+Alt+A");
            CHECK(track->isVisible());
            {
                QMouseEvent e(QEvent::MouseButtonPress, QPoint(W / 2, 60), low->mapToGlobal(QPoint(W / 2, 60)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(low, &e);
                QMouseEvent e2(QEvent::MouseButtonRelease, QPoint(W / 2, 60), low->mapToGlobal(QPoint(W / 2, 60)), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(low, &e2);
                QApplication::processEvents();
                CHECK(p->fxPlace().target != Project::FxTarget::Master && !track->isVisible()); // a deck was chosen
            }
            p->setFxPlace({Project::FxTarget::Master, 0});
            // L and R linked, and not
            w.findChild<EffectsPanel*>()->showTab(0);
            auto* link = w.findChild<QToolButton*>(QStringLiteral("linkPan"));
            fx->showTab(0);
            CHECK(link && link->isChecked() && w.findChild<QToolButton*>(QStringLiteral("linkLevel"))->isChecked());
            link->click();
            CHECK(!p->fxParams().linkPan);
            ChainParams one = p->fxShown();
            one.panL = 0;
            one.trimLDb = 2;
            p->applyFx(QStringLiteral("test"), one);
            CHECK(p->fxParams().panR == 100 && p->fxParams().trimRDb == 2);
            { // The reference level moves the digital meters along: the large one and those of the decks
                auto* ref = w.findChild<QComboBox*>(QStringLiteral("meterReference"));
                const int stood = ref->currentIndex();
                QWidget* bars = nullptr;
                for (QWidget* x : w.meters()->findChildren<QWidget*>())
                    if (x->minimumHeight() == 220 && x->maximumHeight() > 5000)
                        bars = x;
                auto* head = w.findChild<DeckHead*>();
                CHECK(bars && head);
                QImage large[2], small[2];
                for (int i = 0; i < 2; ++i) {
                    ref->setCurrentIndex(ref->findData(i ? -12 : -20));
                    QApplication::processEvents();
                    large[i] = bars->grab().toImage();
                    small[i] = head->grab().toImage();
                    shot(w.meters(), QDir(dir).filePath(QStringLiteral("reference%1-%2.png").arg(i).arg(tag)));
                }
                CHECK(large[0] != large[1] && small[0] != small[1]);
                ref->setCurrentIndex(stood);
            }
            // Volume: linked at first; of the master, a deck and a block, each its own
            {
                auto* both = w.findChild<QToolButton*>(QStringLiteral("linkVolume"));
                CHECK(both && both->isChecked());
                const auto was = p->fxPlace();
                const int chosen = p->blocks().blocks.empty() ? 0 : p->blocks().blocks.front().id;
                double db = -12;
                std::vector<Project::FxPlace> places{{Project::FxTarget::Master, 0}, {Project::FxTarget::Deck, 0}};
                if (chosen)
                    places.push_back({Project::FxTarget::Block, chosen});
                for (const auto& at : places) {
                    p->setFxPlace(at);
                    ChainParams v = p->fxShown();
                    v.volRDb = db;
                    p->applyFx(QStringLiteral("test"), v);
                    CHECK(p->paramsAt(at).volLDb == db && p->paramsAt(at).volRDb == db);
                    db -= 24;
                }
                CHECK(p->paramsAt(places[0]).volLDb == -12 && p->paramsAt(places[1]).volLDb == -36);
                p->setFxPlace(places[0]);
                both->click();
                CHECK(!p->fxParams().linkVolume);
                ChainParams v = p->fxShown();
                v.volLDb = -60;
                v.volRDb = 6;
                p->applyFx(QStringLiteral("test"), v);
                CHECK(p->fxParams().volLDb == -60 && p->fxParams().volRDb == 6);
                QApplication::processEvents();
                p->setFxPlace(was);
            }
            shot(&w, QDir(dir).filePath(QStringLiteral("link-%1.png").arg(tag)));
            tap("Ctrl+Alt+A");
            CHECK(!bar->isVisible());
            p->undoStack()->setIndex(undoTo);
        }
        // Back to one deck: a warning first; Cancel changes nothing, discarding can be undone
        const auto answer = [&](bool discard, bool* seen) {
            QTimer::singleShot(200, &w, [&, discard, seen]() {
                if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                    *seen = true;
                    checkTexts(box, QStringLiteral("discard deck B"));
                    shot(box, QDir(dir).filePath(QStringLiteral("dlg-discard-%1.png").arg(tag)));
                    if (discard)
                        box->findChild<QPushButton*>(QStringLiteral("discardDeck"))->click();
                    else
                        box->reject();
                }
            });
        };
        const Sequence before1 = p->sequence();
        bool seen = false;
        answer(false, &seen);
        tap("Ctrl+Alt+D");
        CHECK(seen && p->sequence().dual && low->isVisible() && p->sequence().decks[1].clips == before1.decks[1].clips);
        seen = false;
        answer(true, &seen);
        tap("Ctrl+Alt+D");
        CHECK(seen && !p->sequence().dual && !low->isVisible() && w.waveform() == up && p->sequence().active == 0 && p->sequence().decks[1].clips.empty());
        p->undoStack()->undo();
        QApplication::processEvents();
        CHECK(p->sequence().dual && low->isVisible() && p->sequence().decks[1].clips == before1.decks[1].clips);
    }

    std::printf(g_fail ? "%d FAILED\n" : "ALL PASSED\n", g_fail);
    return g_fail ? 1 : 0;
}
