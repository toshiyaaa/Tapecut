// SPDX-License-Identifier: GPL-3.0-only
#include "Dialogs.h"

#include "../app/AppSettings.h"
#include "../app/Theme.h"
#include "../audio/Player.h"
#include "../core/Source.h"
#include "Hardware.h"
#include "version.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSpinBox>
#include <QTableWidget>
#include <QHeaderView>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QSlider>
#include <QTreeWidget>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <set>

namespace tc {

namespace {

QDialogButtonBox* buttons(QDialog* d, const QString& okText)
{
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, d);
    box->button(QDialogButtonBox::Ok)->setText(okText);
    box->button(QDialogButtonBox::Ok)->setProperty("kind", QStringLiteral("primary"));
    box->button(QDialogButtonBox::Cancel)->setText(QCoreApplication::translate("tc::Dialogs", "Cancel"));
    QObject::connect(box, &QDialogButtonBox::accepted, d, &QDialog::accept);
    QObject::connect(box, &QDialogButtonBox::rejected, d, &QDialog::reject);
    return box;
}

QString infoText(const AudioInfo& i)
{
    QString s = QStringLiteral("%1 · %2").arg(fileTypeName(i.type), rateName(i.sampleRate));
    if (i.type == FileType::Mp3)
        s += QStringLiteral(" · %1 kbps%2").arg(i.mp3Kbps).arg(i.mp3Vbr ? QStringLiteral(" VBR") : QString());
    else if (i.floatSamples)
        s += QStringLiteral(" · ") + QCoreApplication::translate("tc", "%1-bit float").arg(i.bits);
    else
        s += QStringLiteral(" · ") + QCoreApplication::translate("tc", "%1-bit").arg(i.bits);
    s += QStringLiteral(" · %1CH · %2").arg(i.channels).arg(timeText(i.frames, i.sampleRate, false));
    return s;
}

} // namespace

// ---------------------------------------------------------------- NewProjectDialog

NewProjectDialog::NewProjectDialog(QWidget* parent, int rate, SampleFormat fmt, int channels, const QString& note) : QDialog(parent)
{
    setWindowTitle(tr("New project"));
    auto* lay = new QVBoxLayout(this);
    lay->setSpacing(10);
    lay->addWidget(Theme::makeLabel(tr("Check the format of the project"), "heading", this));
    if (!note.isEmpty()) {
        auto* n = Theme::makeLabel(note, "muted", this);
        n->setWordWrap(true);
        lay->addWidget(n);
    }
    const auto group = [this, lay](const QString& title, const QStringList& items, int checked, QButtonGroup** out) {
        auto* box = new QGroupBox(title, this);
        auto* row = new QHBoxLayout(box);
        auto* g = new QButtonGroup(box);
        for (int i = 0; i < items.size(); ++i) {
            auto* b = new QRadioButton(items[i], box);
            g->addButton(b, i);
            row->addWidget(b);
            if (i == checked)
                b->setChecked(true);
        }
        row->addStretch();
        lay->addWidget(box);
        *out = g;
        connect(g, &QButtonGroup::idClicked, this, &NewProjectDialog::updateSummary);
    };
    int ri = 1;
    for (int i = 0; i < 4; ++i)
        if (kProjectRates[i] == rate)
            ri = i;
    group(tr("Sample rate"), {QStringLiteral("44.1 kHz"), QStringLiteral("48 kHz"), QStringLiteral("96 kHz"), QStringLiteral("192 kHz")}, ri, &m_rate);
    group(tr("Bit depth (for export)"), {sampleFormatName(SampleFormat::Int16), sampleFormatName(SampleFormat::Int24),
                                         sampleFormatName(SampleFormat::Int32), sampleFormatName(SampleFormat::Float32)}, int(fmt), &m_format);
    group(tr("Channels"), {tr("2CH (stereo)"), tr("1CH (mono)")}, channels == 1 ? 1 : 0, &m_channels);
    auto* hint = Theme::makeLabel(tr("Editing is done in 32-bit float. The bit depth is what files are exported with (it can be changed when exporting). "
                                     "The sample rate cannot be changed later; files with another rate are converted when imported."), "note", this);
    hint->setWordWrap(true);
    lay->addWidget(hint);
    m_summary = Theme::makeLabel(QString(), "format", this);
    lay->addWidget(m_summary, 0, Qt::AlignLeft);
    lay->addWidget(buttons(this, tr("Create")));
    updateSummary();
    setMinimumWidth(520);
}

int NewProjectDialog::rate() const { return kProjectRates[std::clamp(m_rate->checkedId(), 0, 3)]; }
SampleFormat NewProjectDialog::sampleFormat() const { return SampleFormat(std::clamp(m_format->checkedId(), 0, 3)); }
int NewProjectDialog::channels() const { return m_channels->checkedId() == 1 ? 1 : 2; }
void NewProjectDialog::updateSummary() { m_summary->setText(formatSummary(rate(), sampleFormat(), channels())); }

// ---------------------------------------------------------------- ImportCheckDialog

QStringList ImportCheckDialog::notesFor(const AudioInfo& i, int projectRate, SampleFormat projectFormat, int projectChannels)
{
    QStringList notes;
    if (i.sampleRate != projectRate) {
        if (!isProjectRate(i.sampleRate))
            notes << tr("%1 is not a project rate: it is converted to %2 (high quality).").arg(rateName(i.sampleRate), rateName(projectRate));
        else
            notes << tr("The sample rate is converted from %1 to %2 (high quality).").arg(rateName(i.sampleRate), rateName(projectRate));
    }
    if (i.type == FileType::Mp3) {
        notes << tr("MP3 is compressed: it is decoded to 32-bit float. Its quality does not get better than the MP3.");
    } else {
        const int pb = bitsOf(projectFormat);
        if (i.bits > pb || (i.floatSamples && !isFloat(projectFormat)))
            notes << tr("The file has more resolution (%1) than the project's export format (%2). Choose a higher bit depth when exporting to keep it.")
                         .arg(i.floatSamples ? tr("%1-bit float").arg(i.bits) : tr("%1-bit").arg(i.bits), sampleFormatName(projectFormat));
        else if (i.bits < pb && !isFloat(projectFormat))
            notes << tr("%1-bit material in a %2 project: it is not made better, only stored with more bits.").arg(i.bits).arg(sampleFormatName(projectFormat));
    }
    if (i.channels == 1 && projectChannels == 2)
        notes << tr("Mono file: the same sound goes to L and R.");
    else if (i.channels >= 2 && projectChannels == 1)
        notes << tr("Stereo file in a 1CH project: it is made 1CH as set in Channels (L + R mix, L or R).");
    if (i.channels > 2)
        notes << tr("The file has %1 channels: only the first two are used.").arg(i.channels);
    if (notes.isEmpty())
        notes << tr("Same format as the project: imported as it is.");
    return notes;
}

BounceDialog::BounceDialog(QWidget* parent, int blocks, const QString& deck, bool deckHasEffects, bool others) : QDialog(parent)
{
    setWindowTitle(tr("Block bounce"));
    auto* lay = new QVBoxLayout(this);
    lay->setSpacing(12);
    lay->addWidget(Theme::makeLabel(blocks == 1 ? tr("Make a new waveform of this block") : tr("Make one waveform of %1 blocks").arg(blocks), "heading", this));
    auto* about = Theme::makeLabel(tr("The sound is written to a new file, which takes the place of the blocks. The recordings are not changed. The effects of the master are not put in."), "note", this);
    if (deck.isEmpty())
        about->setText(tr("The sound is written to a new file, which takes the place of the blocks. The recordings are not changed."));
    about->setWordWrap(true);
    lay->addWidget(about);
    auto* box = new QGroupBox(tr("What is put into the sound"), this);
    auto* rows = new QVBoxLayout(box);
    rows->setSpacing(8);
    m_what = new QButtonGroup(this);
    auto* only = new QRadioButton(tr("Effects and automation of the blocks only"), box);
    auto* all = new QRadioButton(deck.isEmpty() ? tr("Also the effects and automation of the master (whole program)") : tr("Also the effects and automation of %1").arg(deck), box);
    m_what->addButton(only, 0);
    m_what->addButton(all, 1);
    only->setChecked(true);
    rows->addWidget(only);
    rows->addWidget(all);
    if (!deckHasEffects) {
        all->setEnabled(false);
        all->setText(all->text() + QLatin1Char(' ') + tr("(none are set)"));
    }
    lay->addWidget(box);
    auto* warn = Theme::makeLabel(QString(), "warn", this);
    warn->setWordWrap(true);
    lay->addWidget(warn);
    const auto tell = [this, warn, deck, others]() {
        QString text = withDeck() ? (deck.isEmpty() ? tr("Attention: all effect settings and automation of the blocks and of the master (whole program) are reset. They cannot be brought back.")
                                                    : tr("Attention: all effect settings and automation of the blocks and of %1 are reset. They cannot be brought back.").arg(deck))
                                  : tr("Attention: all effect settings and automation of the blocks are reset. They cannot be brought back.");
        if (withDeck() && others)
            text += QLatin1Char('\n') + tr("The other blocks lose these effects too: they sound different afterwards.");
        text += QLatin1Char('\n') + tr("(Only right afterwards, while the project is open, Ctrl+Z still undoes it.)");
        warn->setText(text);
    };
    connect(m_what, &QButtonGroup::idToggled, this, tell);
    tell();
    warn->setMinimumHeight(warn->fontMetrics().lineSpacing() * 5);
    lay->addWidget(buttons(this, tr("Bounce")));
    setMinimumWidth(600);
}

bool BounceDialog::withDeck() const { return m_what->checkedId() == 1; }
void BounceDialog::setWithDeck(bool on) { m_what->button(on ? 1 : 0)->setChecked(true); }

ToneDialog::ToneDialog(QWidget* parent, int rate, int channels, double referenceDb, bool hasRange) : QDialog(parent), m_projectRate(rate)
{
    setWindowTitle(tr("Test signal"));
    auto* lay = new QVBoxLayout(this);
    lay->setSpacing(10);
    lay->addWidget(Theme::makeLabel(tr("Make a test signal of 1 minute"), "heading", this));
    const auto group = [this, lay](const QString& title, const QStringList& items, int checked) {
        auto* box = new QGroupBox(title, this);
        auto* row = new QHBoxLayout(box);
        auto* g = new QButtonGroup(box);
        for (int i = 0; i < items.size(); ++i) {
            auto* b = new QRadioButton(items[i], box);
            g->addButton(b, i);
            row->addWidget(b);
            b->setChecked(i == checked);
        }
        row->addStretch();
        lay->addWidget(box);
        return g;
    };
    m_kind = group(tr("Sound"), {tr("Tone (sine)"), tr("White noise"), tr("Pink noise")}, 0);
    auto* form = new QFormLayout;
    m_hz = new QDoubleSpinBox(this);
    m_hz->setRange(20, std::min(20000.0, rate * 0.45));
    m_hz->setDecimals(0);
    m_hz->setSuffix(QStringLiteral(" Hz"));
    m_hz->setValue(1000);
    form->addRow(tr("Frequency"), m_hz);
    m_level = new QDoubleSpinBox(this);
    m_level->setDecimals(1);
    m_level->setSuffix(QStringLiteral(" dBFS"));
    m_level->setRange(-80, 0);
    m_level->setValue(referenceDb);
    form->addRow(tr("Level"), m_level);
    for (QDoubleSpinBox* b : {m_hz, m_level})
        b->setMinimumWidth(160);
    lay->addLayout(form);
    m_note = Theme::makeLabel(QString(), "note", this);
    m_note->setWordWrap(true);
    lay->addWidget(m_note);
    m_channels = group(tr("Channels"), {tr("2CH (stereo)"), tr("1CH (mono)")}, channels == 1 ? 1 : 0);
    m_place = group(tr("Where"), {tr("At the cursor"), tr("At the start"), tr("At the end"), tr("Into the selection")}, hasRange ? 3 : 0);
    m_place->button(3)->setEnabled(hasRange);
    lay->addWidget(buttons(this, tr("Make")));
    connect(m_kind, &QButtonGroup::idClicked, this, &ToneDialog::kindChanged);
    kindChanged();
    setMinimumWidth(520);
}

void ToneDialog::kindChanged()
{
    const auto kind = ToneKind(m_kind->checkedId());
    m_hz->setEnabled(kind == ToneKind::Sine);
    m_level->setMaximum(Tone::highestDb(kind));
    m_note->setText(kind == ToneKind::Sine ? tr("The level is the one the digital meter shows. At first it is the reference level chosen below the meters.")
                                           : tr("The level is the average (RMS); the peaks on the digital meter are up to 12 dB higher. In 2CH, L and R are different noise."));
}

Tone ToneDialog::tone() const
{
    Tone t;
    t.kind = ToneKind(m_kind->checkedId());
    t.hz = m_hz->value();
    t.levelDb = m_level->value();
    t.channels = m_channels->checkedId() == 1 ? 1 : 2;
    t.frames = int64_t(m_projectRate) * 60;
    return t;
}

ToneDialog::Place ToneDialog::place() const { return Place(m_place->checkedId()); }

ImportCheckDialog::ImportCheckDialog(QWidget* parent, const std::vector<ImportFile>& files, int projectRate, SampleFormat projectFormat,
                                     int projectChannels, bool projectEmpty, bool hasRange, bool hasSelection, Place first)
    : QDialog(parent)
{
    setWindowTitle(tr("Import"));
    auto* lay = new QVBoxLayout(this);
    lay->setSpacing(10);
    lay->addWidget(Theme::makeLabel(tr("Check the files before importing"), "heading", this));
    auto* proj = Theme::makeLabel(tr("Project: %1").arg(formatSummary(projectRate, projectFormat, projectChannels)), "format", this);
    lay->addWidget(proj, 0, Qt::AlignLeft);
    auto* table = new QTableWidget(int(files.size()), 3, this);
    table->setHorizontalHeaderLabels({tr("File"), tr("Format"), tr("What happens")});
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->setWordWrap(true);
    for (int r = 0; r < int(files.size()); ++r) {
        const ImportFile& f = files[size_t(r)];
        table->setItem(r, 0, new QTableWidgetItem(QFileInfo(f.path).fileName()));
        table->setItem(r, 1, new QTableWidgetItem(infoText(f.info)));
        table->setItem(r, 2, new QTableWidgetItem(notesFor(f.info, projectRate, projectFormat, projectChannels).join(QLatin1Char('\n'))));
    }
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    table->setFocusPolicy(Qt::NoFocus);
    table->setMinimumHeight(std::min(380, 70 + 70 * int(files.size())));
    // Row heights depend on the column widths, which are known only once the dialog is laid out.
    QTimer::singleShot(0, table, [table]() { table->resizeRowsToContents(); });
    lay->addWidget(table, 1);
    if (!projectEmpty) {
        auto* box = new QGroupBox(tr("Where"), this);
        auto* rows = new QVBoxLayout(box);
        rows->setSpacing(6);
        m_place = new QButtonGroup(box);
        const auto choice = [&](Place place, const QString& text, bool on) {
            auto* b = new QRadioButton(text, box);
            b->setEnabled(on);
            b->setChecked(place == first);
            m_place->addButton(b, int(place));
            rows->addWidget(b);
        };
        choice(Place::Cursor, tr("At the cursor: split there and put in between, what follows moves to the right"), true);
        choice(Place::Range, tr("Into the selection: its length stays (too short: the rest is empty, too long: what does not fit stays out, marked +)"), hasRange);
        choice(Place::End, tr("At the end"), true);
        choice(Place::ReplaceSelection, tr("Instead of the selection, in full length: what follows moves"), hasSelection);
        lay->addWidget(box);
    }
    auto* skip = new QCheckBox(tr("Do not ask when a file has the same format as the project"), this);
    skip->setChecked(!AppSettings::confirmSameFormat());
    connect(skip, &QCheckBox::toggled, this, [](bool on) { AppSettings::setConfirmSameFormat(!on); });
    lay->addWidget(skip);
    lay->addWidget(buttons(this, tr("Import")));
    resize(860, 300 + 40 * std::min<int>(5, int(files.size())));
}

ImportCheckDialog::Place ImportCheckDialog::place() const
{
    return m_place ? Place(std::max(0, m_place->checkedId())) : Place::End;
}

// ---------------------------------------------------------------- ExportDialog

ExportDialog::ExportDialog(QWidget* parent, const Project& project, bool hasSelection, const QString& suggestedName,
                           bool splitChannels)
    : ExportDialog(parent, project, hasSelection, suggestedName, splitChannels, {}, {})
{
}

ExportDialog::ExportDialog(QWidget* parent, const Project& project, const std::vector<BlockUnit>& units, const std::vector<int>& chosen)
    : ExportDialog(parent, project, false, QString(), false, units, chosen)
{
}

ExportDialog::ExportDialog(QWidget* parent, const Project& project, bool hasSelection, const QString& suggestedName, bool splitChannels,
                           const std::vector<BlockUnit>& units, const std::vector<int>& chosen)
    : QDialog(parent), m_project(project), m_split(splitChannels), m_units(units)
{
    const bool each = !units.empty();
    setWindowTitle(each ? tr("Export by block") : m_split ? tr("Export L and R as two mono files") : tr("Export"));
    auto* lay = new QVBoxLayout(this);
    lay->setSpacing(10);
    auto* head = new QHBoxLayout;
    head->addWidget(Theme::makeLabel(windowTitle(), "heading", this));
    head->addStretch();
    head->addWidget(new HelpButton(QStringLiteral("export"), this));
    lay->addLayout(head);

    auto* rangeBox = new QGroupBox(tr("Range"), this);
    auto* rr = new QHBoxLayout(rangeBox);
    m_all = new QRadioButton(tr("Whole program (%1)").arg(timeText(project.length(), project.rate())), rangeBox);
    m_sel = new QRadioButton(tr("Selection only"), rangeBox);
    m_sel->setEnabled(hasSelection);
    (hasSelection ? m_sel : m_all)->setChecked(true);
    rr->addWidget(m_all);
    rr->addWidget(m_sel);
    rr->addStretch();
    lay->addWidget(rangeBox);
    if (each) {
        rangeBox->hide();
        auto* unitBox = new QGroupBox(tr("Files: one for each group, and for each block without a group"), this);
        auto* ul = new QVBoxLayout(unitBox);
        m_unitList = new QTreeWidget(unitBox);
        m_unitList->setHeaderLabels({tr("Name of the file"), tr("Blocks"), tr("Length")});
        m_unitList->setRootIsDecorated(false);
        m_unitList->setMinimumHeight(150);
        m_unitList->header()->setStretchLastSection(false);
        m_unitList->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        m_unitList->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        m_unitList->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        for (const BlockUnit& u : units) {
            auto* it = new QTreeWidgetItem(m_unitList, {u.name, QString::number(u.ids.size()), timeText(u.length, project.rate())});
            const bool on = chosen.empty() || std::any_of(u.ids.begin(), u.ids.end(), [&](int id) { return std::find(chosen.begin(), chosen.end(), id) != chosen.end(); });
            it->setCheckState(0, on ? Qt::Checked : Qt::Unchecked);
            it->setTextAlignment(1, Qt::AlignCenter);
        }
        ul->addWidget(m_unitList);
        m_number = new QCheckBox(tr("Number the files in the order of the program (01, 02 …)"), unitBox);
        ul->addWidget(m_number);
        lay->addWidget(unitBox);
        connect(m_unitList, &QTreeWidget::itemChanged, this, &ExportDialog::updateState);
        connect(m_number, &QCheckBox::toggled, this, &ExportDialog::updateState);
    }

    auto* fileBox = new QGroupBox(tr("File"), this);
    auto* fg = new QGridLayout(fileBox);
    m_folder = new QLineEdit(AppSettings::lastFolder("export"), fileBox);
    auto* browse = new QPushButton(tr("Browse"), fileBox);
    m_name = new QLineEdit(suggestedName, fileBox);
    fg->addWidget(new QLabel(tr("Folder"), fileBox), 0, 0);
    fg->addWidget(m_folder, 0, 1);
    fg->addWidget(browse, 0, 2);
    auto* nameLabel = new QLabel(tr("Name"), fileBox);
    fg->addWidget(nameLabel, 1, 0);
    nameLabel->setVisible(!each);
    m_name->setVisible(!each);
    fg->addWidget(m_name, 1, 1, 1, 2);
    lay->addWidget(fileBox);
    connect(browse, &QPushButton::clicked, this, [this]() {
        const QString d = QFileDialog::getExistingDirectory(this, tr("Folder"), m_folder->text());
        if (!d.isEmpty())
            m_folder->setText(QDir::toNativeSeparators(d));
    });

    auto* fmtBox = new QGroupBox(tr("Formats (several can be written at once)"), this);
    auto* g = new QGridLayout(fmtBox);
    g->setHorizontalSpacing(12);
    m_wav = new QCheckBox(QStringLiteral("WAV"), fmtBox);
    m_aiff = new QCheckBox(QStringLiteral("AIFF"), fmtBox);
    m_mp3 = new QCheckBox(QStringLiteral("MP3"), fmtBox);
    m_wav->setChecked(true);
    m_rate = new QComboBox(fmtBox);
    for (int r : kProjectRates)
        m_rate->addItem(rateName(r), r);
    m_rate->setCurrentIndex(m_rate->findData(project.rate()));
    m_bits = new QComboBox(fmtBox);
    for (int f = 0; f < 4; ++f)
        m_bits->addItem(sampleFormatName(SampleFormat(f)), f);
    m_bits->setCurrentIndex(int(project.sampleFormat()));
    m_dither = new QCheckBox(tr("Dither (when reducing to 16 or 24 bit)"), fmtBox);
    m_dither->setChecked(true);
    g->addWidget(m_wav, 0, 0);
    g->addWidget(m_aiff, 0, 1);
    g->addWidget(new QLabel(tr("Sample rate"), fmtBox), 0, 2);
    g->addWidget(m_rate, 0, 3);
    g->addWidget(new QLabel(tr("Bit depth"), fmtBox), 0, 4);
    g->addWidget(m_bits, 0, 5);
    g->addWidget(m_dither, 1, 2, 1, 4);
    m_mp3Mode = new QComboBox(fmtBox);
    m_mp3Mode->addItems({tr("Constant bit rate"), tr("Variable bit rate")});
    m_mp3Rate = new QComboBox(fmtBox);
    for (int k : {128, 160, 192, 224, 256, 320})
        m_mp3Rate->addItem(QStringLiteral("%1 kbps").arg(k), k);
    m_mp3Rate->setCurrentIndex(5);
    m_mp3Vbr = new QComboBox(fmtBox);
    for (int q = 0; q <= 9; ++q)
        m_mp3Vbr->addItem(q == 0 ? tr("V0 (best)") : q == 9 ? tr("V9 (smallest)") : QStringLiteral("V%1").arg(q), q);
    m_mp3Vbr->setCurrentIndex(2);
    g->addWidget(m_mp3, 2, 0);
    g->addWidget(m_mp3Mode, 2, 2, 1, 2);
    g->addWidget(m_mp3Rate, 2, 4, 1, 2);
    g->addWidget(m_mp3Vbr, 2, 4, 1, 2);
    m_mp3Note = Theme::makeLabel(QString(), "note", fmtBox);
    m_mp3Note->setWordWrap(true);
    g->addWidget(m_mp3Note, 3, 0, 1, 6);
    lay->addWidget(fmtBox);

    auto* wayBox = new QGroupBox(tr("Method"), this);
    auto* wl = new QHBoxLayout(wayBox);
    auto* fast = new QRadioButton(tr("High speed"), wayBox);
    m_fine = new QRadioButton(tr("Highest quality (takes longer)"), wayBox);
    (AppSettings::exportFine() ? m_fine : fast)->setChecked(true);
    wl->addWidget(fast);
    wl->addSpacing(12);
    wl->addWidget(m_fine);
    wl->addStretch();
    lay->addWidget(wayBox);
    connect(m_fine, &QRadioButton::toggled, this, &ExportDialog::updateState);

    m_info = Theme::makeLabel(QString(), "muted", this);
    m_info->setWordWrap(true);
    lay->addWidget(m_info);
    lay->addWidget(buttons(this, tr("Export")));
    for (QCheckBox* b : {m_wav, m_aiff, m_mp3, m_dither})
        connect(b, &QCheckBox::toggled, this, &ExportDialog::updateState);
    for (QComboBox* c : {m_rate, m_bits, m_mp3Mode})
        connect(c, &QComboBox::currentIndexChanged, this, &ExportDialog::updateState);
    connect(m_name, &QLineEdit::textChanged, this, &ExportDialog::updateState);
    updateState();
    setMinimumWidth(640);
}

void ExportDialog::updateState()
{
    const bool pcm = m_wav->isChecked() || m_aiff->isChecked();
    m_rate->setEnabled(pcm);
    m_bits->setEnabled(pcm);
    const auto fmt = SampleFormat(m_bits->currentData().toInt());
    m_dither->setEnabled(pcm && (fmt == SampleFormat::Int16 || fmt == SampleFormat::Int24));
    const bool mp3 = m_mp3->isChecked();
    m_mp3Mode->setEnabled(mp3);
    m_mp3Rate->setVisible(m_mp3Mode->currentIndex() == 0);
    m_mp3Vbr->setVisible(m_mp3Mode->currentIndex() == 1);
    m_mp3Rate->setEnabled(mp3);
    m_mp3Vbr->setEnabled(mp3);
    m_mp3Note->setText(tr("MP3 is written at %1 (MP3 has no 96 / 192 kHz); the program is converted when needed. %2")
                           .arg(rateName(mp3RateFor(m_project.rate())),
                                m_split ? tr("Each file is a mono MP3.") : m_project.channels() == 1 ? tr("1CH project: mono MP3.") : tr("2CH project: joint stereo MP3.")));
    const int threads = AppSettings::exportThreads() > 0 ? AppSettings::exportThreads() : QThread::idealThreadCount();
    if (m_split)
        m_info->setText(tr("Two files of 1CH each: “%1_L” (left) and “%1_R” (right), with the effects as you hear them.").arg(m_name->text().trimmed()));
    else
        m_info->setText(tr("Channels: %1CH (as set in the project).").arg(m_project.channels()));
    m_info->setText(m_info->text() + QLatin1Char('\n') +
                    (m_fine->isChecked() ? tr("Highest quality: everything in one unbroken pass, the sample rate converted in 64 bit, dither shaped so it is heard least (16 bit), "
                                              "the most careful MP3 encoding. If the sound would clip between the samples, the whole file is turned down just enough.")
                                         : tr("High speed: %1 CPU threads share the work; all formats are written in one pass.").arg(threads)));
}

bool ExportDialog::selectionOnly() const { return m_sel->isChecked(); }

bool ExportDialog::highQuality() const { return m_fine->isChecked(); }

std::vector<std::pair<int, std::vector<ExportTarget>>> ExportDialog::unitTargets() const
{
    std::vector<std::pair<int, std::vector<ExportTarget>>> out;
    static const QRegularExpression bad(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1f]"));
    std::set<QString> used;
    int n = 0;
    for (int i = 0; m_unitList && i < int(m_units.size()); ++i) {
        if (m_unitList->topLevelItem(i)->checkState(0) != Qt::Checked)
            continue;
        ++n;
        QString name = m_units[size_t(i)].name;
        name.replace(bad, QStringLiteral("_"));
        while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' ')))
            name.chop(1);
        if (name.isEmpty())
            name = QStringLiteral("block");
        if (m_number->isChecked())
            name = QStringLiteral("%1_%2").arg(n, 2, 10, QLatin1Char('0')).arg(name);
        const QString base = name;
        for (int k = 2; !used.insert(name.toLower()).second; ++k)
            name = QStringLiteral("%1 (%2)").arg(base).arg(k);
        out.push_back({i, targetsFor(name)});
    }
    return out;
}

std::vector<ExportTarget> ExportDialog::targets() const
{
    if (m_unitList) {
        std::vector<ExportTarget> all;
        for (const auto& [i, list] : unitTargets())
            all.insert(all.end(), list.begin(), list.end());
        return all;
    }
    return targetsFor(m_name->text().trimmed());
}

std::vector<ExportTarget> ExportDialog::targetsFor(const QString& name) const
{
    std::vector<ExportTarget> out;
    const QString base = QDir(QDir::fromNativeSeparators(m_folder->text().trimmed())).filePath(name);
    WriteFormat pcm;
    pcm.sampleRate = m_rate->currentData().toInt();
    pcm.sampleFormat = SampleFormat(m_bits->currentData().toInt());
    pcm.dither = m_dither->isChecked();
    pcm.channels = m_project.channels();
    if (m_wav->isChecked()) {
        WriteFormat f = pcm;
        f.type = FileType::Wav;
        out.push_back({base + QStringLiteral(".wav"), f});
    }
    if (m_aiff->isChecked()) {
        WriteFormat f = pcm;
        f.type = FileType::Aiff;
        out.push_back({base + QStringLiteral(".aif"), f});
    }
    if (m_mp3->isChecked()) {
        WriteFormat f;
        f.type = FileType::Mp3;
        f.channels = m_project.channels();
        f.sampleRate = mp3RateFor(m_project.rate());
        f.mp3Vbr = m_mp3Mode->currentIndex() == 1;
        f.mp3Kbps = m_mp3Rate->currentData().toInt();
        f.mp3VbrQuality = m_mp3Vbr->currentData().toInt();
        out.push_back({base + QStringLiteral(".mp3"), f});
    }
    if (m_split) {
        std::vector<ExportTarget> both;
        for (const ExportTarget& t : out)
            for (int c = 0; c < 2; ++c) {
                ExportTarget x = t;
                x.only = c;
                x.format.channels = 1;
                x.path.insert(base.size(), c == 0 ? QStringLiteral("_L") : QStringLiteral("_R"));
                both.push_back(x);
            }
        return both;
    }
    return out;
}

void ExportDialog::accept()
{
    const QString folder = QDir::fromNativeSeparators(m_folder->text().trimmed());
    if ((!m_unitList && m_name->text().trimmed().isEmpty()) || folder.isEmpty() || !QFileInfo(folder).isDir()) {
        QMessageBox::warning(this, windowTitle(), tr("Choose a folder that exists and enter a file name."));
        return;
    }
    if (m_unitList && unitTargets().empty()) {
        QMessageBox::warning(this, windowTitle(), tr("Tick at least one group or block."));
        return;
    }
    const auto t = targets();
    if (t.empty()) {
        QMessageBox::warning(this, windowTitle(), tr("Choose at least one format."));
        return;
    }
    QStringList existing;
    for (const auto& x : t)
        if (QFileInfo::exists(x.path))
            existing << QFileInfo(x.path).fileName();
    if (!existing.isEmpty() &&
        QMessageBox::question(this, windowTitle(), tr("These files exist already. Replace them?\n\n%1").arg(existing.join(QLatin1Char('\n')))) != QMessageBox::Yes)
        return;
    AppSettings::setLastFolder("export", folder);
    AppSettings::setExportFine(m_fine->isChecked());
    QDialog::accept();
}

// ---------------------------------------------------------------- SettingsDialog

SettingsDialog::SettingsDialog(QWidget* parent) : QDialog(parent)
{
    setWindowTitle(tr("Settings"));
    auto* lay = new QVBoxLayout(this);
    auto* view = new QGroupBox(tr("Display"), this);
    auto* vf = new QFormLayout(view);
    m_language = new QComboBox(view);
    m_language->addItem(tr("Same as Windows"), QStringLiteral("auto"));
    m_language->addItem(QStringLiteral("English"), QStringLiteral("en"));
    m_language->addItem(QStringLiteral("日本語"), QStringLiteral("ja"));
    m_language->setCurrentIndex(std::max(0, m_language->findData(AppSettings::language())));
    m_theme = new QComboBox(view);
    m_theme->addItems({tr("Same as Windows"), tr("Dark"), tr("Light")});
    m_theme->setCurrentIndex(int(AppSettings::theme()));
    m_follow = new QCheckBox(tr("Scroll with the playhead"), view);
    m_follow->setChecked(AppSettings::followPlayhead());
    vf->addRow(tr("Language"), m_language);
    vf->addRow(tr("Look"), m_theme);
    vf->addRow(QString(), m_follow);
    lay->addWidget(view);

    auto* audio = new QGroupBox(tr("Playback"), this);
    auto* af = new QFormLayout(audio);
    m_device = new QComboBox(audio);
    m_device->addItem(tr("Windows default"), QString());
    for (const AudioDevice& d : Player::devices())
        m_device->addItem(d.name, d.id);
    m_device->setCurrentIndex(std::max(0, m_device->findData(AppSettings::outputDevice())));
    af->addRow(tr("Output device"), m_device);
    lay->addWidget(audio);

    auto* edit = new QGroupBox(tr("Editing"), this);
    auto* ef = new QFormLayout(edit);
    m_join = new QComboBox(edit);
    m_join->addItems({tr("Nothing (hard cut)"), tr("Crossfade"), tr("Fade out / fade in")});
    m_join->setCurrentIndex(int(AppSettings::joinMode()));
    m_joinMs = new QDoubleSpinBox(edit);
    m_joinMs->setRange(0, 5000);
    m_joinMs->setDecimals(0);
    m_joinMs->setSuffix(QStringLiteral(" ms"));
    m_joinMs->setValue(AppSettings::joinMs());
    m_fade = new QComboBox(edit);
    m_xfade = new QComboBox(edit);
    for (int s = 0; s < kFadeShapeCount; ++s) {
        m_fade->addItem(fadeShapeName(FadeShape(s)));
        m_xfade->addItem(fadeShapeName(FadeShape(s)));
    }
    m_fade->setCurrentIndex(int(AppSettings::fadeShape()));
    m_xfade->setCurrentIndex(int(AppSettings::crossfadeShape()));
    m_confirm = new QCheckBox(tr("Show the import check also when the format is the same"), edit);
    m_confirm->setChecked(AppSettings::confirmSameFormat());
    ef->addRow(tr("At a cut"), m_join);
    ef->addRow(tr("Length at a cut"), m_joinMs);
    ef->addRow(tr("Fade curve"), m_fade);
    ef->addRow(tr("Crossfade curve"), m_xfade);
    ef->addRow(QString(), m_confirm);
    lay->addWidget(edit);

    auto* exp = new QGroupBox(tr("Export and cache"), this);
    auto* xf = new QFormLayout(exp);
    m_threads = new QSpinBox(exp);
    m_threads->setRange(0, 256);
    m_threads->setSpecialValueText(tr("All (%1)").arg(QThread::idealThreadCount()));
    m_threads->setValue(AppSettings::exportThreads());
    xf->addRow(tr("Export threads"), m_threads);
    auto* cacheRow = new QHBoxLayout;
    m_cache = new QLabel(exp);
    auto* clear = new QPushButton(tr("Clear"), exp);
    cacheRow->addWidget(m_cache, 1);
    cacheRow->addWidget(clear);
    xf->addRow(tr("Decoded audio"), cacheRow);
    const auto showCache = [this]() {
        m_cache->setText(tr("%1 MB in %2").arg(cacheSize(AppSettings::cacheDir()) / 1048576).arg(QDir::toNativeSeparators(AppSettings::cacheDir())));
    };
    showCache();
    connect(clear, &QPushButton::clicked, this, [showCache]() {
        clearCache(AppSettings::cacheDir());
        showCache();
    });
    lay->addWidget(exp);
    lay->addWidget(buttons(this, tr("OK")));
    setMinimumWidth(560);
}

void SettingsDialog::accept()
{
    m_languageChanged = m_language->currentData().toString() != AppSettings::language();
    AppSettings::setLanguage(m_language->currentData().toString());
    AppSettings::setTheme(Theme::Mode(m_theme->currentIndex()));
    AppSettings::setOutputDevice(m_device->currentData().toString());
    AppSettings::setJoinMode(JoinMode(m_join->currentIndex()));
    AppSettings::setJoinMs(m_joinMs->value());
    AppSettings::setFadeShape(FadeShape(m_fade->currentIndex()));
    AppSettings::setCrossfadeShape(FadeShape(m_xfade->currentIndex()));
    AppSettings::setConfirmSameFormat(m_confirm->isChecked());
    AppSettings::setFollowPlayhead(m_follow->isChecked());
    AppSettings::setExportThreads(m_threads->value());
    QDialog::accept();
}

// ---------------------------------------------------------------- GainDialog

GainDialog::GainDialog(QWidget* parent) : QDialog(parent)
{
    setWindowTitle(tr("Clip gain"));
    auto* lay = new QVBoxLayout(this);
    lay->addWidget(Theme::makeLabel(tr("Raise or lower the selected range by:"), "muted", this));
    m_gain = new QDoubleSpinBox(this);
    m_gain->setRange(-48, 24);
    m_gain->setDecimals(1);
    m_gain->setSuffix(QStringLiteral(" dB"));
    m_gain->setValue(0);
    lay->addWidget(m_gain);
    lay->addWidget(buttons(this, tr("Apply")));
}

double GainDialog::gainDb() const { return m_gain->value(); }

// ---------------------------------------------------------------- Normalize (average)

NormalizeDialog::NormalizeDialog(double lufs, double rmsDb, double peakDb, bool limiterOn, double ceilingDb, QWidget* parent)
    : QDialog(parent), m_lufs(lufs), m_rms(rmsDb), m_peak(peakDb), m_ceiling(ceilingDb), m_limiterOn(limiterOn)
{
    setWindowTitle(tr("Normalize to an average level"));
    auto* lay = new QVBoxLayout(this);
    lay->setSpacing(8);
    const auto v = [](double db) { return db > -199 ? QString::number(db, 'f', 1) : QStringLiteral("—"); };
    lay->addWidget(Theme::makeLabel(tr("Now (before the effects): loudness %1 LUFS · RMS %2 dBFS · peak %3 dBFS")
                                        .arg(v(lufs), v(rmsDb), v(peakDb)), "muted", this));
    auto* form = new QFormLayout;
    m_method = new QComboBox(this);
    m_method->addItem(tr("Loudness (LUFS, how loud it sounds)"));
    m_method->addItem(tr("RMS (the average of the waveform)"));
    form->addRow(tr("Measure by"), m_method);
    m_target = new QDoubleSpinBox(this);
    m_target->setRange(-60, -3);
    m_target->setDecimals(1);
    m_target->setSingleStep(0.5);
    form->addRow(tr("Target"), m_target);
    lay->addLayout(form);
    auto* hints = new QHBoxLayout;
    hints->setSpacing(6);
    hints->addWidget(Theme::makeLabel(tr("Common:"), "muted", this));
    const struct { const char* text; double value; } common[] = {
        {QT_TR_NOOP("Broadcast −24 (Japan)"), -24}, {QT_TR_NOOP("Broadcast −23 (EBU)"), -23},
        {QT_TR_NOOP("Podcast −16"), -16}, {QT_TR_NOOP("Streaming −14"), -14}};
    for (const auto& c : common) {
        auto* b = new QPushButton(tr(c.text), this);
        b->setAutoDefault(false);
        const double value = c.value;
        connect(b, &QPushButton::clicked, this, [this, value]() {
            m_method->setCurrentIndex(0);
            m_target->setValue(value);
        });
        hints->addWidget(b);
    }
    hints->addStretch();
    lay->addLayout(hints);
    m_result = new QLabel(this);
    m_result->setWordWrap(true);
    lay->addWidget(m_result);
    m_limit = new QCheckBox(tr("Turn on the limiter so the peaks stay under the ceiling"), this);
    lay->addWidget(m_limit);
    lay->addWidget(buttons(this, tr("Normalize")));

    QSettings s;
    m_method->setCurrentIndex(s.value(QStringLiteral("normalize/method"), 0).toInt() == 1 ? 1 : 0);
    m_target->setValue(s.value(QStringLiteral("normalize/target"), -16.0).toDouble());
    if (lufs <= -199)
        m_method->setCurrentIndex(1); // too short or too quiet for loudness
    connect(m_method, &QComboBox::currentIndexChanged, this, [this]() { refreshResult(); });
    connect(m_target, &QDoubleSpinBox::valueChanged, this, [this]() { refreshResult(); });
    connect(this, &QDialog::accepted, this, [this]() {
        QSettings st;
        st.setValue(QStringLiteral("normalize/method"), m_method->currentIndex());
        st.setValue(QStringLiteral("normalize/target"), m_target->value());
    });
    refreshResult();
}

bool NormalizeDialog::useLufs() const { return m_method->currentIndex() == 0; }
double NormalizeDialog::target() const { return m_target->value(); }

double NormalizeDialog::gainDb() const
{
    const double now = useLufs() ? m_lufs : m_rms;
    return now > -199 ? m_target->value() - now : 0.0;
}

bool NormalizeDialog::turnOnLimiter() const { return !m_limit->isHidden() && m_limit->isChecked(); }

void NormalizeDialog::refreshResult()
{
    m_target->setSuffix(useLufs() ? QStringLiteral(" LUFS") : QStringLiteral(" dBFS"));
    const double now = useLufs() ? m_lufs : m_rms;
    if (now <= -199) {
        m_result->setText(tr("This range is too short or too quiet to measure."));
        m_limit->hide();
        if (auto* ok = findChild<QDialogButtonBox*>())
            ok->button(QDialogButtonBox::Ok)->setEnabled(false);
        return;
    }
    if (auto* ok = findChild<QDialogButtonBox*>())
        ok->button(QDialogButtonBox::Ok)->setEnabled(true);
    const double g = gainDb();
    const double peak = m_peak + g;
    QString text = tr("Change: %1 dB · the peak becomes %2 dBFS").arg(QString::number(g, 'f', 1).prepend(g >= 0 ? QStringLiteral("+") : QString()),
                                                                       QString::number(peak, 'f', 1));
    const bool over = peak > m_ceiling;
    if (over && m_limiterOn)
        text += QStringLiteral("<br>") + tr("Above the limiter's ceiling (%1 dBFS): the limiter will hold the peaks.").arg(m_ceiling, 0, 'f', 1);
    else if (over)
        text += QStringLiteral("<br><b>") + tr("The peaks go above %1 dBFS. Without the limiter they may clip.").arg(m_ceiling, 0, 'f', 1) + QStringLiteral("</b>");
    m_result->setText(text);
    m_limit->setVisible(over && !m_limiterOn);
    if (over && !m_limiterOn)
        m_limit->setChecked(true);
}

// ---------------------------------------------------------------- DeclickDialog

DeclickDialog::DeclickDialog(const std::vector<Click>& clicks, int rate, QWidget* parent)
    : QDialog(parent), m_clicks(clicks), m_rate(rate)
{
    setWindowTitle(tr("Momentary peak reduction"));
    auto* lay = new QVBoxLayout(this);
    lay->setSpacing(8);
    auto* head = new QHBoxLayout;
    auto* what = Theme::makeLabel(tr("Finds peaks that last only a moment and are not part of the sound, and takes them out of the waveform. "
                                     "The audio file itself is not changed."), "muted", this);
    what->setWordWrap(true);
    head->addWidget(what, 1);
    head->addWidget(new HelpButton(QStringLiteral("declick"), this), 0, Qt::AlignTop);
    lay->addLayout(head);

    m_needles = new QCheckBox(tr("Electric clicks (needle-like, redrawn from both sides)"), this);
    m_hits = new QCheckBox(tr("Knocks on the microphone, claps (brought down to the sound around them)"), this);
    m_hits->setToolTip(tr("For voices. In music, drums and other struck sounds are found too: turn this off, or select only the place."));
    lay->addWidget(m_needles);
    lay->addWidget(m_hits);

    auto* form = new QFormLayout;
    auto* row = new QHBoxLayout;
    m_sens = new QSlider(Qt::Horizontal, this);
    m_sens->setRange(1, 10);
    m_sens->setPageStep(1);
    m_sens->setTickPosition(QSlider::TicksBelow);
    m_sensText = new QLabel(this);
    m_sensText->setMinimumWidth(220);
    row->addWidget(m_sens, 1);
    row->addWidget(m_sensText);
    form->addRow(tr("Sensitivity"), row);
    m_maxMs = new QDoubleSpinBox(this);
    m_maxMs->setRange(0.1, kClickMaxMs);
    m_maxMs->setDecimals(1);
    m_maxMs->setSingleStep(0.5);
    m_maxMs->setSuffix(QStringLiteral(" ms"));
    m_maxMs->setToolTip(tr("Electric clicks longer than this are left alone."));
    form->addRow(tr("Longest click"), m_maxMs);
    lay->addLayout(form);

    m_list = new QTreeWidget(this);
    m_list->setRootIsDecorated(false);
    m_list->setUniformRowHeights(true);
    m_list->setHeaderLabels({tr("Time"), tr("Kind"), tr("Channel"), tr("Height"), tr("Length")});
    m_list->setMinimumHeight(170);
    m_list->setColumnWidth(0, 170);
    m_list->setColumnWidth(1, 150);
    lay->addWidget(m_list, 1);
    lay->addWidget(Theme::makeLabel(tr("Choose a line to see the place in the waveform. Clear its tick to leave it as it is."), "note", this));
    m_count = new QLabel(this);
    lay->addWidget(m_count);
    lay->addWidget(buttons(this, tr("Reduce")));

    QSettings s;
    m_sens->setValue(std::clamp(s.value(QStringLiteral("declick/sensitivity"), 5).toInt(), 1, 10));
    m_maxMs->setValue(s.value(QStringLiteral("declick/maxMs"), 5.0).toDouble());
    m_needles->setChecked(s.value(QStringLiteral("declick/needles"), true).toBool());
    m_hits->setChecked(s.value(QStringLiteral("declick/hits"), true).toBool());
    for (QCheckBox* b : {m_needles, m_hits})
        connect(b, &QCheckBox::toggled, this, [this]() { rebuild(); });
    connect(m_sens, &QSlider::valueChanged, this, [this]() { rebuild(); });
    connect(m_maxMs, &QDoubleSpinBox::valueChanged, this, [this]() { rebuild(); });
    connect(m_list, &QTreeWidget::itemChanged, this, [this]() { updateCount(); });
    connect(m_list, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* it) {
        if (it)
        {
            const Click& c = m_clicks[m_rows[size_t(m_list->indexOfTopLevelItem(it))][0]];
            emit showRequested(c.at, c.kind == Click::Kind::Hit ? 600.0 : 60.0);
        }
    });
    connect(this, &QDialog::accepted, this, [this]() {
        QSettings st;
        st.setValue(QStringLiteral("declick/sensitivity"), m_sens->value());
        st.setValue(QStringLiteral("declick/maxMs"), m_maxMs->value());
        st.setValue(QStringLiteral("declick/needles"), m_needles->isChecked());
        st.setValue(QStringLiteral("declick/hits"), m_hits->isChecked());
    });
    rebuild();
    resize(680, 480);
}

void DeclickDialog::rebuild()
{
    const int v = m_sens->value();
    m_sensText->setText(QStringLiteral("%1  %2").arg(v).arg(v <= 3 ? tr("only clear ones") : v <= 6 ? tr("standard") : tr("faint ones too")));
    // Ticks taken away stay away, also when the line goes and comes back
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
        if (m_list->topLevelItem(i)->checkState(0) != Qt::Checked)
            m_off.insert(m_rows[size_t(i)][0]);
        else
            m_off.erase(m_rows[size_t(i)][0]);
    }
    const QSignalBlocker block(m_list);
    m_list->clear();
    m_rows.clear();
    m_maxMs->setEnabled(m_needles->isChecked());
    QList<QTreeWidgetItem*> items;
    for (auto& g : wantedPlaces(m_clicks, {v, m_needles->isChecked(), m_hits->isChecked(), m_maxMs->value()}, m_rate)) {
        double level = -200;
        size_t len = 0;
        for (size_t k : g) {
            level = std::max(level, m_clicks[k].levelDb);
            len = std::max(len, m_clicks[k].patch.samples.size());
        }
        const Click& c = m_clicks[g[0]];
        const QString ch = g.size() > 1 ? QStringLiteral("L + R") : c.patch.channel == 0 ? QStringLiteral("L") : QStringLiteral("R");
        auto* it = new QTreeWidgetItem({timeText(c.at, m_rate), c.kind == Click::Kind::Hit ? tr("Knock, clap") : tr("Electric click"), ch, QStringLiteral("%1 dBFS").arg(level, 0, 'f', 1),
                                        QStringLiteral("%1 ms").arg(double(len) * 1000.0 / m_rate, 0, 'f', c.kind == Click::Kind::Hit ? 0 : 2)});
        it->setCheckState(0, m_off.count(g[0]) ? Qt::Unchecked : Qt::Checked);
        items.append(it);
        m_rows.push_back(g);
    }
    m_list->addTopLevelItems(items);
    updateCount();
}

void DeclickDialog::updateCount()
{
    const auto at = marks();
    m_count->setText(at.empty() ? tr("Nothing to remove. Raise the sensitivity to find fainter ones.")
                                : tr("%1 places will be reduced (red marks on the waveform).").arg(at.size()));
    if (auto* box = findChild<QDialogButtonBox*>())
        box->button(QDialogButtonBox::Ok)->setEnabled(!at.empty());
    emit marksChanged(at);
}

std::vector<int64_t> DeclickDialog::marks() const
{
    std::vector<int64_t> out;
    for (size_t i = 0; i < m_rows.size(); ++i)
        if (m_list->topLevelItem(int(i))->checkState(0) == Qt::Checked)
            out.push_back(m_clicks[m_rows[i][0]].at);
    return out;
}

std::vector<Click> DeclickDialog::chosen() const
{
    std::vector<Click> out;
    for (size_t i = 0; i < m_rows.size(); ++i)
        if (m_list->topLevelItem(int(i))->checkState(0) == Qt::Checked)
            for (size_t k : m_rows[i])
                out.push_back(m_clicks[k]);
    return out;
}

// ---------------------------------------------------------------- About

void showAbout(QWidget* parent)
{
    QDialog d(parent);
    d.setWindowTitle(QCoreApplication::translate("tc::Dialogs", "About Tapecut"));
    auto* lay = new QVBoxLayout(&d);
    lay->setSpacing(8);
    auto* head = new QHBoxLayout;
    auto* icon = new QLabel(&d);
    icon->setPixmap(QApplication::windowIcon().pixmap(64, 64));
    head->addWidget(icon);
    auto* names = new QVBoxLayout;
    names->addWidget(Theme::makeLabel(QStringLiteral("Tapecut"), "heading", &d));
    names->addWidget(Theme::makeLabel(QCoreApplication::translate("tc::Dialogs", "Version %1").arg(QStringLiteral(TAPECUT_VERSION)), "muted", &d));
    head->addLayout(names, 1);
    lay->addLayout(head);
    auto* text = new QLabel(&d);
    text->setTextFormat(Qt::RichText);
    text->setOpenExternalLinks(true);
    text->setWordWrap(true);
    text->setText(QCoreApplication::translate("tc::Dialogs",
        "<p>Two-channel audio editor (non-destructive).</p>"
        "<p>%1<br>Published by %2<br>"
        "<a href=\"https://apps.fhs.co.jp/tapecut/\">apps.fhs.co.jp/tapecut</a> · apps@fhs.fukuoka.jp</p>"
        "<p>This program is free software under the GNU General Public License version 3. "
        "It comes with no warranty.</p>"
        "<p>It uses Qt (LGPL-3.0), LAME (LGPL-2.0-or-later) for MP3 writing, minimp3 (CC0) for MP3 reading, "
        "libsamplerate (BSD-2-Clause) for sample-rate conversion and the Rubber Band Library (GPL-2.0-or-later) for time shifts. Their licences are in the “licenses” folder of the installation.</p>")
        .arg(QStringLiteral(TAPECUT_COPYRIGHT), QStringLiteral(TAPECUT_COMPANY)));
    lay->addWidget(text);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Close, &d);
    box->button(QDialogButtonBox::Close)->setText(QCoreApplication::translate("tc::Dialogs", "Close"));
    auto* lic = box->addButton(QCoreApplication::translate("tc::Dialogs", "Licences"), QDialogButtonBox::ActionRole);
    QObject::connect(lic, &QPushButton::clicked, &d, []() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("licenses"))));
    });
    QObject::connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    lay->addWidget(box);
    d.setMinimumWidth(480);
    d.exec();
}

} // namespace tc
