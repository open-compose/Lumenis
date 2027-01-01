// Capture from tape (ROADMAP 16.5; docs/spec/capture.md; Editing Guide ch.7-8, p.131-199): the Capture tool's captures and
// logged clips into the active bin, Clip > Batch Capture of logged clips and sequences from the tapes in the play decks,
// and Clip > Decompose. The decks come from every ext::CaptureDeckProvider (the folder tapes of 7.3a built in); the
// frames go through media::captureClip into managed media at the Media Creation setting's Capture resolution and drives.
#include "lumenis/ui/main_window.h"

#include "lumenis/media/capture.h"
#include "lumenis/media/video_input.h"
#include "lumenis/ext/video_input.h"
#include "lumenis/media/link.h"
#include "lumenis/media/managed.h"
#include "lumenis/model/capture_log.h"
#include "lumenis/model/group_clip.h"
#include "lumenis/model/sequence.h"
#include "lumenis/ui/bin_container.h"
#include "lumenis/ui/bin_view.h"
#include "lumenis/ui/capture_dialogs.h"
#include "lumenis/ui/capture_tool.h"
#include "lumenis/ui/deck_controller.h"
#include "lumenis/ui/video_input_tool.h"
#include "lumenis/ui/video_output_tool.h"
#include "lumenis/ext/video_output.h"
#include "lumenis/core/timecode.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/panels.h"
#include "lumenis/ui/composer.h"
#include "lumenis/ui/media_frames.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/tool_windows.h"

#include <QApplication>
#include <QInputDialog>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSaveFile>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSet>

#include <algorithm>
#include <map>

namespace lumenis::ui {

namespace {

// A unique name in the bin: `base`.01, .02 ...
QString numberedName(const model::Bin& bin, const QString& base) {
    QSet<QString> names;
    for (const model::BinItem& i : bin.items) names.insert(i.name);
    for (int n = 1;; ++n) {
        const QString name = QStringLiteral("%1.%2").arg(base).arg(n, 2, 10, QLatin1Char('0'));
        if (!names.contains(name)) return name;
    }
}

} // namespace

// The bin new clips go to: the active one; without one, a new bin ("If you do not select a bin ...", p.226).
BinDocument* MainWindow::captureBin() {
    if (!binContainer_) return nullptr;
    if (BinView* view = binContainer_->activeView()) return &view->document();
    const QString id = binContainer_->newBin();
    return binContainer_->openBin(id);
}

void MainWindow::openCaptureTool() {
    if (!project_) {
        QApplication::beep();
        return;
    }
    captureTool_->setDecks(providers_.usable<ext::CaptureDeckProvider>());
    // The Resolution menu and target drives start from the Media Creation setting's Capture tab (p.150, p.1207).
    const media::MediaCreation c = mediaCreation(QStringLiteral("capture"));
    QList<QPair<QString, QString>> resolutions;
    for (const media::Resolution& r : media::resolutions()) resolutions << qMakePair(r.id, r.name);
    captureTool_->setResolutions(resolutions, c.resolution.id);
    QStringList drives;
    for (const media::MediaDrive& d : media::mediaDrives()) drives << d.root;
    for (const QString& d : {c.videoDrive, c.audioDrive}) {
        if (!d.isEmpty() && !drives.contains(d)) drives << d;
    }
    captureTool_->setDrives(drives, c.videoDrive, c.audioDrive,
                            settings_->flag(QStringLiteral("Media Creation"), QStringLiteral("captureDualDrives")));
    // The Select Tape dialog lists the project's tapes (p.147): those the open bins' clips name.
    QStringList tapes;
    for (BinDocument* doc : binContainer_->openDocuments()) {
        for (const model::BinItem& i : doc->bin().items) {
            const QString t = i.fields.value(QStringLiteral("Tape"));
            if (!t.isEmpty() && !tapes.contains(t)) tapes << t;
        }
    }
    tapes.sort();
    captureTool_->setKnownTapes(tapes);
    showTool(QStringLiteral("Capture"));
}

std::optional<model::BinItem> MainWindow::captureFromTool() {
    ext::DeckPlayback* deck = captureTool_->deck();
    if (!deck || captureTool_->tapeName().isEmpty()) {
        reportFailure(this, tr("Capture: there is no tape in a deck. Choose a deck and its tape in the Capture tool."));
        return std::nullopt;
    }
    BinDocument* doc = captureBin();
    if (!doc) return std::nullopt;
    const ext::DeckTape tape = deck->tape();
    // Both marks, one mark, or none: "Mark an IN point and click the Record button to begin capturing. Then, click the
    // Record button again to stop" (p.171); without an OUT the capture runs to the end of the tape or until stopped.
    const std::int64_t in = captureTool_->markIn().value_or(captureTool_->position());
    const bool onTheFly = !captureTool_->markOut();
    const std::int64_t out = captureTool_->markOut().value_or(std::max(tape.end - 1, in));
    media::CaptureRequest request;
    request.name = captureTool_->clipName().isEmpty() ? numberedName(doc->bin(), captureTool_->tapeName()) : captureTool_->clipName();
    request.comment = captureTool_->comment();
    request.in = in;
    request.out = out;
    request.video = captureTool_->videoSelected();
    request.audio = captureTool_->audioSelected();
    request.keepOnCancel = onTheFly;
    request.adjust = videoInputAdjust(videoInputLevels_);
    // Enable Confidence View: "Displays the video in the client monitor while you are capturing. Deselect this option for
    // better performance" (p.1224).
    const bool confidence = settings_->flag(QStringLiteral("Video Display"), QStringLiteral("confidenceView"));
    request.progress = [&, confidence](double part) {
        const std::int64_t at = in + static_cast<std::int64_t>(part * static_cast<double>(out - in));
        if (confidence) {
            captureTool_->showFrame(at);
            if (ext::VideoOutputSession* session = videoOutput_->session()) {
                const QImage frame = captureTool_->currentFrame().convertToFormat(QImage::Format_RGBA8888);
                if (!frame.isNull()) session->showFrame(frame.constBits(), frame.width(), frame.height(), static_cast<int>(frame.bytesPerLine()));
            }
        }
        QCoreApplication::processEvents();
        return !captureTool_->stopRequested();
    };
    media::MediaCreation creation = mediaCreation(QStringLiteral("capture"));
    if (const media::Resolution* r = media::findResolution(captureTool_->resolution())) creation.resolution = *r;
    if (!captureTool_->videoDrive().isEmpty()) creation.videoDrive = captureTool_->videoDrive();
    if (!captureTool_->audioDrive().isEmpty()) creation.audioDrive = captureTool_->audioDrive();
    captureTool_->setCapturing(true);
    captureTool_->setMessage(tr("Capturing %1 from %2").arg(request.name, captureTool_->tapeName()));
    QString error;
    // The Select Tape dialog's name is the one the clip keeps (p.147).
    auto clip = media::captureClip(*deck, request, creation, &error);
    captureTool_->setCapturing(false);
    if (!clip) {
        captureTool_->setMessage(error);
        reportFailure(this, tr("Capture: %1").arg(error));
        return std::nullopt;
    }
    clip->fields.insert(QStringLiteral("Tape"), captureTool_->tapeName());
    for (model::ClipSource& s : clip->sources) {
        if (s.kind == model::ClipSource::Kind::Tape) s.name = captureTool_->tapeName();
    }
    doc->addItem(*clip);
    captureTool_->setMessage(tr("Captured %1.").arg(clip->name));
    captureTool_->setClipName({});
    captureTool_->setComment({});
    captureTool_->setMarkIn(std::nullopt);
    captureTool_->setMarkOut(std::nullopt);
    loadMediaDatabase();
    return clip;
}

// Log mode (p.168): a logged clip from the marks, offline until Batch Capture.
std::optional<model::BinItem> MainWindow::logFromTool() {
    if (captureTool_->tapeName().isEmpty()) {
        reportFailure(this, tr("Log: choose a tape first (the Source Tape Display button)."));
        return std::nullopt;
    }
    if (!captureTool_->markIn() || !captureTool_->markOut()) {
        reportFailure(this, tr("Log: mark an IN and an OUT point (or an IN point and a duration) to log a clip."));
        return std::nullopt;
    }
    BinDocument* doc = captureBin();
    if (!doc) return std::nullopt;
    const ext::DeckTape tape = captureTool_->deck() ? captureTool_->deck()->tape() : ext::DeckTape{};
    const Rational rate = captureTool_->deck() ? Rational(tape.rateNum, std::max(tape.rateDen, 1)) : project_->settings.format.editRate;
    const QString name = captureTool_->clipName().isEmpty() ? numberedName(doc->bin(), captureTool_->tapeName()) : captureTool_->clipName();
    const model::BinItem clip = model::loggedClip(name, captureTool_->tapeName(), *captureTool_->markIn(),
                                                  *captureTool_->markOut() - *captureTool_->markIn() + 1, rate,
                                                  captureTool_->dropFrame(), captureTool_->videoSelected(),
                                                  static_cast<int>(captureTool_->audioSelected().size()), captureTool_->comment());
    doc->addItem(clip);
    captureTool_->setMessage(tr("Logged %1.").arg(clip.name));
    captureTool_->setClipName({});
    captureTool_->setComment({});
    captureTool_->setMarkIn(std::nullopt);
    captureTool_->setMarkOut(std::nullopt);
    return clip;
}

// ---------------------------------------------------------------- Video Input tool (p.161-167, p.1225)

std::function<QImage(const QImage&)> MainWindow::videoInputAdjust(const model::VideoInputLevels& levels) const {
    if (cardTakesLevels_ || levels.isIdentity()) return {};
    return [levels](const QImage& frame) { return media::applyVideoInput(frame, levels); };
}

void MainWindow::useVideoInputLevels(const model::VideoInputLevels& levels) {
    videoInputLevels_ = levels;
    if (videoInput_->levels() != levels) videoInput_->setLevels(levels);
    // A card applies them as it digitises; otherwise they are applied to the frames.
    ext::VideoInputLevels card;
    card.input = levels.input.toStdString();
    for (auto it = levels.values.constBegin(); it != levels.values.constEnd(); ++it) card.values[it.key().toStdString()] = it.value().toDouble();
    card.bars100 = levels.bars100;
    card.consumer = levels.consumer;
    cardTakesLevels_ = false;
    for (const auto& provider : providers_.usable<ext::VideoInputProvider>()) cardTakesLevels_ = provider->setLevels(card) || cardTakesLevels_;
    captureTool_->setPictureAdjust(videoInputAdjust(levels));
}

std::optional<model::VideoInputLevels> MainWindow::savedVideoInput(const QString& tape) const {
    if (!project_ || tape.isEmpty()) return std::nullopt;
    QFile f(QDir(project_->folder).filePath(QStringLiteral("VideoInput.json")));
    if (!f.open(QIODevice::ReadOnly)) return std::nullopt;
    const QJsonObject tapes = QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("tapes")).toObject();
    if (!tapes.contains(tape)) return std::nullopt;
    model::VideoInputLevels l = model::VideoInputLevels::fromJson(tapes.value(tape).toObject());
    // "Video Input settings do not restore the source format" (p.166): the project's stays.
    l.input = videoInputLevels_.input;
    return l;
}

void MainWindow::saveVideoInput(const QString& tape, const model::VideoInputLevels& levels) {
    if (!project_ || tape.isEmpty()) return;
    const QString path = QDir(project_->folder).filePath(QStringLiteral("VideoInput.json"));
    QJsonObject doc;
    if (QFile f(path); f.open(QIODevice::ReadOnly)) doc = QJsonDocument::fromJson(f.readAll()).object();
    QJsonObject tapes = doc.value(QStringLiteral("tapes")).toObject();
    tapes.insert(tape, levels.toJson());
    doc.insert(QStringLiteral("tapes"), tapes);
    doc.insert(QStringLiteral("input"), levels.input);
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        reportFailure(this, tr("Video Input: the settings for %1 cannot be saved in the project.").arg(tape));
        return;
    }
    out.write(QJsonDocument(doc).toJson());
    if (!out.commit()) reportFailure(this, tr("Video Input: the settings for %1 cannot be saved in the project.").arg(tape));
}

void MainWindow::openVideoInputTool() {
    if (!project_) {
        QApplication::beep();
        return;
    }
    const auto& f = project_->settings.format;
    const double fps = f.editRate.toDouble();
    const bool pal = std::abs(fps - 25.0) < 0.01 || std::abs(fps - 50.0) < 0.01;
    videoInput_->setFormat(f.height > 576, pal);
    // The project's input: from VideoInput.json once saved.
    if (QFile file(QDir(project_->folder).filePath(QStringLiteral("VideoInput.json"))); file.open(QIODevice::ReadOnly)) {
        const QString input = QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("input")).toString();
        if (!input.isEmpty() && videoInputLevels_.input != input && videoInputLevels_.values.isEmpty()) videoInputLevels_.input = input;
    }
    const QString tape = captureTool_->tapeName();
    const auto saved = savedVideoInput(tape);
    useVideoInputLevels(saved ? *saved : videoInputLevels_);
    videoInput_->setLevels(videoInputLevels_);
    videoInput_->setTape(tape);
    videoInput_->setFrame(captureTool_->currentFrame());
    showTool(QStringLiteral("VideoInput"));
}

// ---------------------------------------------------------------- The client monitor (16.5c)

QImage MainWindow::sendClientMonitor() {
    if (!project_ || !videoOutput_) return {};
    // The device opens with the Video Output tool, or here the first time there is something to show.
    if (!videoOutput_->isAvailable() && !outputLooked_) {
        outputLooked_ = true;
        const auto providers = providers_.usable<ext::VideoOutputProvider>();
        if (!providers.empty()) videoOutput_->setDevices(providers);
    }
    ext::VideoOutputSession* session = videoOutput_->session();
    if (!session) return {};
    const QSize size(project_->settings.format.width, project_->settings.format.height);
    MonitorId monitor = composer_->activeMonitor();
    QImage frame;
    if (composer_->multiCameraMode() && monitor == MonitorId::Source) {
        // "Off: Disables the client monitor during playback of group clips ... Quad or Nine Split: Allows the client
        // monitor to display group clips ... Linecut: ... a playback of the edited multicamera sequence" (p.1161).
        const QString mode = settings_->text(QStringLiteral("Composer"), QStringLiteral("clientMonitor"));
        if (mode == QLatin1String("split")) frame = multiCamPicture(size, nullptr);
        else if (mode == QLatin1String("linecut")) {
            monitor = MonitorId::Record;
            frame = composer_->picture(MonitorId::Record, size);
        } else if (composer_->isPlaying()) {
            return {};
        } else {
            frame = composer_->picture(monitor, size);
        }
    } else {
        frame = composer_->picture(monitor, size);
    }
    if (frame.isNull()) return {};
    // Generate LTC on Playback: the Record monitor's sequence timecode with each frame; "Playback from the Source monitor
    // ... is not affected by this setting" (p.1192).
    if (auto* ancillary = dynamic_cast<ext::VideoOutputAncillary*>(session)) {
        const model::LoadedClip* record = composer_->state(MonitorId::Record).current();
        if (settings_->flag(QStringLiteral("General"), QStringLiteral("generateLtc")) && monitor == MonitorId::Record && record) {
            const TimecodeFormat f = model::timecodeFormatOf(record->item);
            const Timecode tc(model::startFrameOf(record->item) + composer_->state(MonitorId::Record).position(), f);
            ancillary->setTimecode(tc.toString(), project_->settings.format.scan == ScanMode::Interlaced);
        } else {
            ancillary->clearTimecode();
        }
    }
    const QImage rgba = frame.convertToFormat(QImage::Format_RGBA8888);
    session->showFrame(rgba.constBits(), rgba.width(), rgba.height(), static_cast<int>(rgba.bytesPerLine()));
    return rgba;
}

// ---------------------------------------------------------------- Deck Controller (p.94-95)

DeckController* MainWindow::newDeckController() {
    auto* controller = new DeckController(this);
    controller->setAttribute(Qt::WA_DeleteOnClose);
    controller->setDecks(providers_.usable<ext::CaptureDeckProvider>());
    connect(controller, &DeckController::checkDecksRequested, this,
            [this, controller] { controller->setDecks(providers_.usable<ext::CaptureDeckProvider>()); });
    deckControllers_ << controller;
    controller->setGeometry(fitOnScreen(QRect(geometry().center() - QPoint(220, 60), QSize(440, 120))));
    controller->show();
    keepOnScreen(controller);
    return controller;
}

QList<DeckController*> MainWindow::deckControllers() const {
    QList<DeckController*> out;
    for (const QPointer<DeckController>& c : deckControllers_) {
        if (c) out << c.data();
    }
    return out;
}

// ---------------------------------------------------------------- Modify Pulldown Phase (p.127, p.209-210)

int MainWindow::modifyPulldownPhase() {
    BinView* view = binContainer_ ? binContainer_->activeView() : nullptr;
    if (!view || view->selectedIds().isEmpty()) {
        QApplication::beep();
        return 0;
    }
    // "Select the correct pulldown phase for timecodes ending in 0 or 5" (p.127).
    QChar zero = QLatin1Char('A');
    if (pulldownPhaseHook_) {
        zero = pulldownPhaseHook_();
    } else {
        bool ok = false;
        const QString chosen = QInputDialog::getItem(this, tr("Modify Pulldown Phase"), tr("Pulldown phase of timecodes ending in 0 or 5:"),
                                                     {QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("X"), QStringLiteral("C"),
                                                      QStringLiteral("D")},
                                                     0, false, &ok);
        if (!ok || chosen.isEmpty()) return 0;
        zero = chosen.at(0);
    }
    if (zero.isNull()) return 0;
    const QString binId = view->document().nodeId();
    int changed = 0;
    QStringList refused;
    for (const QString& id : view->selectedIds()) {
        const model::BinItem* stored = view->document().bin().item(id);
        if (!stored || (stored->kind != model::BinItemKind::MasterClip && stored->kind != model::BinItemKind::Subclip)) continue;
        // "If you want to modify the pulldown phase after you capture, you must first unlink the clips" (p.127).
        if (media::isLinked(*stored) && !frames_->isOffline(*stored)) {
            refused << stored->name;
            continue;
        }
        model::BinItem clip = *stored;
        if (!model::setPulldownPhase(clip, zero)) {
            refused << stored->name;
            continue;
        }
        storeClip(binId, clip);
        ++changed;
    }
    if (!refused.isEmpty()) {
        reportFailure(this, tr("Modify Pulldown Phase: %1 left as they were: clips with media must be unlinked first (Clip > Modify > "
                               "Unlink Media), and a clip needs a 30 fps start timecode not on an X frame.")
                                .arg(refused.join(QStringLiteral(", "))));
    }
    return changed;
}

// ---------------------------------------------------------------- Decompose (p.185-186)

int MainWindow::decomposeSelection() {
    BinView* view = binContainer_ ? binContainer_->activeView() : nullptr;
    if (!view || !project_) {
        QApplication::beep();
        return 0;
    }
    QStringList sequences;
    for (const QString& id : view->selectedIds()) {
        const model::BinItem* item = view->document().bin().item(id);
        if (item && item->kind == model::BinItemKind::Sequence) sequences << id;
    }
    if (sequences.isEmpty()) {
        reportFailure(this, tr("Decompose: select one or more sequences in the bin."));
        return 0;
    }
    DecomposeDialog dialog(this);
    const bool go = decomposeHook_ ? decomposeHook_(dialog) : dialog.exec() == QDialog::Accepted;
    if (!go) return 0;
    return runDecompose(view->document().nodeId(), sequences, dialog.options());
}

int MainWindow::runDecompose(const QString& binId, const QStringList& sequenceIds, const DecomposeDialog::Options& options) {
    BinDocument* doc = binContainer_->document(binId);
    if (!doc) return 0;
    int made = 0;
    const auto lookup = [this](const QString& b, const QString& c) { return composer_->resolve(b, c); };
    const auto online = [this](const model::BinItem& clip) { return media::isLinked(clip) && !frames_->isOffline(clip); };
    for (const QString& id : sequenceIds) {
        const model::BinItem* stored = doc->bin().item(id);
        if (!stored) continue;
        model::BinItem seq = *stored;
        if (options.newSequence) {
            // "... a duplicate of each of the selected sequences, named using the suffix .Decomposed.xx" (p.186).
            seq.id = model::newItemId();
            seq.mobId = MobId::generate();
            QSet<QString> names;
            for (const model::BinItem& i : doc->bin().items) names.insert(i.name);
            for (int n = 1;; ++n) {
                const QString name = QStringLiteral("%1.Decomposed.%2").arg(stored->name).arg(n, 2, 10, QLatin1Char('0'));
                if (!names.contains(name)) {
                    seq.name = name;
                    break;
                }
            }
        }
        QStringList names;
        for (const model::BinItem& i : doc->bin().items) names << i.name;
        const model::DecomposeResult r = model::decompose(seq, lookup, online, options.decompose, names);
        for (model::BinItem clip : r.clips) doc->addItem(clip);
        if (options.newSequence) doc->addItem(seq);
        else if (r.segments > 0) storeClip(binId, seq);
        made += static_cast<int>(r.clips.size());
    }
    // Console only: how many clips Decompose made.
    ConsoleLog::instance().append(tr("Decompose: %n new master clip(s).", "", made));
    if (made == 0) reportFailure(this, tr("Decompose: the sequences use no clips captured from tape or imported from files."));
    return made;
}

// ---------------------------------------------------------------- Batch Capture (p.179-181)

int MainWindow::batchCapture() {
    BinView* view = binContainer_ ? binContainer_->activeView() : nullptr;
    if (!view || view->selectedIds().isEmpty() || !project_) {
        QApplication::beep();
        return 0;
    }
    bool sequences = false;
    for (const QString& id : view->selectedIds()) {
        const model::BinItem* item = view->document().bin().item(id);
        sequences = sequences || (item && item->kind == model::BinItemKind::Sequence);
    }
    BatchCaptureDialog dialog(sequences, this);
    const bool go = batchCaptureHook_ ? batchCaptureHook_(dialog) : dialog.exec() == QDialog::Accepted;
    if (!go) return 0;
    return runBatchCapture(view->document().nodeId(), view->selectedIds(), dialog.options());
}

// Finds an open play deck holding `tape`; asks for it to be loaded while none does (p.181: "Load the tape into the tape
// deck and click Mounted").
std::unique_ptr<ext::DeckPlayback> MainWindow::deckWithTape(const QString& tape, bool* cancelled) {
    *cancelled = false;
    for (;;) {
        for (const auto& provider : providers_.usable<ext::CaptureDeckProvider>()) {
            for (const ext::DeckInfo& d : provider->decks()) {
                if (!d.online) continue;
                std::string why;
                auto deck = provider->openPlayback(d.id, &why);
                if (deck && QString::fromStdString(deck->tape().name) == tape) return deck;
            }
        }
        CaptureTapeChoice choice = CaptureTapeChoice::Cancel;
        if (captureTapeHook_) {
            choice = captureTapeHook_(tape);
        } else {
            QMessageBox box(QMessageBox::Question, tr("Batch Capture"), tr("Load the tape %1 into a deck.").arg(tape), QMessageBox::NoButton,
                            this);
            QPushButton* mounted = box.addButton(tr("Mounted"), QMessageBox::AcceptRole);
            QPushButton* skip = box.addButton(tr("Skip This Tape"), QMessageBox::RejectRole);
            box.addButton(QMessageBox::Cancel);
            box.exec();
            choice = box.clickedButton() == mounted ? CaptureTapeChoice::Mounted
                     : box.clickedButton() == skip  ? CaptureTapeChoice::Skip
                                                    : CaptureTapeChoice::Cancel;
        }
        if (choice == CaptureTapeChoice::Cancel) *cancelled = true;
        if (choice != CaptureTapeChoice::Mounted) return nullptr;
    }
}

int MainWindow::runBatchCapture(const QString& binId, const QStringList& itemIds, const BatchCaptureDialog::Options& options) {
    BinDocument* doc = binContainer_->document(binId);
    if (!doc) return 0;
    // The clips to capture, by (bin, id): logged or captured clips; a sequence's clips decomposed first ("Media Composer
    // creates new master clips based on the length of edited clips in the sequence", p.181); a group's angles with "All
    // clips in a group edit".
    QList<std::pair<QString, QString>> todo;
    QSet<QString> seen;
    auto add = [&](const QString& b, const model::BinItem& clip) {
        if (seen.contains(clip.id) || !model::tapeRangeOf(clip)) return;
        // "Offline media only": clips with media stay as they are.
        if (options.offlineOnly && media::isLinked(clip) && !frames_->isOffline(clip)) return;
        seen.insert(clip.id);
        todo << std::make_pair(b, clip.id);
    };
    QList<std::pair<QString, QString>> groups;
    for (const QString& id : itemIds) {
        const model::BinItem* item = doc->bin().item(id);
        if (!item) continue;
        if (item->kind == model::BinItemKind::Sequence) {
            DecomposeDialog::Options d;
            d.decompose.handles = options.handles;
            d.decompose.extend = options.extend;
            d.decompose.offlineOnly = options.offlineOnly;
            d.decompose.sources = model::DecomposeOptions::Sources::Captured;
            const int before = static_cast<int>(doc->bin().items.size());
            runDecompose(binId, {id}, d);
            for (int i = before; i < doc->bin().items.size(); ++i) add(binId, doc->bin().items.at(i));
        } else if (model::isGroupClip(*item)) {
            if (!options.groupEdits) continue;
            groups << std::make_pair(binId, id);
            const model::GroupClip group = *model::groupOf(*item);
            for (const model::GroupAngle& a : group.angles) {
                if (const auto clip = composer_->resolve(a.binId, a.clipId)) add(a.binId, *clip);
            }
        } else {
            add(binId, *item);
        }
    }
    if (todo.isEmpty()) {
        reportFailure(this, tr("Batch Capture: none of the selected items has logged clips to capture (offline media only: "
                               "they all have media)."));
        return 0;
    }
    // "Media Composer captures each clip from the tape, in start timecode order" (p.181), tape by tape.
    std::map<QString, QList<std::pair<std::int64_t, std::pair<QString, QString>>>> byTape;
    for (const auto& ref : todo) {
        const auto clip = composer_->resolve(ref.first, ref.second);
        if (!clip) continue;
        const auto range = model::tapeRangeOf(*clip);
        byTape[range->tape] << std::make_pair(range->start, ref);
    }
    media::MediaCreation creation = mediaCreation(QStringLiteral("capture"));
    QProgressDialog progress(tr("Capturing..."), tr("Cancel"), 0, 1000, this);
    progress.setObjectName(QStringLiteral("batchCaptureProgress"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(500);
    int done = 0;
    int index = 0;
    const int total = static_cast<int>(todo.size());
    bool cancelled = false;
    QMap<QString, model::BinItem> captured; // by clip id, for the groups
    for (auto& [tape, clips] : byTape) {
        if (cancelled) break;
        std::sort(clips.begin(), clips.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        auto deck = deckWithTape(tape, &cancelled);
        if (!deck) {
            // Console only: the tape skipped, whose clips stay as they were.
            if (!cancelled) ConsoleLog::instance().append(tr("Batch Capture: tape %1 skipped.").arg(tape));
            index += static_cast<int>(clips.size());
            continue;
        }
        for (const auto& entry : clips) {
            const auto& [b, id] = entry.second;
            const auto stored = composer_->resolve(b, id);
            if (!stored) continue;
            model::BinItem clip = *stored;
            const auto range = model::tapeRangeOf(clip);
            progress.setLabelText(tr("Capturing %1 from %2 (%3 of %4)").arg(clip.name, tape).arg(index + 1).arg(total));
            media::CaptureRequest request;
            request.name = clip.name;
            request.in = range->start;
            request.out = range->start + std::max<std::int64_t>(range->length, 1) - 1;
            const QStringList tracks = clip.fields.value(QStringLiteral("Tracks")).split(QLatin1Char(' '), Qt::SkipEmptyParts);
            request.video = tracks.contains(QStringLiteral("V1")) || (tracks.isEmpty() && clip.kind == model::BinItemKind::MasterClip);
            for (const QString& t : tracks) {
                if (t.startsWith(QLatin1Char('A'))) request.audio << t.mid(1).toInt();
            }
            request.master = model::mobIdOf(clip);
            // Each tape's saved Video Input levels, else the current ones (p.166).
            request.adjust = videoInputAdjust(savedVideoInput(tape).value_or(videoInputLevels_));
            request.progress = [&](double part) {
                progress.setValue(static_cast<int>((index + part) / static_cast<double>(total) * 1000));
                QCoreApplication::processEvents();
                return !progress.wasCanceled();
            };
            // Clips with media are captured again: "Media Composer deletes the media files and recaptures new media
            // files" (p.181).
            QStringList old;
            if (const auto link = media::linkOf(clip); link && link->isManaged()) old = link->files();
            QString error;
            const auto made = media::captureClip(*deck, request, creation, &error);
            ++index;
            if (!made) {
                reportFailure(this, tr("Batch Capture: %1: %2").arg(clip.name, error));
                if (progress.wasCanceled()) {
                    cancelled = true;
                    break;
                }
                continue;
            }
            const QStringList kept = media::linkOf(*made) ? media::linkOf(*made)->files() : QStringList();
            for (const QString& f : old) {
                if (!kept.contains(f)) QFile::remove(f);
            }
            // The clip keeps its name, id, MobID and the columns typed into it; its media, length and the columns
            // describing the media come from the capture.
            clip.link = made->link;
            clip.durationFrames = made->durationFrames;
            for (auto it = made->fields.constBegin(); it != made->fields.constEnd(); ++it) {
                if (it.key() != QLatin1String("Comments")) clip.fields.insert(it.key(), it.value());
            }
            clip.modified = QDateTime::currentDateTimeUtc();
            storeClip(b, clip);
            captured.insert(clip.id, clip);
            ++done;
        }
    }
    progress.reset();
    // The groups' copies of their angles follow (groupAngleClip plays them).
    for (const auto& [b, id] : groups) {
        BinDocument* gdoc = binContainer_->document(b);
        const model::BinItem* stored = gdoc ? gdoc->bin().item(id) : nullptr;
        if (!stored) continue;
        model::BinItem item = *stored;
        model::GroupClip group = *model::groupOf(item);
        bool changed = false;
        for (model::GroupAngle& a : group.angles) {
            if (!captured.contains(a.clipId)) continue;
            a.clip = captured.value(a.clipId);
            changed = true;
        }
        if (!changed) continue;
        model::setGroup(item, group);
        storeClip(b, item);
    }
    if (done > 0) loadMediaDatabase();
    // Console only: how many clips were captured.
    ConsoleLog::instance().append(tr("Batch Capture: %n clip(s) captured.", "", done));
    return done;
}

} // namespace lumenis::ui
