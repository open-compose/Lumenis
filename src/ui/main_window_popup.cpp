// Pop-up monitors in the main window (lumenis/ui/popup_monitor.h; Editing Guide p.379, p.381, p.393-394, p.480, p.495,
// p.1153): opening them from bins and Tools > Clipboard Monitor, their pictures and sound, Gang with the Record monitor,
// and Windows > Close All But Active.
#include "lumenis/ui/main_window.h"

#include "lumenis/media/compositor.h"
#include "lumenis/media/link.h"
#include "lumenis/model/frame_flex.h"
#include "lumenis/model/color_adapter.h"
#include "lumenis/ui/media_frames.h"
#include "lumenis/media/playback.h"
#include "lumenis/model/sync_clips.h"
#include "lumenis/ui/bin_container.h"
#include "lumenis/ui/composer.h"
#include "lumenis/ui/command_registry.h"
#include "lumenis/ui/keyboard_map.h"
#include "lumenis/ui/popup_monitor.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/timeline.h"
#include "lumenis/ui/tool_windows.h"

#include <QApplication>
#include <QScreen>

namespace lumenis::ui {

PopUpMonitor* MainWindow::openPopUpMonitor(const QString& binId, const model::BinItem& item) {
    PopUpMonitor::Hooks hooks;
    hooks.picture = [this](const model::LoadedClip& clip, std::int64_t frame, QSize size) { return popUpPicture(clip, frame, size); };
    hooks.startSound = [this](const model::LoadedClip& clip, std::int64_t frame, int speed) {
        return startPopUpSound(clip, frame, speed);
    };
    hooks.stopSound = [this] { audio_->stop(); };
    hooks.soundClock = [this]() -> std::optional<double> {
        if (!audio_->isPlaying()) return std::nullopt;
        return static_cast<double>(audio_->clock()) * audio_->speed() / media::kPlaybackRate;
    };
    hooks.commandForKey = [this](const QKeySequence& key) { return keyboard_->commandFor(key); };
    auto* monitor = new PopUpMonitor(std::move(hooks), this);
    monitor->setAspect(composer_->aspectRatio().toDouble());
    monitor->setSourceColors(composer_->sourceRecordColors());
    monitor->load(binId, item);
    popUps_ << monitor;
    // Pop-up monitors take turns with the Composer for the one sound output: one starting stops the others.
    connect(monitor, &PopUpMonitor::playStarted, this, [this, monitor] {
        if (composer_->isPlaying()) composer_->stop();
        for (PopUpMonitor* other : popUpMonitors())
            if (other != monitor) other->stop();
    });
    connect(monitor, &PopUpMonitor::activated, this, [this, monitor] { activePopUp_ = monitor; });
    connect(monitor, &PopUpMonitor::moved, this, [this, monitor](std::int64_t frames) { popUpMoved(monitor, frames); });
    // A mapped command it does not carry out (Splice-in ...) goes to the menus' handler.
    connect(monitor, &PopUpMonitor::commandRequested, this, [this](const QString& id) {
        if (QAction* a = commands_.action(id)) a->trigger();
    });
    connect(monitor, &QObject::destroyed, this, [this, monitor] {
        popUps_.removeAll(monitor);
        if (activePopUp_ == monitor) activePopUp_ = nullptr;
    });
    // A new monitor opens a little below and right of the last one (ours), on the screen.
    const QPoint at = popUps_.size() > 1 && popUps_.at(popUps_.size() - 2)
                          ? popUps_.at(popUps_.size() - 2)->pos() + QPoint(24, 24)
                          : mapToGlobal(QPoint(width() / 3, height() / 4));
    monitor->move(at);
    monitor->show();
    monitor->raise();
    monitor->activateWindow();
    activePopUp_ = monitor;
    return monitor;
}

QList<PopUpMonitor*> MainWindow::popUpMonitors() const {
    QList<PopUpMonitor*> out;
    for (const QPointer<PopUpMonitor>& p : popUps_)
        if (p) out << p;
    return out;
}

// The picture of a pop-up monitor's clip: a sequence (or a title, or a synced subclip) composited from all its video
// tracks, a clip's own frame through its adapters, as the Source monitor shows them.
QImage MainWindow::popUpPicture(const model::LoadedClip& loaded, std::int64_t at, QSize size) {
    if (const auto composed = model::composedSequence(loaded.item)) {
        model::Sequence seq = *composed;
        media::Composition c;
        c.sequence = &seq;
        for (const model::Track& t : seq.tracks())
            if (t.kind == model::TrackKind::Video) c.tracks << t.name();
        c.size = size;
        fillComposition(c, loaded);
        c.effects = true;
        return media::composeImage(c, at);
    }
    if (auto field = motionFieldFrame(loaded.item, at, size)) return *field;
    const auto shown = frameOfItem(loaded.item, at);
    if (!shown) return {};
    const auto& [item, frame] = *shown;
    if (frames_->isOffline(playedClip(item))) return {};
    return adaptedFrame(item, frame, size, model::spatialAdapterOf(item), model::colorAdapterOf(item));
}

// A pop-up monitor's sound, as startSound() plays a monitor's: up to three times normal speed either way (p.675).
bool MainWindow::startPopUpSound(const model::LoadedClip& loaded, std::int64_t frame, int speed) {
    if (composer_->isPlaying()) composer_->stop();
    audio_->stop();
    scrubbing_ = false;
    playingTone_ = false;
    if (speed == 0 || std::abs(speed) > 3) return false;
    std::function<bool(const QString&)> monitored;
    if (loaded.item.kind == model::BinItemKind::Sequence) monitored = [this](const QString& track) { return isHeard(track); };
    auto pieces = soundOf(loaded, monitored);
    if (pieces.empty()) return false;
    media::AudioPlayer::PlayOptions options;
    options.speed = speed;
    options.bufferFrames = settings_->number(QStringLiteral("Audio"), QStringLiteral("playBuffer"));
    options.pitchCorrect = settings_->flag(QStringLiteral("Audio"), QStringLiteral("pitchCorrection"));
    return audio_->start(mixOf(loaded, std::move(pieces)), media::framesToSamples(frame, loaded.item.editRate), options);
}

// Gang (p.495): "You can gang the Source monitor and any number of pop-up monitors with the Record monitor ... As you
// move through footage in one monitor, the footage in all other monitors freezes. The footage is updated when the play
// stops." A ganged pop-up monitor that moved moves the Record monitor (and with it a ganged Source monitor) and the other
// ganged pop-up monitors by as many frames.
void MainWindow::popUpMoved(PopUpMonitor* monitor, std::int64_t frames) {
    if (!monitor->isGanged() || frames == 0 || followingGang_) return;
    followingGang_ = true;
    for (PopUpMonitor* other : popUpMonitors())
        if (other != monitor && other->isGanged()) other->followGang(frames);
    const model::MonitorState& record = composer_->state(MonitorId::Record);
    if (!record.isEmpty()) composer_->moveTo(MonitorId::Record, record.position() + frames);
    gangRecord_ = {record.isEmpty() ? QString() : record.current()->item.id, record.position()};
    followingGang_ = false;
}

// The Record monitor moved (Composer::changed, when it is not playing): ganged pop-up monitors follow by as many frames.
// A different sequence loaded is not a move.
void MainWindow::followRecordWithPopUps() {
    if (composer_->isPlaying() || followingGang_) return;
    const model::MonitorState& record = composer_->state(MonitorId::Record);
    const QString id = record.isEmpty() ? QString() : record.current()->item.id;
    const std::int64_t at = record.position();
    const auto [lastId, lastAt] = gangRecord_;
    gangRecord_ = {id, at};
    if (id.isEmpty() || id != lastId || at == lastAt) return;
    followingGang_ = true;
    for (PopUpMonitor* p : popUpMonitors())
        if (p->isGanged()) p->followGang(at - lastAt);
    followingGang_ = false;
}

// Tools > Clipboard Monitor (p.480): "Open the Clipboard as a pop-up monitor".
bool MainWindow::openClipboardMonitor() {
    const std::optional<model::BinItem>& clipboard = timeline_->clipboard();
    if (!clipboard) {
        reportFailure(this, tr("Clipboard Monitor: the Clipboard is empty."));
        return false;
    }
    model::BinItem clip = *clipboard;
    clip.id = QStringLiteral("clipboard-") + model::newItemId();
    clip.name = tr("Clipboard Contents");
    openPopUpMonitor(QString(), clip);
    return true;
}

// Windows > Close All But Active (p.296): "To close all but active bins, scripts, and pop-up monitors". The active
// pop-up monitor stays when it is the active window (the command given by its key there).
void MainWindow::closeAllButActive() {
    binContainer_->closeAllBinsButActive();
    for (PopUpMonitor* p : popUpMonitors())
        if (p != QApplication::activeWindow()) p->close();
}

} // namespace lumenis::ui
