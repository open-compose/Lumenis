#pragma once

#include <QList>
#include <QString>

#include <functional>
#include <memory>
#include <vector>

// MIDI ports on each system (ROADMAP 16.6b; docs/spec/control-surfaces.md "MIDI"): Linux's ALSA raw MIDI devices
// (/dev/snd/midiC*D*), macOS's CoreMIDI and Windows' multimedia MIDI API, all part of the operating system, so no library
// is bundled. A port is an input and an output of one name (a control surface talks both ways). Tests add virtual ports.
namespace lumenis::media {

// Splits a byte stream into whole MIDI messages: channel messages with running status, System Exclusive from F0 to F7,
// System Common and Real-Time messages; Real-Time bytes inside SysEx are passed on alone.
class MidiParser {
public:
    using Sink = std::function<void(const std::vector<unsigned char>& message)>;
    explicit MidiParser(Sink sink) : sink_(std::move(sink)) {}
    void feed(const unsigned char* bytes, std::size_t count);

private:
    Sink sink_;
    std::vector<unsigned char> message_;
    unsigned char running_ = 0;
    std::size_t needed_ = 0;
    bool sysex_ = false;
};

// An open port. send() takes whole messages; the receiver gets whole messages on the port's own thread.
class MidiConnection {
public:
    virtual ~MidiConnection() = default;
    virtual bool send(const std::vector<unsigned char>& message) = 0;
    virtual void setReceiver(std::function<void(const std::vector<unsigned char>& message)> receiver) = 0;
};

struct MidiPortInfo {
    QString id;   // what openMidiPort takes
    QString name; // shown in the Port menu
};

// The ports with both an input and an output.
QList<MidiPortInfo> midiPorts();
std::unique_ptr<MidiConnection> openMidiPort(const QString& id, QString* error = nullptr);

// Tests: a port of this name, listed first, opened through `factory` (empty removes it).
void setVirtualMidiPort(const QString& name, std::function<std::unique_ptr<MidiConnection>()> factory);

} // namespace lumenis::media
