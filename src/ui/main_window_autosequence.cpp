// AutoSequence and Spot to Timecode in the main window (Editing Guide p.499-500; 2026.12 guide p.497-499; What's New
// 2026.12 p.14-15; Phase 15.2; docs/spec/autosequence.md): the commands with their dialogs, the dialogs' choices kept in
// the Timeline setting for Alt, the sequence AutoSequence makes in the active bin, and the clips Spot to Timecode takes
// from the bin or the Source monitor for Timeline::spotClips.
#include "lumenis/ui/main_window.h"

#include "lumenis/core/timecode.h"
#include "lumenis/model/auto_sequence.h"
#include "lumenis/model/sequence.h"
#include "lumenis/ui/autosequence_dialogs.h"
#include "lumenis/ui/bin_container.h"
#include "lumenis/ui/bin_view.h"
#include "lumenis/ui/composer.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/timeline.h"
#include "lumenis/ui/tool_windows.h"

#include <QDateTime>

namespace lumenis::ui {

namespace {

const QString kTimeline = QStringLiteral("Timeline");

// "If some of the selected clips do not have the timecode you choose, Media Composer displays a message (for example,
// "Some clips selected don't have a valid Film TC. Those clips will be ignored.") and skips those clips" (What's New
// 2026.12 p.15).
void reportSkipped(QWidget* parent, const QStringList& skipped, const QString& heading, const QString& title) {
    if (skipped.isEmpty()) return;
    reportFailure(parent, QStringLiteral("%1: %2 (%3)")
                              .arg(title,
                                   MainWindow::tr("Some clips selected don't have a valid %1. Those clips will be ignored.").arg(heading),
                                   skipped.join(QStringLiteral(", "))));
}

} // namespace

model::AutoSequenceOptions MainWindow::autoSequenceOptions() const {
    using O = model::AutoSequenceOptions;
    const Settings& s = *settings_;
    O o;
    const QString using_ = s.text(kTimeline, QStringLiteral("autoSequenceUsing"));
    o.placeBy = using_ == QLatin1String("other")       ? O::Using::OtherTimecode
                : using_ == QLatin1String("sequenced") ? O::Using::Sequenced
                                                       : O::Using::StartTimecode;
    o.otherTimecode = s.text(kTimeline, QStringLiteral("autoSequenceOtherTc"));
    const QString order = s.text(kTimeline, QStringLiteral("autoSequenceOrder"));
    o.order = order == QLatin1String("nameAscending")    ? O::Order::NameAscending
              : order == QLatin1String("nameDescending") ? O::Order::NameDescending
                                                         : O::Order::Current;
    o.separateByCamera = s.flag(kTimeline, QStringLiteral("autoSequenceSeparateByCamera"));
    return o;
}

void MainWindow::setAutoSequenceOptions(const model::AutoSequenceOptions& options) {
    using O = model::AutoSequenceOptions;
    Settings& s = *settings_;
    s.setValue(kTimeline, QStringLiteral("autoSequenceUsing"),
               options.placeBy == O::Using::OtherTimecode ? QStringLiteral("other")
               : options.placeBy == O::Using::Sequenced   ? QStringLiteral("sequenced")
                                                          : QStringLiteral("start"));
    s.setValue(kTimeline, QStringLiteral("autoSequenceOtherTc"), options.otherTimecode);
    s.setValue(kTimeline, QStringLiteral("autoSequenceOrder"),
               options.order == O::Order::NameAscending    ? QStringLiteral("nameAscending")
               : options.order == O::Order::NameDescending ? QStringLiteral("nameDescending")
                                                           : QStringLiteral("current"));
    s.setValue(kTimeline, QStringLiteral("autoSequenceSeparateByCamera"), options.separateByCamera);
}

model::SpotOptions MainWindow::spotOptions() const {
    const Settings& s = *settings_;
    model::SpotOptions o;
    if (s.text(kTimeline, QStringLiteral("spotUsing")) == QLatin1String("other")) {
        o.timecode = s.text(kTimeline, QStringLiteral("spotOtherTc"));
    }
    o.separateByCamera = s.flag(kTimeline, QStringLiteral("spotSeparateByCamera"));
    o.newTracks = s.flag(kTimeline, QStringLiteral("spotNewTracks"));
    return o;
}

void MainWindow::setSpotOptions(const model::SpotOptions& options) {
    Settings& s = *settings_;
    const bool other = options.timecode != QLatin1String("Start");
    s.setValue(kTimeline, QStringLiteral("spotUsing"), other ? QStringLiteral("other") : QStringLiteral("start"));
    if (other) s.setValue(kTimeline, QStringLiteral("spotOtherTc"), options.timecode);
    s.setValue(kTimeline, QStringLiteral("spotSeparateByCamera"), options.separateByCamera);
    s.setValue(kTimeline, QStringLiteral("spotNewTracks"), options.newTracks);
}

void MainWindow::runAutoSequence(bool bypass) {
    model::AutoSequenceOptions options = autoSequenceOptions();
    if (bypass) {
        // "Press and hold the Alt ... key while you select Bin > AutoSequence to build a sequence without filler" (p.499).
        options.noFiller = true;
    } else {
        AutoSequenceDialog dialog(this);
        dialog.setOptions(options);
        const bool ok = sequenceDialogHook_ ? sequenceDialogHook_(dialog) : dialog.exec() == QDialog::Accepted;
        if (!ok) return;
        options = dialog.options();
        setAutoSequenceOptions(options);
    }
    QString error;
    if (autoSequence(options, &error).isEmpty() && !error.isEmpty()) reportFailure(this, tr("AutoSequence") + QStringLiteral(": ") + error);
}

void MainWindow::runSpotToTimecode(bool fromSourceMonitor, bool bypass) {
    model::SpotOptions options = spotOptions();
    if (bypass) {
        // "When holding the Option (macOS) or Alt (Windows) modifier key while using Spot to Timecode, track selection is
        // avoided and material is always added to new tracks" (2026.12 guide p.497).
        options.newTracks = true;
    } else {
        SpotToTimecodeDialog dialog(this);
        dialog.setOptions(options);
        const bool ok = sequenceDialogHook_ ? sequenceDialogHook_(dialog) : dialog.exec() == QDialog::Accepted;
        if (!ok) return;
        options = dialog.options();
        setSpotOptions(options);
    }
    QString error;
    if (!spotToTimecode(fromSourceMonitor, options, &error) && !error.isEmpty()) {
        reportFailure(this, tr("Spot to Timecode") + QStringLiteral(": ") + error);
    }
}

bool MainWindow::spotToTimecode(bool fromSourceMonitor, const model::SpotOptions& options, QString* error) {
    auto fail = [error](const QString& text) {
        if (error) *error = text;
        return false;
    };
    QList<model::SpotSource> sources;
    if (fromSourceMonitor) {
        // "Source In and Out Marks ... will be respected when using Spot to Timecode from the Source monitor" (p.497).
        const model::MonitorState& state = composer_->state(MonitorId::Source);
        const model::LoadedClip* clip = state.current();
        if (!clip) return fail(tr("Load a clip into the Source monitor first."));
        model::SpotSource s{clip->item, clip->binId, 0, -1};
        if (state.in()) s.in = *state.in();
        if (state.out()) s.out = *state.out() + 1;
        sources << s;
    } else {
        // "When using Spot to Timecode from the bin, Source In and Out Marks will be ignored" (p.497).
        BinView* view = binContainer_->activeView();
        if (!view || view->selectedIds().isEmpty()) return fail(tr("Select clips in a bin first."));
        BinDocument& doc = view->document();
        const QStringList selected = view->selectedIds();
        for (const QString& id : view->visibleIds()) {
            if (const model::BinItem* item = selected.contains(id) ? doc.bin().item(id) : nullptr) {
                sources << model::SpotSource{*item, doc.nodeId(), 0, -1};
            }
        }
    }
    const model::SpotResult result = timeline_->spotClips(sources, options);
    if (!result.ok()) return fail(result.error);
    reportSkipped(this, result.skipped, options.timecode, tr("Spot to Timecode"));
    return true;
}

QString MainWindow::autoSequence(const model::AutoSequenceOptions& options, QString* error) {
    auto fail = [error](const QString& text) {
        if (error) *error = text;
        return QString();
    };
    BinView* view = binContainer_->activeView();
    if (!view || view->selectedIds().isEmpty()) return fail(tr("Select clips in a bin first."));
    BinDocument& doc = view->document();
    if (doc.isReadOnly()) return fail(tr("The bin is locked by another user."));
    const QStringList selected = view->selectedIds();
    QList<model::BinItem> clips;
    for (const QString& id : view->visibleIds()) {
        if (const model::BinItem* item = selected.contains(id) ? doc.bin().item(id) : nullptr) clips << *item;
    }
    const model::AutoSequenceResult result = model::autoSequence(clips, doc.nodeId(), options);
    if (!result.ok()) return fail(result.error);
    reportSkipped(this, result.skipped, options.otherTimecode, tr("AutoSequence"));
    const model::BinItem* first = nullptr;
    for (const model::BinItem& c : clips) {
        if (c.durationFrames > 0 && c.kind != model::BinItemKind::Sequence) {
            first = &c;
            break;
        }
    }
    const Rational rate = first ? first->editRate : Rational(25);
    const TimecodeFormat format = TimecodeFormat::forRate(rate, first && model::isDropFrame(*first));
    model::BinItem item = model::newSequence(doc.bin(), rate, QDateTime::currentDateTimeUtc(),
                                             QString::fromStdString(Timecode(result.start, format).toString()));
    // "The same name as the tape name ... or the same name as the source file name ... with a .xx (.01,
    // .02, .03) extension" (p.500).
    QStringList names;
    for (const model::BinItem& i : doc.bin().items) names << i.name;
    for (int n = 1;; ++n) {
        item.name = QStringLiteral("%1.%2").arg(result.name).arg(n, 2, 10, QLatin1Char('0'));
        if (!names.contains(item.name)) break;
    }
    result.sequence.storeIn(item);
    doc.addItem(item);
    view->selectIds({item.id});
    // "The new sequence appears in the Record monitor and in the Timeline" (p.500).
    composer_->load(MonitorId::Record, doc.nodeId(), item);
    return item.id;
}

} // namespace lumenis::ui
