// Control surfaces (ROADMAP 16.6; docs/spec/control-surfaces.md; Editing Guide p.723-724, p.757-766): the Controller
// setting's surface opened through its ext::ControlSurfaceProvider and tied to the Audio Mixer and the commands. Its strips
// are a bank of the mixer's tracks: faders and pan knobs move the strips as the mouse does (ganged tracks, the mixer's mode
// and automation recording included), solo and mute toggle the track's, the transport buttons play, stop and wind, the jog
// wheel steps, and the function buttons run the commands the Edit Settings dialog maps to them ("you can map buttons and
// menu items to the different buttons on the control surface", p.757). The mixer's values, the track names and the play
// state go back to the surface's faders, scribble strips and lights.
#include "lumenis/ui/main_window.h"

#include "lumenis/ui/audio_tools.h"
#include "lumenis/ui/command_registry.h"
#include "lumenis/ui/composer.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/tool_windows.h"

#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QJsonObject>
#include <QPointer>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace lumenis::ui {

namespace {
const QString kController = QStringLiteral("Controller");
} // namespace

void MainWindow::registerControlSurfaceChoices() {
    // The Controller and Port menus list what the providers offer now.
    setDynamicChoices(QStringLiteral("controlSurfaces"), [this] {
        QList<SettingChoice> out;
        for (const auto& p : providers_.usable<ext::ControlSurfaceProvider>()) {
            for (const ext::ControlSurfaceInfo& s : p->surfaces()) {
                out << SettingChoice{QString::fromStdString(s.id), QString::fromStdString(s.name), false};
            }
        }
        return out;
    });
    setDynamicChoices(QStringLiteral("controlSurfacePorts"), [this] {
        QList<SettingChoice> out;
        QStringList seen;
        for (const auto& p : providers_.usable<ext::ControlSurfaceProvider>()) {
            for (const ext::ControlSurfaceInfo& s : p->surfaces()) {
                for (const std::string& port : s.ports) {
                    const QString name = QString::fromStdString(port);
                    if (seen.contains(name)) continue;
                    seen << name;
                    out << SettingChoice{name, name, false};
                }
            }
        }
        return out;
    });
}

void MainWindow::applyControllerSetting() {
    const QString id = settings_->text(kController, QStringLiteral("controller"));
    const QString port = settings_->text(kController, QStringLiteral("port"));
    if (surface_ && id == surfaceId_ && port == surfacePort_) return;
    surface_.reset();
    surfaceId_ = id;
    surfacePort_ = port;
    surfaceInfo_ = {};
    if (id.isEmpty() || id == QLatin1String("none")) return;
    for (const auto& p : providers_.usable<ext::ControlSurfaceProvider>()) {
        for (const ext::ControlSurfaceInfo& s : p->surfaces()) {
            if (QString::fromStdString(s.id) != id) continue;
            std::string why;
            const std::string chosenPort = port == QLatin1String("none") ? std::string() : port.toStdString();
            surface_ = p->open(s.id, chosenPort, &why);
            if (!surface_) {
                reportFailure(this, tr("Controller: %1 cannot be opened: %2").arg(QString::fromStdString(s.name), QString::fromStdString(why)));
                return;
            }
            surfaceInfo_ = s;
            // Events can come from the surface's own thread: they are handled on the user interface's.
            QPointer<MainWindow> self(this);
            surface_->setEventHandler([self](const ext::ControlSurfaceEvent& e) {
                if (!self) return;
                QMetaObject::invokeMethod(self, [self, e] {
                    if (self) self->controlSurfaceEvent(e);
                }, Qt::QueuedConnection);
            });
            surfaceBank_ = 0;
            refreshControlSurface();
            return;
        }
    }
}

QString MainWindow::surfaceTrack(int strip) const {
    if (!audioMixer_) return {};
    const QStringList tracks = audioMixer_->tracks();
    const int index = surfaceBank_ + strip;
    return strip >= 0 && index < tracks.size() ? tracks.at(index) : QString();
}

void MainWindow::controlSurfaceEvent(const ext::ControlSurfaceEvent& e) {
    if (!audioMixer_) return;
    using Kind = ext::ControlSurfaceEvent::Kind;
    const QString track = surfaceTrack(e.strip);
    auto run = [this](const QString& command) {
        if (QAction* a = commands_.action(command); a && a->isEnabled()) a->trigger();
    };
    switch (e.kind) {
    case Kind::Fader:
        // A touch-sensitive fader writes while it is held (p.757); others write at each move.
        if (!track.isEmpty()) audioMixer_->moveFader(track, std::clamp(e.value, -90.0, 12.0), !surfaceTouched_.contains(e.strip));
        break;
    case Kind::FaderTouch:
        if (e.pressed) {
            surfaceTouched_.insert(e.strip);
        } else {
            surfaceTouched_.remove(e.strip);
            if (!track.isEmpty() && audioMixer_->strip(track)) audioMixer_->moveFader(track, audioMixer_->strip(track)->gain(), true);
        }
        break;
    case Kind::Pan:
        if (!track.isEmpty()) audioMixer_->movePan(track, static_cast<int>(std::lround(std::clamp(e.value, -100.0, 100.0))), true);
        break;
    case Kind::Solo:
        if (e.pressed && !track.isEmpty()) audioMixer_->setSoloMute(track, true, !audioMixer_->isSoloed(track));
        break;
    case Kind::Mute:
        if (e.pressed && !track.isEmpty()) audioMixer_->setSoloMute(track, false, !audioMixer_->isMuted(track));
        break;
    case Kind::Select:
        break;
    case Kind::Transport:
        if (e.name == "play") run(QStringLiteral("play.play"));
        else if (e.name == "stop") run(QStringLiteral("play.pause"));
        else if (e.name == "rewind") run(QStringLiteral("play.play_reverse"));
        else if (e.name == "fastForward") run(QStringLiteral("play.play_forward"));
        else if (e.name == "record") run(settings_->value(kController, QStringLiteral("buttons")).toObject().value(QStringLiteral("Record")).toString());
        break;
    case Kind::Button: {
        if (!e.pressed) break;
        const QString command =
            settings_->value(kController, QStringLiteral("buttons")).toObject().value(QString::fromStdString(e.name)).toString();
        if (!command.isEmpty()) run(command);
        break;
    }
    case Kind::Jog: {
        const int steps = static_cast<int>(std::lround(e.value));
        for (int i = 0; i < std::abs(steps); ++i) run(steps > 0 ? QStringLiteral("move.step_forward_one_frame") : QStringLiteral("move.step_backward_one_frame"));
        break;
    }
    case Kind::Bank: {
        const int tracks = static_cast<int>(audioMixer_->tracks().size());
        surfaceBank_ = std::clamp(surfaceBank_ + static_cast<int>(e.value), 0, std::max(tracks - 1, 0));
        break;
    }
    }
    refreshControlSurface();
}

void MainWindow::refreshControlSurface() {
    if (!surface_ || !audioMixer_ || !composer_) return;
    for (int strip = 0; strip < surfaceInfo_.strips; ++strip) {
        const QString track = surfaceTrack(strip);
        const MixerStrip* s = track.isEmpty() ? nullptr : audioMixer_->strip(track);
        surface_->setText(strip, track.toStdString());
        // A fader being held is left where the hand has it.
        if (!surfaceTouched_.contains(strip)) surface_->setFader(strip, s ? s->gain() : -144.0);
        surface_->setPan(strip, s ? s->pan() : 0.0);
        surface_->setLight("solo", strip, !track.isEmpty() && audioMixer_->isSoloed(track));
        surface_->setLight("mute", strip, !track.isEmpty() && audioMixer_->isMuted(track));
    }
    surface_->setLight("play", -1, composer_->isPlaying());
}

// The Edit Settings dialog (p.763-765): a command for each of the surface's function buttons, kept in the Controller
// setting's "buttons".
void MainWindow::editControllerButtons() {
    const QString id = settings_->text(kController, QStringLiteral("controller"));
    ext::ControlSurfaceInfo info;
    for (const auto& p : providers_.usable<ext::ControlSurfaceProvider>()) {
        for (const ext::ControlSurfaceInfo& s : p->surfaces()) {
            if (QString::fromStdString(s.id) == id) info = s;
        }
    }
    if (info.id.empty()) {
        reportFailure(this, tr("Controller: choose a controller first, then Edit Settings maps its buttons."));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("%1 Controller Settings").arg(QString::fromStdString(info.name)));
    auto* layout = new QVBoxLayout(&dialog);
    auto* form = new QFormLayout;
    QJsonObject map = settings_->value(kController, QStringLiteral("buttons")).toObject();
    QList<std::pair<QString, QComboBox*>> boxes;
    QStringList ids = commands_.ids();
    std::sort(ids.begin(), ids.end(), [this](const QString& a, const QString& b) {
        return commands_.action(a)->text().remove(QLatin1Char('&')) < commands_.action(b)->text().remove(QLatin1Char('&'));
    });
    std::vector<std::string> buttons = info.buttons;
    buttons.push_back("Record");
    for (const std::string& b : buttons) {
        const QString name = QString::fromStdString(b);
        auto* box = new QComboBox;
        box->addItem(tr("(none)"), QString());
        for (const QString& c : ids) box->addItem(commands_.action(c)->text().remove(QLatin1Char('&')), c);
        box->setCurrentIndex(std::max(box->findData(map.value(name).toString()), 0));
        box->setAccessibleName(name);
        form->addRow(name, box);
        boxes << std::make_pair(name, box);
    }
    auto* area = new QScrollArea;
    auto* inner = new QWidget;
    inner->setLayout(form);
    area->setWidget(inner);
    area->setWidgetResizable(true);
    layout->addWidget(area);
    auto* ok = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(ok, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(ok, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(ok);
    const bool accepted = controllerButtonsHook_ ? controllerButtonsHook_(dialog) : dialog.exec() == QDialog::Accepted;
    if (!accepted) return;
    for (const auto& [name, box] : boxes) {
        const QString command = box->currentData().toString();
        if (command.isEmpty()) map.remove(name);
        else map.insert(name, command);
    }
    settings_->setValue(kController, QStringLiteral("buttons"), map);
}

} // namespace lumenis::ui
