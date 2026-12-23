// SPDX-License-Identifier: GPL-3.0-only
// Screen test: tapecut_uitest <work dir> [en|ja] [dark|light]
// Makes a test WAV, imports it into the main window without dialogs, edits a little, saves pictures of the
// window and the dialogs, exports, and saves / reopens the project.

#include "app/AppSettings.h"
#include "app/Theme.h"
#include "core/AudioFile.h"
#include "dsp/Analysis.h"
#include "dsp/Declick.h"
#include "ui/Dialogs.h"
#include "ui/EffectsPanel.h"
#include "ui/MainWindow.h"
#include "ui/MeterPanel.h"
#include "ui/Hardware.h"
#include "ui/SidePanel.h"
#include "ui/WaveformView.h"

#include <QApplication>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QSettings>
#include <QTimer>
#include <QTranslator>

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

static void shot(QWidget* w, const QString& path)
{
    QApplication::processEvents();
    QApplication::processEvents();
    w->grab().save(path);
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

    std::printf("step: window\n");
    MainWindow w;
    std::printf("step: show\n");
    w.resize(1720, 940);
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
        if (a->shortcut() == QKeySequence(QStringLiteral("Ctrl+Shift+I")))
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
        QDir().mkpath(EffectsPanel::presetFolder());
        QFile f(QDir(EffectsPanel::presetFolder()).filePath(QStringLiteral("Interview.tcpreset")));
        CHECK(f.open(QIODevice::WriteOnly));
        QJsonObject root;
        root[u"app"] = QStringLiteral("Tapecut");
        root[u"effects"] = chainParamsToJson(p);
        f.write(QJsonDocument(root).toJson());
        f.close();
        CHECK(EffectsPanel::presetNames().contains(QStringLiteral("Interview")));
        CHECK(w.effects()->loadPreset(QStringLiteral("Interview")));
        CHECK(w.project()->params().compOn && w.project()->params().compRatio == 4);
        w.project()->undoStack()->undo();
        CHECK(!w.project()->params().compOn);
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
        CHECK(bar.size() == 9);
        QMenu *edit = bar[1]->menu(), *proc = bar[5]->menu(); // between Channels and Effects
        int items = 0;
        for (QAction* a : proc->actions())
            if (!a->isSeparator()) {
                ++items;
                CHECK(!edit->actions().contains(a));
            }
        CHECK(items == 9);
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
    v->setSelection(48000 * 20, 48000 * 26);
    v->setCursorFrame(48000 * 20);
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
            shot(w.effects(), QDir(dir).filePath(QStringLiteral("fx%1-%2.png").arg(tab).arg(tag)));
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
    // Every help page exists in both languages
    for (const char* lang : {"en", "ja"})
        for (const char* t : {"meters", "declick", "editing", "join", "markers", "media", "presets", "channels", "noise", "gate", "eq", "deesser", "comp", "limiter", "export", "start"}) {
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
        ImportCheckDialog d(&w, files, 48000, SampleFormat::Int16, 1, false, true);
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

    // Save and reopen
    const QString proj = QDir(dir).filePath(QStringLiteral("test-%1.tapecut").arg(tag));
    QString err;
    CHECK(w.project()->save(proj, &err));
    const auto clips = w.project()->clips();
    CHECK(w.openProject(proj));
    CHECK(w.project()->clips() == clips);
    CHECK(!w.project()->isModified());

    std::printf(g_fail ? "%d FAILED\n" : "ALL PASSED\n", g_fail);
    return g_fail ? 1 : 0;
}
