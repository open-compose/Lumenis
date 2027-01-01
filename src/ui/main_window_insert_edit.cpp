// File > Output > Insert Edit Export (ROADMAP 16.5b; docs/spec/movie-export.md "Insert Edit Export"; Editing Guide
// p.505-506): "a file-based insert edit to an already exported sequence ... replace a portion of a sequence without
// having to rerender the entire sequence". The Timeline's sequence's marked range (or each spanned marker) is exported
// again as MXF OP1a with the Export setting's options and written over the same frames of the file, found by the
// file's start timecode; media::spliceMovieFrames refuses a file whose format the export does not match.
#include "lumenis/ui/main_window.h"

#include "lumenis/media/media.h"
#include "lumenis/model/marker.h"
#include "lumenis/model/sequence.h"
#include "lumenis/ui/composer.h"
#include "lumenis/ui/timeline.h"
#include "lumenis/ui/tool_windows.h"

#include "lumenis/core/timecode.h"

#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace lumenis::ui {

namespace {

// The file dialog and its Options: the file's details and the two track options (p.506).
MainWindow::InsertEditChoice askInsertEdit(QWidget* parent, const QString& suggested) {
    MainWindow::InsertEditChoice choice;
    const QString file = QFileDialog::getOpenFileName(parent, QObject::tr("Insert Edit Export"), suggested,
                                                      QObject::tr("MXF files (*.mxf)"));
    if (file.isEmpty()) return choice;
    QDialog dialog(parent);
    dialog.setWindowTitle(QObject::tr("Insert Edit Export"));
    auto* layout = new QVBoxLayout(&dialog);
    QString details = QDir::toNativeSeparators(file);
    if (const auto info = media::probe(file)) {
        if (const media::StreamInfo* v = info->firstVideo()) {
            details += QStringLiteral("\n") + QObject::tr("%1, %2 x %3").arg(v->codec).arg(v->width).arg(v->height);
        }
        int channels = 0;
        for (const media::StreamInfo* a : info->audio()) channels += a->channels;
        details += QStringLiteral("\n") + QObject::tr("%n audio channel(s)", "", channels);
        if (!info->startTimecode.isEmpty()) details += QStringLiteral("\n") + QObject::tr("Starts at %1").arg(info->startTimecode);
    }
    layout->addWidget(new QLabel(details));
    auto* selected = new QCheckBox(QObject::tr("Use Selected Tracks"));
    auto* inactive = new QCheckBox(QObject::tr("Include Inactive Audio Tracks"));
    layout->addWidget(selected);
    layout->addWidget(inactive);
    auto* buttons = new QDialogButtonBox;
    buttons->addButton(QObject::tr("Export"), QDialogButtonBox::AcceptRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) return choice;
    choice.file = file;
    choice.useSelectedTracks = selected->isChecked();
    choice.includeInactiveAudio = inactive->isChecked();
    return choice;
}

} // namespace

int MainWindow::insertEditExport() {
    const model::LoadedClip* loaded = composer_->state(MonitorId::Record).current();
    if (!project_ || !loaded || loaded->item.kind != model::BinItemKind::Sequence) {
        reportFailure(this, tr("Insert Edit Export: load the sequence into the Timeline first."));
        return 0;
    }
    const model::BinItem sequenceItem = loaded->item;
    const model::Sequence seq = model::Sequence::fromItem(sequenceItem);
    // "Place a mark In/Out and/or spanned markers around the sections to be replaced" (p.506).
    QList<std::pair<std::int64_t, std::int64_t>> ranges;
    if (loaded->in || loaded->out) {
        const std::int64_t in = loaded->in.value_or(0);
        const std::int64_t out = loaded->out ? *loaded->out + 1 : seq.duration();
        if (out > in) ranges << std::make_pair(in, out);
    }
    if (ranges.isEmpty()) {
        for (const model::Marker& m : model::markersOf(sequenceItem)) {
            if (m.isSpanned()) ranges << std::make_pair(m.frame, m.end());
        }
        std::sort(ranges.begin(), ranges.end());
    }
    if (ranges.isEmpty()) {
        reportFailure(this, tr("Insert Edit Export: mark an IN and an OUT point, or add spanned markers, around the sections "
                               "to replace."));
        return 0;
    }
    // "You are prompted to locate the .mxf file ... the default file name will be the file most recently exported of the
    // sequence" (p.506).
    const QString suggested = lastMxfExport_.value(sequenceItem.id);
    const InsertEditChoice choice = insertEditHook_ ? insertEditHook_(suggested) : askInsertEdit(this, suggested);
    if (choice.file.isEmpty()) return 0;
    const auto info = media::probe(choice.file);
    if (!info || !info->firstVideo() || !info->format.contains(QLatin1String("mxf"))) {
        reportFailure(this, tr("Insert Edit Export: %1 is not an MXF file with picture.").arg(QDir::toNativeSeparators(choice.file)));
        return 0;
    }
    // Where the file starts in the sequence: by their start timecodes.
    const TimecodeFormat format = model::timecodeFormatOf(sequenceItem);
    std::int64_t offset = 0;
    if (const auto tc = Timecode::parse(info->startTimecode.toStdString(), format); tc && !info->startTimecode.isEmpty()) {
        offset = tc->frameCount() - model::startFrameOf(sequenceItem);
    }
    // "Select between direct out audio and mixed audio ... Media Composer will attempt to determine if the original export
    // was done in direct out or by an audio mix, by comparing the tracks layout in the sequence to those in the existing
    // file" (p.506): as many channels as audio tracks could be either, so the user says; otherwise the channel count
    // names the mix.
    int channels = 0;
    for (const media::StreamInfo* a : info->audio()) channels += a->channels;
    int audioTracks = 0;
    for (const model::Track& t : seq.tracks()) {
        if (t.kind == model::TrackKind::Audio && (!t.inactive || choice.includeInactiveAudio)) ++audioTracks;
    }
    bool direct = false;
    QString layout = channels == 1 ? QStringLiteral("mono")
                     : channels == 6 ? QStringLiteral("5.1")
                     : channels == 8 ? QStringLiteral("7.1")
                                     : QStringLiteral("stereo");
    if (channels > 0 && channels == audioTracks) {
        if (insertEditAudioHook_) {
            direct = insertEditAudioHook_();
        } else {
            QMessageBox box(QMessageBox::Question, tr("Insert Edit Export"),
                            tr("Was the file's sound exported as direct out audio or as a mix?"), QMessageBox::NoButton, this);
            QPushButton* directButton = box.addButton(tr("Direct Out"), QMessageBox::AcceptRole);
            box.addButton(tr("Mixed"), QMessageBox::AcceptRole);
            box.exec();
            direct = box.clickedButton() == directButton;
        }
    } else if (channels != 0 && channels != 1 && channels != 2 && channels != 6 && channels != 8) {
        reportFailure(this, tr("Insert Edit Export: the file's %n audio channel(s) match neither the sequence's tracks nor a mix.", "",
                               channels));
        return 0;
    }
    int done = 0;
    for (const auto& [from, to] : ranges) {
        const QString temp = QDir(temporaryFolder()).filePath(QStringLiteral("cutthulhu-insert-%1.mxf").arg(QCoreApplication::applicationPid()));
        QJsonObject saved = exportOverride_;
        exportOverride_.insert(QStringLiteral("rangeStart"), static_cast<double>(from));
        exportOverride_.insert(QStringLiteral("rangeEnd"), static_cast<double>(to));
        exportOverride_.insert(QStringLiteral("useMarks"), false);
        exportOverride_.insert(QStringLiteral("useSelectedTracks"), choice.useSelectedTracks);
        exportOverride_.insert(QStringLiteral("includeInactiveAudio"), choice.includeInactiveAudio);
        exportOverride_.insert(QStringLiteral("mxfAudioFormat"), layout);
        exportOverride_.insert(QStringLiteral("directOut"), direct);
        QString why;
        const bool exported = exportMovieFile(sequenceItem, loaded->binId, temp, QStringLiteral("op1a"), &why);
        exportOverride_ = saved;
        if (!exported) {
            reportFailure(this, tr("Insert Edit Export: %1").arg(why));
            QFile::remove(temp);
            break;
        }
        const bool spliced = media::spliceMovieFrames(choice.file, temp, from - offset, &why);
        QFile::remove(temp);
        if (!spliced) {
            reportFailure(this, tr("Insert Edit Export: %1").arg(why));
            break;
        }
        ++done;
    }
    // Console only: how many sections were replaced.
    if (done > 0) ConsoleLog::instance().append(tr("Insert Edit Export: %n section(s) of %1 replaced.", "", done).arg(QDir::toNativeSeparators(choice.file)));
    return done;
}

} // namespace lumenis::ui
