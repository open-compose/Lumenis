// MIDI and Mackie Control (16.6b; docs/spec/control-surfaces.md): the MIDI parser, the fader scale, the Logic Control
// manual's handshake, and a Mackie Control session on a virtual MIDI port, each message both ways.
#include "lumenis/media/mackie_control.h"
#include "lumenis/media/midi.h"

#include <QtTest>

#include <mutex>

using namespace lumenis;
using namespace lumenis::media;

namespace {

using Bytes = std::vector<unsigned char>;

// What the virtual port saw, and the way to talk to the session as the surface.
struct Wire {
    std::mutex mutex;
    std::vector<Bytes> sent;
    std::function<void(const Bytes&)> receiver;
    void fromSurface(const Bytes& m) {
        std::function<void(const Bytes&)> r;
        {
            const std::lock_guard<std::mutex> lock(mutex);
            r = receiver;
        }
        if (r) r(m);
    }
    Bytes last() {
        const std::lock_guard<std::mutex> lock(mutex);
        return sent.empty() ? Bytes() : sent.back();
    }
};

class WireConnection : public MidiConnection {
public:
    explicit WireConnection(Wire& w) : w_(w) {}
    bool send(const Bytes& m) override {
        const std::lock_guard<std::mutex> lock(w_.mutex);
        w_.sent.push_back(m);
        return true;
    }
    void setReceiver(std::function<void(const Bytes&)> r) override {
        const std::lock_guard<std::mutex> lock(w_.mutex);
        w_.receiver = std::move(r);
    }

private:
    Wire& w_;
};

} // namespace

class TestMackie : public QObject {
    Q_OBJECT
private slots:
    void parser() {
        std::vector<Bytes> got;
        MidiParser p([&](const Bytes& m) { got.push_back(m); });
        // Running status, a SysEx with a Real-Time byte inside it, a System Common message.
        const Bytes stream{0x90, 0x08, 0x7F, 0x09, 0x00, 0xF0, 0x00, 0xF8, 0x66, 0xF7, 0xE1, 0x10, 0x20, 0xF1, 0x05};
        p.feed(stream.data(), stream.size());
        QCOMPARE(got.size(), std::size_t(6));
        QVERIFY((got[0] == Bytes{0x90, 0x08, 0x7F}));
        QVERIFY((got[1] == Bytes{0x90, 0x09, 0x00}));
        QVERIFY((got[2] == Bytes{0xF8}));
        QVERIFY((got[3] == Bytes{0xF0, 0x00, 0x66, 0xF7}));
        QVERIFY((got[4] == Bytes{0xE1, 0x10, 0x20}));
        QVERIFY((got[5] == Bytes{0xF1, 0x05}));
        // Split across feeds.
        got.clear();
        const Bytes a{0xB0, 0x10};
        const Bytes b{0x41};
        p.feed(a.data(), a.size());
        p.feed(b.data(), b.size());
        QCOMPARE(got.size(), std::size_t(1));
    }

    void faderScaleAndHandshake() {
        QCOMPARE(mackieFaderDb(1023), 6.0);
        QVERIFY(mackieFaderDb(0) < -100);
        const int unity = mackieFaderPosition(0.0);
        QVERIFY(std::abs(mackieFaderDb(unity)) < 0.1);
        for (double db : {6.0, 0.0, -7.5, -30.0, -55.0}) QVERIFY(std::abs(mackieFaderDb(mackieFaderPosition(db)) - db) < 0.2);
        QVERIFY(mackieFaderPosition(-3.0) < unity);
        // The manual's algorithm (p.170), worked by hand for 12 34 56 07.
        const unsigned char challenge[4] = {0x12, 0x34, 0x56, 0x07};
        unsigned char response[4];
        mackieResponse(challenge, response);
        QCOMPARE(int(response[0]), 0x49);
        QCOMPARE(int(response[1]), 0x1C);
        QCOMPARE(int(response[2]), 0x19);
        QCOMPARE(int(response[3]), 0x5E);
    }

    void session() {
        Wire wire;
        setVirtualMidiPort(QStringLiteral("Test MCU"), [&wire] { return std::make_unique<WireConnection>(wire); });
        MackieControlProvider provider;
        const auto surfaces = provider.surfaces();
        QCOMPARE(surfaces.size(), std::size_t(1));
        QVERIFY(std::find(surfaces[0].ports.begin(), surfaces[0].ports.end(), "Test MCU") != surfaces[0].ports.end());
        QVERIFY(std::find(surfaces[0].buttons.begin(), surfaces[0].buttons.end(), "F8") != surfaces[0].buttons.end());
        std::string why;
        QVERIFY(!provider.open("mackie-control", "Nowhere", &why));
        auto s = provider.open("mackie-control", "Test MCU", &why);
        QVERIFY2(s, why.c_str());
        // Device Query on opening.
        QVERIFY((wire.last() == Bytes{0xF0, 0x00, 0x00, 0x66, 0x10, 0x00, 0xF7}));
        std::vector<ext::ControlSurfaceEvent> events;
        s->setEventHandler([&](const ext::ControlSurfaceEvent& e) { events.push_back(e); });
        using Kind = ext::ControlSurfaceEvent::Kind;

        // A Host Connection Query (model 14) gets the reply with its serial number and response, in its model.
        wire.fromSurface({0xF0, 0x00, 0x00, 0x66, 0x14, 0x01, 'S', 'E', 'R', 'I', 'A', 'L', '1', 0x12, 0x34, 0x56, 0x07, 0xF7});
        QVERIFY((wire.last() == Bytes{0xF0, 0x00, 0x00, 0x66, 0x14, 0x02, 'S', 'E', 'R', 'I', 'A', 'L', '1', 0x49, 0x1C, 0x19, 0x5E, 0xF7}));

        // From the surface.
        const int unity = mackieFaderPosition(0.0) << 4;
        wire.fromSurface({0xE2, static_cast<unsigned char>(unity & 0x7F), static_cast<unsigned char>(unity >> 7)});
        QCOMPARE(events.back().kind, Kind::Fader);
        QCOMPARE(events.back().strip, 2);
        QVERIFY(std::abs(events.back().value) < 0.2);
        wire.fromSurface({0x90, 0x08, 0x7F});
        QCOMPARE(events.back().kind, Kind::Solo);
        QCOMPARE(events.back().strip, 0);
        QVERIFY(events.back().pressed);
        wire.fromSurface({0x90, 0x11, 0x7F});
        QCOMPARE(events.back().kind, Kind::Mute);
        QCOMPARE(events.back().strip, 1);
        wire.fromSurface({0x90, 0x6A, 0x7F});
        QCOMPARE(events.back().kind, Kind::FaderTouch);
        QCOMPARE(events.back().strip, 2);
        wire.fromSurface({0x90, 0x5E, 0x7F});
        QCOMPARE(events.back().kind, Kind::Transport);
        QCOMPARE(events.back().name, std::string("play"));
        const std::size_t before = events.size();
        wire.fromSurface({0x90, 0x5E, 0x00}); // a transport button released: nothing
        QCOMPARE(events.size(), before);
        wire.fromSurface({0x90, 0x36, 0x7F});
        QCOMPARE(events.back().kind, Kind::Button);
        QCOMPARE(events.back().name, std::string("F1"));
        wire.fromSurface({0x90, 0x54, 0x7F});
        QCOMPARE(events.back().name, std::string("Marker"));
        wire.fromSurface({0x90, 0x2F, 0x7F});
        QCOMPARE(events.back().kind, Kind::Bank);
        QCOMPARE(events.back().value, 8.0);
        wire.fromSurface({0xB0, 0x10, 0x03}); // V-Pot 1 three ticks clockwise
        QCOMPARE(events.back().kind, Kind::Pan);
        QCOMPARE(events.back().value, 6.0);
        wire.fromSurface({0xB0, 0x10, 0x41}); // one tick back
        QCOMPARE(events.back().value, 4.0);
        wire.fromSurface({0xB0, 0x3C, 0x42}); // the jog wheel two ticks back
        QCOMPARE(events.back().kind, Kind::Jog);
        QCOMPARE(events.back().value, -2.0);

        // To the surface.
        s->setFader(0, 0.0);
        QVERIFY((wire.last() == Bytes{0xE0, static_cast<unsigned char>(unity & 0x7F), static_cast<unsigned char>(unity >> 7)}));
        s->setLight("mute", 1, true);
        QVERIFY((wire.last() == Bytes{0x90, 0x11, 0x7F}));
        s->setLight("play", -1, false);
        QVERIFY((wire.last() == Bytes{0x90, 0x5E, 0x00}));
        s->setText(1, "Dialogue");
        QVERIFY((wire.last() == Bytes{0xF0, 0x00, 0x00, 0x66, 0x14, 0x12, 7, 'D', 'i', 'a', 'l', 'o', 'g', ' ', 0xF7}));
        s->setPan(3, 0.0);
        QVERIFY((wire.last() == Bytes{0xB0, 0x33, 6}));
        s->setMeter(2, -30.0);
        QVERIFY((wire.last() == Bytes{0xD0, (2 << 4) | 6}));
        s.reset();
        setVirtualMidiPort(QStringLiteral("Test MCU"), {});
        QVERIFY(provider.surfaces()[0].ports.empty() || provider.surfaces()[0].ports.front() != "Test MCU");
    }
};

QTEST_GUILESS_MAIN(TestMackie)
#include "tst_mackie.moc"
