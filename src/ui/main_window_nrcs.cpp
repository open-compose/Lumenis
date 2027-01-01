// The NRCS tool (ROADMAP 16.7; docs/spec/nrcs.md; Editing Guide p.1002-1034): Tools > NRCS Tool connected to the
// newsroom system the NRCS setting names. The MOS Protocol is built in: Connect listens on the Running Order port as a
// MOS device (MosServer) and the running orders and stories the NCS sends fill the Directory panel. Other systems come
// through an ext::NrcsProvider module. Build Sequence, Find Sequence, Mark IN/OUT, Associate with current NRCS story and
// HeadFrames act on the Timeline and bins.
#include "lumenis/ui/main_window.h"

#include "lumenis/ext/nrcs.h"
#include "lumenis/media/link.h"
#include "lumenis/model/sequence.h"
#include "lumenis/ui/bin_container.h"
#include "lumenis/ui/bin_view.h"
#include "lumenis/ui/composer.h"
#include "lumenis/ui/media_frames.h"
#include "lumenis/ui/mos_server.h"
#include "lumenis/ui/nrcs_tool.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/timeline.h"
#include "lumenis/ui/tool_windows.h"

#include "lumenis/core/timecode.h"

#include <QApplication>
#include <QHostInfo>
#include <QInputDialog>

#include <cmath>

namespace lumenis::ui {

namespace {
const QString kNrcs = QStringLiteral("NRCS");
} // namespace

void MainWindow::registerNrcsChoices() {
    setDynamicChoices(QStringLiteral("nrcsProviders"), [this] {
        QList<SettingChoice> out;
        for (const auto& p : providers_.usable<ext::NrcsProvider>()) {
            const QString type = QString::fromStdString(p->serverType());
            out << SettingChoice{type, type, false};
        }
        return out;
    });
}

void MainWindow::openNrcsTool() {
    nrcsTool_->setDisplay({settings_->flag(kNrcs, QStringLiteral("showStartDate")), settings_->flag(kNrcs, QStringLiteral("showPageNumber")),
                           settings_->flag(kNrcs, QStringLiteral("showMosId"))});
    showTool(QStringLiteral("NRCS"));
}

// The sequences' frames a MOS item's duration stands for: "Object Time Base ... For PAL Video this would be 50. For NTSC it
// would be 59.94" (MOS 2.8.5): items in running orders carry none, so ours is the project's video field rate (twice the
// frame rate up to 30 fps, the frame rate above).
std::int64_t MainWindow::mosItemFrames(std::int64_t samples) const {
    if (!project_ || samples <= 0) return 0;
    const double fps = project_->settings.format.editRate.toDouble();
    const double timeBase = fps <= 30.5 ? 2.0 * fps : fps;
    return static_cast<std::int64_t>(std::llround(static_cast<double>(samples) / timeBase * fps));
}

bool MainWindow::nrcsConnect(bool connect) {
    if (!connect) {
        mos_->close();
        nrcsSession_.reset();
        nrcsTool_->setConnected(false);
        return true;
    }
    const QString server = settings_->text(kNrcs, QStringLiteral("server"));
    if (server == QLatin1String("mos") || server.isEmpty()) {
        // "Use Computer Name: ... the computer name appears in the MOS ID text box" (p.1212).
        const QString mosId = settings_->text(kNrcs, QStringLiteral("mosIdentification")) == QLatin1String("other")
                                  ? settings_->text(kNrcs, QStringLiteral("mosId"))
                                  : QHostInfo::localHostName();
        const int port = static_cast<int>(settings_->value(kNrcs, QStringLiteral("mosPort")).toInt(10541));
        QString why;
        if (!mos_->listen(static_cast<quint16>(nrcsPortOverride_ >= 0 ? nrcsPortOverride_ : port), mosId, &why)) {
            reportFailure(this, tr("NRCS Tool: %1").arg(why));
            return false;
        }
        nrcsTool_->setConnected(true);
        refreshNrcs();
        return true;
    }
    for (const auto& p : providers_.usable<ext::NrcsProvider>()) {
        if (QString::fromStdString(p->serverType()) != server) continue;
        QString user = settings_->text(kNrcs, QStringLiteral("defaultUser"));
        QString password;
        if (!nrcsLoginHook_) {
            bool ok = false;
            if (user.isEmpty()) user = QInputDialog::getText(this, tr("NRCS Login"), tr("User name:"), QLineEdit::Normal, {}, &ok);
            password = QInputDialog::getText(this, tr("NRCS Login"), tr("Password:"), QLineEdit::Password, {}, &ok);
            if (!ok) return false;
        } else {
            password = nrcsLoginHook_();
        }
        std::string why;
        nrcsSession_ = p->connect(settings_->text(kNrcs, QStringLiteral("serverName")).toStdString(), user.toStdString(),
                                  password.toStdString(), &why);
        if (!nrcsSession_) {
            reportFailure(this, tr("NRCS Tool: %1 cannot be reached: %2").arg(server, QString::fromStdString(why)));
            return false;
        }
        nrcsTool_->setConnected(true);
        refreshNrcs();
        return true;
    }
    reportFailure(this, tr("NRCS Tool: there is no module for %1 (the NRCS setting's Server).").arg(server));
    return false;
}

// The Directory panel from the running orders (MOS) or the module's directories and their stories.
void MainWindow::refreshNrcs() {
    QList<NrcsTool::Folder> folders;
    if (mos_->isListening()) {
        for (const interop::mos::RunningOrder& ro : mos_->store().runningOrders()) {
            NrcsTool::Folder f{ro.id, ro.slug, ro.editorialStart, {}};
            for (const interop::mos::Story& s : ro.stories) {
                NrcsTool::Story story;
                story.id = ro.id + QLatin1Char('/') + s.id;
                story.name = s.slug;
                story.page = s.number;
                story.ready = s.hasBody;
                int anchor = 0;
                for (const interop::mos::BodyPart& p : s.body) {
                    if (p.kind == interop::mos::BodyPart::Kind::Text) {
                        story.paragraphs << p.text;
                        ++anchor;
                    } else if (p.kind == interop::mos::BodyPart::Kind::Item) {
                        story.items << NrcsTool::Item{p.item.slug, p.item.objectId, p.item.mosId, mosItemFrames(p.item.editorialDuration)};
                        story.itemAnchors << anchor;
                    } else if (p.kind == interop::mos::BodyPart::Kind::Presenter && p.readRate >= 60 && story.wordsPerMinute == 0) {
                        // The read rate's unit is not given; ours: words per minute when it is one.
                        story.wordsPerMinute = p.readRate;
                    }
                }
                // Without a body, the running order's items.
                if (story.items.isEmpty()) {
                    for (const interop::mos::Item& i : s.items) {
                        story.items << NrcsTool::Item{i.slug, i.objectId, i.mosId, mosItemFrames(i.editorialDuration)};
                        story.itemAnchors << 0;
                    }
                }
                // "(ENPS) The first MOS media item in the story determines the sequence duration" (p.1017).
                if (!story.items.isEmpty()) {
                    story.durationFrames = story.items.first().durationFrames;
                    story.tapeId = story.items.first().objectId;
                }
                f.stories << story;
            }
            folders << f;
        }
    } else if (nrcsSession_) {
        for (const ext::NrcsEntry& dir : nrcsSession_->list("")) {
            if (dir.story) continue;
            NrcsTool::Folder f{QString::fromStdString(dir.id), QString::fromStdString(dir.name), {}, {}};
            for (const ext::NrcsEntry& e : nrcsSession_->list(dir.id)) {
                if (!e.story) continue;
                NrcsTool::Story story;
                story.id = QString::fromStdString(e.id);
                story.name = QString::fromStdString(e.name);
                story.page = QString::fromStdString(e.page);
                ext::NrcsStory full;
                std::string why;
                if (nrcsSession_->story(e.id, full, &why)) {
                    story.paragraphs = QString::fromStdString(full.text).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                    for (const ext::NrcsItem& i : full.items) {
                        story.items << NrcsTool::Item{QString::fromStdString(i.name), QString::fromStdString(i.objectId), {}, i.durationFrames};
                        story.itemAnchors << 0;
                    }
                    story.durationFrames = full.durationFrames;
                    story.tapeId = QString::fromStdString(full.tapeId);
                    story.wordsPerMinute = full.wordsPerMinute;
                } else {
                    story.ready = false;
                }
                f.stories << story;
            }
            folders << f;
        }
    }
    nrcsTool_->setFolders(folders);
    showNrcsHeadFrames();
}

// The Production panel's items show the first frame of the clip they name (by clip name or Tape ID), at the HeadFrames
// size.
void MainWindow::showNrcsHeadFrames() {
    const NrcsTool::Story* s = nrcsTool_->currentStory();
    if (!s || !binContainer_) return;
    for (qsizetype i = 0; i < s->items.size(); ++i) {
        const QString id = s->items.at(i).objectId;
        for (BinDocument* doc : binContainer_->openDocuments()) {
            for (const model::BinItem& item : doc->bin().items) {
                if (item.kind != model::BinItemKind::MasterClip || (item.name != id && item.fields.value(QStringLiteral("Tape ID")) != id)) continue;
                if (media::isLinked(item) && !frames_->isOffline(item)) nrcsTool_->setItemPicture(static_cast<int>(i), frames_->frame(item, 0, QSize(160, 90)));
            }
        }
    }
}

// Build Sequence (p.1017-1018): a sequence named after the story in the active bin (a new bin with Shift), as long as the
// story's duration (the first MOS item's, else the NRCS setting's Default Duration), with its Tape ID. "Sequences created
// with any of these methods have a fixed minimum length": filler of that length on V1.
std::optional<QString> MainWindow::buildNrcsSequence(bool newBin) {
    const NrcsTool::Story* s = nrcsTool_->currentStory();
    if (!s || !project_ || !binContainer_) return std::nullopt;
    std::int64_t frames = s->durationFrames;
    if (frames <= 0) {
        const TimecodeFormat f = TimecodeFormat::forRate(project_->settings.format.editRate, false);
        const auto tc = Timecode::parse(settings_->text(kNrcs, QStringLiteral("defaultDuration")).toStdString(), f);
        frames = tc ? tc->frameCount() : 0;
    }
    if (frames <= 0) {
        reportFailure(this, tr("NRCS Tool: %1 has no duration to build a sequence of.").arg(s->name));
        return std::nullopt;
    }
    QString binId = newBin || !binContainer_->activeView() ? binContainer_->newBin() : binContainer_->activeView()->document().nodeId();
    const QString id = binContainer_->newSequence(binId);
    BinDocument* doc = binContainer_->document(binId);
    const model::BinItem* made = doc ? doc->bin().item(id) : nullptr;
    if (!made) return std::nullopt;
    model::BinItem item = *made;
    item.name = s->name;
    model::Sequence seq = model::Sequence::fromItem(item);
    if (model::Track* v1 = seq.track(QStringLiteral("V1"))) {
        model::Segment filler;
        filler.length = frames;
        v1->segments = {filler};
    }
    seq.storeIn(item);
    if (!s->tapeId.isEmpty()) item.fields.insert(QStringLiteral("Tape ID"), s->tapeId);
    item.fields.insert(QStringLiteral("NrcsID"), s->id);
    storeClip(binId, item);
    composer_->load(MonitorId::Record, binId, item);
    return item.id;
}

// Find Sequence (p.1022): "(ENPS) The associated sequence is located by the information in the Tape ID text box"; a
// sequence built or associated carries the story's NrcsID too. It is loaded into the Timeline.
std::optional<QString> MainWindow::findNrcsSequence() {
    const NrcsTool::Story* s = nrcsTool_->currentStory();
    if (!s || !binContainer_) return std::nullopt;
    for (BinDocument* doc : binContainer_->openDocuments()) {
        for (const model::BinItem& item : doc->bin().items) {
            if (item.kind != model::BinItemKind::Sequence) continue;
            const bool byId = item.fields.value(QStringLiteral("NrcsID")) == s->id;
            const bool byTape = !s->tapeId.isEmpty() && item.fields.value(QStringLiteral("Tape ID")) == s->tapeId;
            if (!byId && !byTape) continue;
            composer_->load(MonitorId::Record, doc->nodeId(), item);
            return item.id;
        }
    }
    reportFailure(this, tr("NRCS Tool: no open bin has a sequence associated with %1.").arg(s->name));
    return std::nullopt;
}

// Mark IN/OUT (p.1019-1020): the Timeline's IN and OUT at the selected text's read time from the start.
void MainWindow::markFromNrcs(double inSeconds, double outSeconds) {
    if (!project_ || !composer_->state(MonitorId::Record).current()) {
        reportFailure(this, tr("NRCS Tool: load a sequence into the Timeline to mark it from the story."));
        return;
    }
    const double fps = project_->settings.format.editRate.toDouble();
    model::MonitorState& record = composer_->state(MonitorId::Record);
    const std::int64_t in = static_cast<std::int64_t>(std::llround(inSeconds * fps));
    const std::int64_t out = std::max(in, static_cast<std::int64_t>(std::llround(outSeconds * fps)) - 1);
    composer_->moveTo(MonitorId::Record, in);
    record.markIn();
    composer_->moveTo(MonitorId::Record, out);
    record.markOut();
    composer_->moveTo(MonitorId::Record, in);
}

// Associate with current NRCS story (p.1020): the selected sequence takes the story's Tape ID and NrcsID.
bool MainWindow::associateNrcsStory() {
    const NrcsTool::Story* s = nrcsTool_->currentStory();
    BinView* view = binContainer_ ? binContainer_->activeView() : nullptr;
    if (!s || !view) {
        reportFailure(this, tr("NRCS Tool: open a story in the NRCS tool and select a sequence in a bin."));
        return false;
    }
    int done = 0;
    for (const QString& id : view->selectedIds()) {
        const model::BinItem* stored = view->document().bin().item(id);
        if (!stored || stored->kind != model::BinItemKind::Sequence) continue;
        // "You can associate only one sequence with a story": another one loses it.
        for (const model::BinItem& other : view->document().bin().items) {
            if (other.id != id && other.fields.value(QStringLiteral("NrcsID")) == s->id) {
                model::BinItem cleared = other;
                cleared.fields.remove(QStringLiteral("NrcsID"));
                storeClip(view->document().nodeId(), cleared);
            }
        }
        model::BinItem item = *stored;
        item.fields.insert(QStringLiteral("NrcsID"), s->id);
        if (!s->tapeId.isEmpty()) item.fields.insert(QStringLiteral("Tape ID"), s->tapeId);
        storeClip(view->document().nodeId(), item);
        ++done;
        break;
    }
    if (done == 0) reportFailure(this, tr("NRCS Tool: select a sequence to associate with %1.").arg(s->name));
    return done > 0;
}

} // namespace lumenis::ui
