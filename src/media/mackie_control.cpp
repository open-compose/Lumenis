// Mackie Control over MIDI (lumenis/media/mackie_control.h). Page numbers are the Logic Control owner's manual's.
#include "lumenis/media/mackie_control.h"

#include "lumenis/media/midi.h"

#include <QObject>
#include <QString>

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

namespace lumenis::media {

namespace {

// <Hdr>: F0 00 00 66 <model> (p.169). Model 10 is Logic Control, 11 Logic Control XT; we answer with the model the
// surface names itself in its messages.
constexpr unsigned char kSysEx = 0xF0;
constexpr unsigned char kEnd = 0xF7;

// The fader scale's marks ("silk screen lines are scaled to: +6 dB, +3 dB, 0 dB, -5 dB ... -60 dB, -inf", Appendix A).
constexpr std::array<double, 15> kMarks{6, 3, 0, -5, -10, -15, -20, -25, -30, -35, -40, -45, -50, -60, -144};

// Switch and LED IDs (Appendix C, p.181-183).
constexpr int kSolo = 0x08;
constexpr int kMute = 0x10;
constexpr int kSelect = 0x18;
constexpr int kBankLeft = 0x2E;
constexpr int kBankRight = 0x2F;
constexpr int kChannelLeft = 0x30;
constexpr int kChannelRight = 0x31;
constexpr int kF1 = 0x36;
constexpr int kRewind = 0x5B;
constexpr int kFastForward = 0x5C;
constexpr int kStop = 0x5D;
constexpr int kPlay = 0x5E;
constexpr int kRecord = 0x5F;
constexpr int kTouch = 0x68;

// The other switches, by the names the Controller setting maps to commands.
const std::vector<std::pair<int, std::string>>& namedSwitches() {
    static const std::vector<std::pair<int, std::string>> names{
        {0x4A, "Read/Off"}, {0x4B, "Write"},   {0x4C, "Trim"},      {0x4D, "Touch"},      {0x4E, "Latch"},        {0x4F, "Group"},
        {0x50, "Save"},     {0x51, "Undo"},    {0x52, "Cancel"},    {0x53, "Enter"},      {0x54, "Marker"},       {0x55, "Nudge"},
        {0x56, "Cycle"},    {0x57, "Drop"},    {0x58, "Replace"},   {0x59, "Click"},      {0x5A, "Solo"},         {0x60, "Cursor Up"},
        {0x61, "Cursor Down"}, {0x62, "Cursor Left"}, {0x63, "Cursor Right"}, {0x64, "Zoom"}, {0x65, "Scrub"}, {0x66, "User Switch A"},
        {0x67, "User Switch B"}, {0x32, "Flip"}, {0x33, "Global View"}, {0x34, "Name/Value"}, {0x35, "SMPTE/Beats"}};
    return names;
}

std::string switchName(int id) {
    if (id >= kF1 && id < kF1 + 8) return "F" + std::to_string(id - kF1 + 1);
    for (const auto& [i, n] : namedSwitches()) {
        if (i == id) return n;
    }
    return {};
}

// A relative controller's delta (0 s v v v v v v): s set is counter-clockwise (p.173, p.175).
int delta(unsigned char value) { return (value & 0x40) ? -static_cast<int>(value & 0x3F) : static_cast<int>(value & 0x3F); }

class MackieSession : public ext::ControlSurfaceSession {
public:
    explicit MackieSession(std::unique_ptr<MidiConnection> midi) : midi_(std::move(midi)) {
        midi_->setReceiver([this](const std::vector<unsigned char>& m) { receive(m); });
        // Ask the surface to name itself (Device Query, p.170); a Logic Control then sends its Host Connection Query.
        sendSysEx({0x00});
    }
    ~MackieSession() override { midi_->setReceiver({}); }

    void setEventHandler(std::function<void(const ext::ControlSurfaceEvent&)> handler) override {
        const std::lock_guard<std::mutex> lock(mutex_);
        handler_ = std::move(handler);
    }
    // Fader: Ei ll hh, the 10-bit position in the high bits of 14 (p.172).
    void setFader(int strip, double db) override {
        if (strip < 0 || strip > 8) return;
        const int value = mackieFaderPosition(db) << 4;
        midi_->send({static_cast<unsigned char>(0xE0 | strip), static_cast<unsigned char>(value & 0x7F),
                     static_cast<unsigned char>((value >> 7) & 0x7F)});
    }
    // V-Pot LED ring: B0 3i XX, mode 0 (a single dot), positions 1 to 11 left to right (p.173).
    void setPan(int strip, double pan) override {
        if (strip < 0 || strip > 7) return;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            pans_[static_cast<std::size_t>(strip)] = std::clamp(pan, -100.0, 100.0);
        }
        const int position = 1 + static_cast<int>(std::lround((std::clamp(pan, -100.0, 100.0) + 100.0) / 20.0));
        midi_->send({0xB0, static_cast<unsigned char>(0x30 | strip), static_cast<unsigned char>(position)});
    }
    void setLight(const std::string& name, int strip, bool on) override {
        int id = -1;
        if (name == "solo" && strip >= 0 && strip < 8) id = kSolo + strip;
        else if (name == "mute" && strip >= 0 && strip < 8) id = kMute + strip;
        else if (name == "select" && strip >= 0 && strip < 8) id = kSelect + strip;
        else if (name == "play") id = kPlay;
        else if (name == "stop") id = kStop;
        else if (name == "record") id = kRecord;
        if (id < 0) return;
        midi_->send({0x90, static_cast<unsigned char>(id), static_cast<unsigned char>(on ? 0x7F : 0x00)});
    }
    // The upper line of the LCD above the strip: 7 characters each, "use only the first six characters per channel to
    // leave space between channel text" (p.176).
    void setText(int strip, const std::string& text) override {
        if (strip < 0 || strip > 7) return;
        std::vector<unsigned char> data{0x12, static_cast<unsigned char>(strip * 7)};
        for (int i = 0; i < 7; ++i) {
            const char c = i < 6 && i < static_cast<int>(text.size()) ? text[static_cast<std::size_t>(i)] : ' ';
            data.push_back(static_cast<unsigned char>(c >= 0x20 && c < 0x7F ? c : ' '));
        }
        sendSysEx(data);
    }
    // Metering: D0 (0 h h h l l l l), levels 0 to C for 0% to 100% (p.179); ours: -60 dBFS to 0 dBFS.
    void setMeter(int strip, double dbfs) override {
        if (strip < 0 || strip > 7) return;
        const int level = std::clamp(static_cast<int>(std::lround((dbfs + 60.0) / 60.0 * 12.0)), 0, 12);
        midi_->send({0xD0, static_cast<unsigned char>((strip << 4) | level)});
    }

private:
    void sendSysEx(const std::vector<unsigned char>& body) {
        std::vector<unsigned char> m{kSysEx, 0x00, 0x00, 0x66, model_};
        m.insert(m.end(), body.begin(), body.end());
        m.push_back(kEnd);
        midi_->send(m);
    }
    void post(const ext::ControlSurfaceEvent& e) {
        std::function<void(const ext::ControlSurfaceEvent&)> h;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            h = handler_;
        }
        if (h) h(e);
    }
    void receive(const std::vector<unsigned char>& m) {
        using Kind = ext::ControlSurfaceEvent::Kind;
        if (m.empty()) return;
        const unsigned char status = m[0];
        // The handshake (p.170): a Host Connection Query gets the Host Connection Reply with the same serial number
        // and the response to its challenge.
        if (status == kSysEx && m.size() >= 6 && m[1] == 0x00 && m[2] == 0x00 && m[3] == 0x66) {
            model_ = m[4];
            if (m[5] == 0x01 && m.size() >= 6 + 7 + 4) {
                unsigned char challenge[4] = {m[13], m[14], m[15], m[16]};
                unsigned char response[4];
                mackieResponse(challenge, response);
                std::vector<unsigned char> reply{0x02};
                reply.insert(reply.end(), m.begin() + 6, m.begin() + 13);
                reply.insert(reply.end(), response, response + 4);
                sendSysEx(reply);
            }
            return;
        }
        if ((status & 0xF0) == 0xE0 && m.size() >= 3) {
            const int strip = status & 0x0F;
            const int value = ((m[2] << 7) | m[1]) >> 4;
            if (strip < 8) post({Kind::Fader, strip, mackieFaderDb(value), false, {}});
            return;
        }
        if (status == 0x90 && m.size() >= 3) {
            const int id = m[1];
            const bool pressed = m[2] != 0;
            if (id >= kSolo && id < kSolo + 8) post({Kind::Solo, id - kSolo, 0, pressed, {}});
            else if (id >= kMute && id < kMute + 8) post({Kind::Mute, id - kMute, 0, pressed, {}});
            else if (id >= kSelect && id < kSelect + 8) post({Kind::Select, id - kSelect, 0, pressed, {}});
            else if (id >= kTouch && id < kTouch + 8) post({Kind::FaderTouch, id - kTouch, 0, pressed, {}});
            else if (!pressed) return;
            else if (id == kBankLeft) post({Kind::Bank, -1, -8, true, {}});
            else if (id == kBankRight) post({Kind::Bank, -1, 8, true, {}});
            else if (id == kChannelLeft) post({Kind::Bank, -1, -1, true, {}});
            else if (id == kChannelRight) post({Kind::Bank, -1, 1, true, {}});
            else if (id == kPlay) post({Kind::Transport, -1, 0, true, "play"});
            else if (id == kStop) post({Kind::Transport, -1, 0, true, "stop"});
            else if (id == kRewind) post({Kind::Transport, -1, 0, true, "rewind"});
            else if (id == kFastForward) post({Kind::Transport, -1, 0, true, "fastForward"});
            else if (id == kRecord) post({Kind::Transport, -1, 0, true, "record"});
            else if (const std::string name = switchName(id); !name.empty()) post({Kind::Button, -1, 0, true, name});
            return;
        }
        if (status == 0xB0 && m.size() >= 3) {
            const int cc = m[1];
            // V-Pots turn the pan, two steps a tick (ours); the jog wheel steps frames.
            if (cc >= 0x10 && cc < 0x18) {
                const std::size_t strip = static_cast<std::size_t>(cc - 0x10);
                double pan = 0;
                {
                    const std::lock_guard<std::mutex> lock(mutex_);
                    pans_[strip] = std::clamp(pans_[strip] + 2.0 * delta(m[2]), -100.0, 100.0);
                    pan = pans_[strip];
                }
                post({Kind::Pan, static_cast<int>(strip), pan, false, {}});
            } else if (cc == 0x3C) {
                post({Kind::Jog, -1, static_cast<double>(delta(m[2])), false, {}});
            }
        }
    }

    std::unique_ptr<MidiConnection> midi_;
    std::mutex mutex_;
    std::function<void(const ext::ControlSurfaceEvent&)> handler_;
    std::array<double, 8> pans_{};
    unsigned char model_ = 0x10;
};

} // namespace

double mackieFaderDb(int position) {
    const double at = std::clamp(1023 - position, 0, 1023) / 1023.0 * static_cast<double>(kMarks.size() - 1);
    const auto i = static_cast<std::size_t>(std::floor(at));
    if (i + 1 >= kMarks.size()) return kMarks.back();
    const double f = at - static_cast<double>(i);
    return kMarks[i] + (kMarks[i + 1] - kMarks[i]) * f;
}

int mackieFaderPosition(double db) {
    db = std::clamp(db, kMarks.back(), kMarks.front());
    for (std::size_t i = 0; i + 1 < kMarks.size(); ++i) {
        if (db <= kMarks[i] && db >= kMarks[i + 1]) {
            const double f = (kMarks[i] - db) / (kMarks[i] - kMarks[i + 1]);
            const double at = (static_cast<double>(i) + f) / static_cast<double>(kMarks.size() - 1);
            return 1023 - static_cast<int>(std::lround(at * 1023.0));
        }
    }
    return 0;
}

void mackieResponse(const unsigned char l[4], unsigned char r[4]) {
    const int l1 = l[0], l2 = l[1], l3 = l[2], l4 = l[3];
    r[0] = static_cast<unsigned char>(0x7F & (l1 + (l2 ^ 0xa) - l4));
    r[1] = static_cast<unsigned char>(0x7F & ((l3 >> 4) ^ (l1 + l4)));
    r[2] = static_cast<unsigned char>(0x7F & ((l4 - (l3 << 2)) ^ (l1 | l2)));
    r[3] = static_cast<unsigned char>(0x7F & (l2 - l3 + (0xF0 ^ (l4 << 4))));
}

ext::ProviderInfo MackieControlProvider::info() const {
    return {"org.cutthulhu.mackie-control", "Mackie Control over MIDI", ext::Category::ControlSurface, ext::LicenseTier::OpenSource,
            "Cutthulhu", "1"};
}

std::vector<ext::ControlSurfaceInfo> MackieControlProvider::surfaces() const {
    ext::ControlSurfaceInfo s;
    s.id = "mackie-control";
    s.name = "Mackie Control";
    for (const MidiPortInfo& p : midiPorts()) s.ports.push_back(p.name.toStdString());
    s.strips = 8;
    for (int i = 1; i <= 8; ++i) s.buttons.push_back("F" + std::to_string(i));
    for (const auto& [id, name] : namedSwitches()) s.buttons.push_back(name);
    return {s};
}

std::unique_ptr<ext::ControlSurfaceSession> MackieControlProvider::open(const std::string&, const std::string& port, std::string* error) {
    QString id;
    for (const MidiPortInfo& p : midiPorts()) {
        if (p.name.toStdString() == port) id = p.id;
    }
    if (id.isEmpty()) {
        if (error) *error = QObject::tr("Choose the MIDI port the surface is on (the Controller setting's Port).").toStdString();
        return nullptr;
    }
    QString why;
    auto midi = openMidiPort(id, &why);
    if (!midi) {
        if (error) *error = why.toStdString();
        return nullptr;
    }
    return std::make_unique<MackieSession>(std::move(midi));
}

} // namespace lumenis::media
