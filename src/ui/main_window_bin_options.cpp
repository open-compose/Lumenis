// The bins' Left Lock and audio waveform thumbnails in the main window (2026.12 Editing Guide p.252-255, p.272-273;
// What's New 2026.12 p.9-12; Phase 15.1; docs/spec/bin-settings.md): Bin > Show/Hide Left Lock and Show/Hide Audio
// Waveform Thumbnails on the active bin, their menu text following it, the warning when the Interface setting's
// override wins, and the waveform pictures audio-only clips show in Frame and Script views, worked out by a waveform
// cache of the bins' own in the project's WaveformCache folder.
#include "lumenis/ui/main_window.h"

#include "lumenis/media/link.h"
#include "lumenis/media/waveform.h"
#include "lumenis/ui/bin_container.h"
#include "lumenis/ui/bin_view.h"
#include "lumenis/ui/command_registry.h"
#include "lumenis/ui/media_frames.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/tool_windows.h"

#include <QAction>
#include <QApplication>
#include <QPainter>
#include <QPalette>

namespace lumenis::ui {

namespace {

const QString kInterface = QStringLiteral("Interface");

// The picture while a waveform is worked out ("a grayscale placeholder is displayed", p.253), and for offline media
// in grey with "Audio Offline" (What's New 2026.12 p.10). The words are drawn in the palette's BrightText, as painted
// widgets' text is, so text-free screenshots leave them out.
QImage greyThumbnail(QSize size, bool offline) {
    QImage out(size, QImage::Format_RGB32);
    out.fill(QColor(0x3a, 0x3a, 0x3a));
    QPainter p(&out);
    p.setPen(QColor(0x5a, 0x5a, 0x5a));
    p.drawLine(0, size.height() / 2, size.width(), size.height() / 2);
    if (offline) {
        p.setPen(QApplication::palette().color(QPalette::BrightText));
        QFont f = QApplication::font();
        f.setPixelSize(std::max(8, size.height() / 7));
        p.setFont(f);
        p.drawText(QRect(QPoint(0, 0), size), Qt::AlignCenter, MainWindow::tr("Audio Offline"));
    }
    return out;
}

} // namespace

void MainWindow::setUpBinOptions() {
    // Worked out on the cache's thread; every open bin draws its thumbnails again when one is ready.
    binWaveforms_ = std::make_unique<media::WaveformCache>([this] {
        QMetaObject::invokeMethod(this, [this] { binContainer_->waveformsReady(); }, Qt::QueuedConnection);
    });
    BinAppearance::waveformPicture() = [this](const model::BinItem& item, QSize size) {
        return binWaveformPicture(item, size);
    };
    connect(binContainer_, &BinContainer::activeBinChanged, this, &MainWindow::updateBinOptionItems);
    connect(binContainer_, &BinContainer::activeDisplayChanged, this, &MainWindow::updateBinOptionItems);
    updateBinOptionItems();
}

void MainWindow::toggleBinOption(bool leftLock) {
    BinView* view = binContainer_->activeView();
    if (!view) return;
    const BinAppearance& look = BinAppearance::current();
    const QString item = leftLock ? (view->binShowsLeftLock() ? tr("Hide Left Lock") : tr("Show Left Lock"))
                                  : (view->binShowsWaveformThumbnails() ? tr("Hide Audio Waveform Thumbnails")
                                                                        : tr("Show Audio Waveform Thumbnails"));
    // "If the override option is enabled in the Interface settings, Show/Hide ... has no effect and Media Composer
    // displays a warning" (What's New 2026.12 p.10, p.12).
    if (leftLock ? look.leftLock.has_value() : look.waveformThumbnails.has_value()) {
        reportFailure(this, tr("%1: the Interface setting's \"%2\" is on, so it decides for every bin.")
                                .arg(item, leftLock ? tr("Override Left Lock for all Bins to be")
                                                    : tr("Override audio waveform for all Bins to be")));
        return;
    }
    if (leftLock) {
        view->setLeftLockShown(!view->binShowsLeftLock());
    } else {
        view->setWaveformThumbnailsShown(!view->binShowsWaveformThumbnails());
    }
    updateBinOptionItems();
}

void MainWindow::updateBinOptionItems() {
    BinView* view = binContainer_->activeView();
    QAction* lock = commands_.action(QStringLiteral("bin.left_lock"));
    QAction* waveforms = commands_.action(QStringLiteral("bin.waveform_thumbnails"));
    // "Show Left Lock (or Hide Left Lock)" as the bin shows it; "With the bin active in Text View" (p.273).
    lock->setText(view && view->binShowsLeftLock() ? tr("Hide Left Lock") : tr("Show Left Lock"));
    lock->setEnabled(view && view->mode() == model::BinViewMode::Text);
    waveforms->setText(view && view->binShowsWaveformThumbnails() ? tr("Hide Audio Waveform Thumbnails")
                                                                  : tr("Show Audio Waveform Thumbnails"));
    waveforms->setEnabled(view != nullptr);
}

std::optional<QImage> MainWindow::binWaveformPicture(const model::BinItem& item, QSize size) {
    // "Audio-only clips can display an audio waveform thumbnail instead of a representative video frame" (p.252).
    if (item.kind != model::BinItemKind::MasterClip && item.kind != model::BinItemKind::Subclip &&
        item.kind != model::BinItemKind::AudioClip) {
        return std::nullopt;
    }
    const auto link = media::linkOf(item);
    if (!link || link->videoStream >= 0 || link->channels <= 0) return std::nullopt;
    if (size.isEmpty()) return QImage();
    if (link->unlinked || (frames_ && frames_->isOffline(item))) return greyThumbnail(size, true);
    QList<std::shared_ptr<const media::Waveform>> channels;
    for (int track = 0; track < link->channels; ++track) {
        const auto channel = link->channelOf(track);
        if (!channel) continue;
        auto waveform = binWaveforms_->get({link->audioFile(track), channel->first, channel->second});
        if (!waveform) return greyThumbnail(size, false); // still being worked out
        channels << waveform;
    }
    // The whole clip: from its first file frame for its duration.
    const double start = static_cast<double>(link->first) / std::max(link->rate.toDouble(), 1.0);
    const double seconds = static_cast<double>(item.durationFrames) / std::max(item.editRate.toDouble(), 1.0);
    return media::waveformThumbnail(channels, start, seconds, size);
}

} // namespace lumenis::ui
