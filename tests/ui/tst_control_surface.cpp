// Control surfaces (16.6; docs/spec/control-surfaces.md; Editing Guide p.723-724, p.757-766): a surface chosen in the
// Controller setting opens through its provider; its faders, pan knobs, solo and mute buttons move the Audio Mixer's
// strips, its mapped function buttons run commands, its bank buttons move the strips over the tracks, and the mixer's values
// and track names go back to it.
#include "lumenis/ext/control_surface.h"
#include "lumenis/ext/provider.h"
#include "lumenis/media/media.h"
#include "lumenis/ui/audio_tools.h"
#include "lumenis/ui/bin_container.h"
#include "lumenis/ui/command_registry.h"
#include "lumenis/ui/composer.h"
#include "lumenis/ui/main_window.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/theme.h"
#include "lumenis/ui/timeline.h"

#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QTemporaryDir>
#include <QTest>

#include <map>

using namespace lumenis;
using namespace lumenis::ui;

namespace {

struct SurfaceState {
    std::function<void(const ext::ControlSurfaceEvent&)> handler;
    std::map<int, double> faders;
    std::map<int, double> pans;
    std::map<int, std::string> texts;
    std::map<std::string, bool> lights; // "mute:1"
    std::string port;
};

class FakeSession : public ext::ControlSurfaceSession {
public:
    explicit FakeSession(SurfaceState& s) : s_(s) {}
    void setEventHandler(std::function<void(const ext::ControlSurfaceEvent&)> h) override { s_.handler = std::move(h); }
    void setFader(int strip, double db) override { s_.faders[strip] = db; }
    void setPan(int strip, double pan) override { s_.pans[strip] = pan; }
    void setLight(const std::string& name, int strip, bool on) override { s_.lights[name + ":" + std::to_string(strip)] = on; }
    void setText(int strip, const std::string& text) override { s_.texts[strip] = text; }
    void setMeter(int, double) override {}

private:
    SurfaceState& s_;
};

class FakeProvider : public ext::ControlSurfaceProvider {
public:
    explicit FakeProvider(SurfaceState& s) : s_(s) {}
    ext::ProviderInfo info() const override {
        return {"test.surface", "Test surface", ext::Category::ControlSurface, ext::LicenseTier::OpenSource, "Test", "1"};
    }
    std::vector<ext::ControlSurfaceInfo> surfaces() const override {
        ext::ControlSurfaceInfo i;
        i.id = "fake";
        i.name = "Fake Surface";
        i.ports = {"Port A"};
        i.strips = 2;
        i.buttons = {"F1", "F2"};
        return {i};
    }
    std::unique_ptr<ext::ControlSurfaceSession> open(const std::string&, const std::string& port, std::string*) override {
        s_.port = port;
        return std::make_unique<FakeSession>(s_);
    }

private:
    SurfaceState& s_;
};

// A 10-frame FFV1 movie with two mono channels.
bool writeMovie(const QString& path) {
    media::WriterSettings w;
    w.format = QStringLiteral("mov");
    w.videoCodec = QStringLiteral("ffv1");
    w.pixelFormat = QStringLiteral("bgr0");
    w.width = 64;
    w.height = 36;
    w.frameRate = Rational(25);
    w.audioCodec = QStringLiteral("pcm_s16le");
    w.channels = 2;
    media::MediaWriter writer;
    if (!writer.open(path, w)) return false;
    const std::vector<float> sound(2 * 1920, 0.25f);
    for (int i = 0; i < 10; ++i) {
        QImage image(64, 36, QImage::Format_RGBA8888);
        image.fill(Qt::darkGreen);
        if (!writer.writeVideo(image) || !writer.writeAudio(sound.data(), 1920)) return false;
    }
    return writer.finish();
}

} // namespace

class TestControlSurface : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { applyTheme(*qApp); }

    void surfaceDrivesTheMixer() {
        QTemporaryDir dir;
        const QString movie = dir.filePath(QStringLiteral("A.mov"));
        QVERIFY(writeMovie(movie));
        SurfaceState state;
        ext::ProviderRegistry providers;
        providers.add(std::make_shared<FakeProvider>(state));
        CommandRegistry commands;
        commands.loadBuiltin();
        MainWindow window(commands, providers);
        window.resize(1200, 760);
        window.show();
        window.settings().setUser(dir.filePath(QStringLiteral("Users")), QStringLiteral("ed"));
        model::ProjectEntry project;
        project.folder = dir.filePath(QStringLiteral("Mix"));
        project.settings.name = QStringLiteral("Mix");
        project.settings.format.editRate = Rational(25);
        QDir().mkpath(project.folder);
        window.setProject(project);
        QCoreApplication::processEvents();
        const QString binId = window.binContainer().newBin();
        BinDocument* bin = window.binContainer().openBin(binId);
        QVERIFY(bin);
        QCOMPARE(window.linkFiles(binId, {movie}).size(), 1);
        window.composer().loadDefault(binId, bin->bin().items.first());
        QVERIFY(window.timeline().perform(QStringLiteral("edit.splice_in")));
        window.composer().moveTo(MonitorId::Record, 2);
        QCoreApplication::processEvents();
        AudioMixer& mixer = window.audioMixer();
        QCOMPARE(mixer.tracks(), (QStringList{QStringLiteral("A1"), QStringLiteral("A2")}));

        // The Controller and Port menus list the provider's surface and ports.
        bool listed = false;
        for (const SettingChoice& c : dynamicChoices(QStringLiteral("controlSurfaces"))) listed = listed || c.label == QLatin1String("Fake Surface");
        QVERIFY(listed);
        QCOMPARE(dynamicChoices(QStringLiteral("controlSurfacePorts")).size(), 1);
        QVERIFY(!window.controlSurface());
        window.settings().setValue(QStringLiteral("Controller"), QStringLiteral("port"), QStringLiteral("Port A"));
        window.settings().setValue(QStringLiteral("Controller"), QStringLiteral("controller"), QStringLiteral("fake"));
        QCoreApplication::processEvents();
        QVERIFY(window.controlSurface());
        QCOMPARE(state.port, std::string("Port A"));
        QCOMPARE(state.texts.at(0), std::string("A1"));
        QCOMPARE(state.texts.at(1), std::string("A2"));

        auto send = [&](ext::ControlSurfaceEvent e) {
            state.handler(e);
            QCoreApplication::processEvents();
        };
        using Kind = ext::ControlSurfaceEvent::Kind;
        // Fader 1 to -6 dB: A1's strip there, and the surface's fader follows.
        send({Kind::Fader, 0, -6.0, false, {}});
        QCOMPARE(mixer.strip(QStringLiteral("A1"))->gain(), -6.0);
        QCOMPARE(state.faders.at(0), -6.0);
        // Pan knob 2 to the left; Mute 2; Solo 1 twice (on, off).
        send({Kind::Pan, 1, -50.0, false, {}});
        QCOMPARE(mixer.strip(QStringLiteral("A2"))->pan(), -50);
        send({Kind::Mute, 1, 0, true, {}});
        QVERIFY(mixer.isMuted(QStringLiteral("A2")));
        QVERIFY(state.lights.at("mute:1"));
        send({Kind::Solo, 0, 0, true, {}});
        QVERIFY(mixer.isSoloed(QStringLiteral("A1")));
        send({Kind::Solo, 0, 0, true, {}});
        QVERIFY(!mixer.isSoloed(QStringLiteral("A1")));
        // Edit Settings maps F1 to Step Forward one frame; F1 on the surface steps the Record monitor.
        window.setControllerButtonsHook([](QDialog& d) {
            for (QComboBox* box : d.findChildren<QComboBox*>()) {
                if (box->accessibleName() == QLatin1String("F1")) box->setCurrentIndex(box->findData(QStringLiteral("move.step_forward_one_frame")));
            }
            return true;
        });
        window.editControllerButtons();
        window.composer().setActiveMonitor(MonitorId::Record);
        const std::int64_t before = window.composer().state(MonitorId::Record).position();
        send({Kind::Button, -1, 0, true, "F1"});
        QCOMPARE(window.composer().state(MonitorId::Record).position(), before + 1);
        // The jog wheel steps back two.
        send({Kind::Jog, -1, -2.0, false, {}});
        QCOMPARE(window.composer().state(MonitorId::Record).position(), before - 1);
        // Bank right by one: strip 1 is A2.
        send({Kind::Bank, -1, 1.0, false, {}});
        QCOMPARE(state.texts.at(0), std::string("A2"));
        // The controller set to None closes it.
        window.settings().setValue(QStringLiteral("Controller"), QStringLiteral("controller"), QStringLiteral("none"));
        QCoreApplication::processEvents();
        QVERIFY(!window.controlSurface());
    }
};

QTEST_MAIN(TestControlSurface)
#include "tst_control_surface.moc"
