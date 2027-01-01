// MIDI ports on each system (lumenis/media/midi.h). Linux: the ALSA raw MIDI device files, read on a thread of our own.
// macOS: CoreMIDI, whose read callback runs on its own thread. Windows: the multimedia MIDI API (winmm), whose callback
// runs on a system thread. Each hands bytes to a MidiParser, which gives whole messages to the receiver.
#include "lumenis/media/midi.h"

#include <QDir>
#include <QFile>
#include <QMap>
#include <QObject>
#include <QRegularExpression>

#include <atomic>
#include <mutex>
#include <thread>

#if defined(__linux__)
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <CoreMIDI/CoreMIDI.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

namespace lumenis::media {

// ---------------------------------------------------------------- parser

namespace {
// Data bytes a channel or System Common status takes.
std::size_t dataBytes(unsigned char status) {
    switch (status & 0xF0) {
    case 0x80: case 0x90: case 0xA0: case 0xB0: case 0xE0: return 2;
    case 0xC0: case 0xD0: return 1;
    default: break;
    }
    switch (status) {
    case 0xF1: case 0xF3: return 1;
    case 0xF2: return 2;
    default: return 0;
    }
}
} // namespace

void MidiParser::feed(const unsigned char* bytes, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) {
        const unsigned char b = bytes[i];
        if (b >= 0xF8) { // Real-Time: alone, anywhere
            sink_({b});
            continue;
        }
        if (b == 0xF0) {
            sysex_ = true;
            message_ = {b};
            continue;
        }
        if (sysex_) {
            message_.push_back(b);
            if (b == 0xF7) {
                sysex_ = false;
                sink_(message_);
                message_.clear();
            } else if (b & 0x80) { // a status inside SysEx ends it unfinished
                sysex_ = false;
                message_.clear();
                --i;
            }
            continue;
        }
        if (b & 0x80) {
            message_ = {b};
            needed_ = dataBytes(b);
            running_ = b < 0xF0 ? b : 0;
            if (needed_ == 0) {
                sink_(message_);
                message_.clear();
            }
            continue;
        }
        // A data byte: running status starts a new message.
        if (message_.empty()) {
            if (!running_) continue;
            message_ = {running_};
            needed_ = dataBytes(running_);
        }
        message_.push_back(b);
        if (message_.size() == needed_ + 1) {
            sink_(message_);
            message_.clear();
        }
    }
}

// ---------------------------------------------------------------- virtual ports

namespace {
std::mutex& virtualMutex() {
    static std::mutex m;
    return m;
}
QMap<QString, std::function<std::unique_ptr<MidiConnection>()>>& virtualPorts() {
    static QMap<QString, std::function<std::unique_ptr<MidiConnection>()>> ports;
    return ports;
}
const QString kVirtual = QStringLiteral("virtual:");
} // namespace

void setVirtualMidiPort(const QString& name, std::function<std::unique_ptr<MidiConnection>()> factory) {
    const std::lock_guard<std::mutex> lock(virtualMutex());
    if (factory) virtualPorts().insert(name, std::move(factory));
    else virtualPorts().remove(name);
}

// ---------------------------------------------------------------- Linux: ALSA raw MIDI device files

#if defined(__linux__)
namespace {

class RawMidiConnection : public MidiConnection {
public:
    explicit RawMidiConnection(int fd) : fd_(fd), parser_([this](const std::vector<unsigned char>& m) { deliver(m); }) {
        if (::pipe(wake_) != 0) wake_[0] = wake_[1] = -1;
        reader_ = std::thread([this] { run(); });
    }
    ~RawMidiConnection() override {
        stop_ = true;
        if (wake_[1] >= 0) {
            const char c = 0;
            [[maybe_unused]] const auto n = ::write(wake_[1], &c, 1);
        }
        if (reader_.joinable()) reader_.join();
        for (int fd : {wake_[0], wake_[1], fd_}) {
            if (fd >= 0) ::close(fd);
        }
    }
    bool send(const std::vector<unsigned char>& message) override {
        std::size_t done = 0;
        while (done < message.size()) {
            const ssize_t n = ::write(fd_, message.data() + done, message.size() - done);
            if (n <= 0) return false;
            done += static_cast<std::size_t>(n);
        }
        return true;
    }
    void setReceiver(std::function<void(const std::vector<unsigned char>&)> receiver) override {
        const std::lock_guard<std::mutex> lock(mutex_);
        receiver_ = std::move(receiver);
    }

private:
    void deliver(const std::vector<unsigned char>& m) {
        std::function<void(const std::vector<unsigned char>&)> r;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            r = receiver_;
        }
        if (r) r(m);
    }
    void run() {
        unsigned char buffer[256];
        while (!stop_) {
            pollfd fds[2] = {{fd_, POLLIN, 0}, {wake_[0], POLLIN, 0}};
            if (::poll(fds, wake_[0] >= 0 ? 2 : 1, 200) <= 0) continue;
            if (fds[1].revents & POLLIN) break;
            if (!(fds[0].revents & POLLIN)) continue;
            const ssize_t n = ::read(fd_, buffer, sizeof buffer);
            if (n > 0) parser_.feed(buffer, static_cast<std::size_t>(n));
        }
    }
    int fd_ = -1;
    int wake_[2] = {-1, -1};
    std::atomic<bool> stop_{false};
    std::mutex mutex_;
    std::function<void(const std::vector<unsigned char>&)> receiver_;
    MidiParser parser_;
    std::thread reader_;
};

} // namespace

static QList<MidiPortInfo> systemMidiPorts() {
    QList<MidiPortInfo> out;
    const QDir snd(QStringLiteral("/dev/snd"));
    static const QRegularExpression name(QStringLiteral("^midiC(\\d+)D(\\d+)$"));
    for (const QString& f : snd.entryList({QStringLiteral("midiC*D*")}, QDir::System | QDir::Files, QDir::Name)) {
        const auto m = name.match(f);
        if (!m.hasMatch()) continue;
        // /proc/asound/card<N>/id names the card.
        QString shown = f;
        QFile id(QStringLiteral("/proc/asound/card%1/id").arg(m.captured(1)));
        if (id.open(QIODevice::ReadOnly)) shown = QStringLiteral("%1 %2").arg(QString::fromUtf8(id.readAll()).trimmed(), m.captured(2));
        out << MidiPortInfo{snd.filePath(f), shown};
    }
    return out;
}

static std::unique_ptr<MidiConnection> openSystemMidiPort(const QString& id, QString* error) {
    const int fd = ::open(QFile::encodeName(id).constData(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        if (error) *error = QObject::tr("The MIDI port %1 cannot be opened.").arg(id);
        return nullptr;
    }
    // Writes block until sent; reads are polled.
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) & ~O_NONBLOCK);
    return std::make_unique<RawMidiConnection>(fd);
}

// ---------------------------------------------------------------- macOS: CoreMIDI

#elif defined(__APPLE__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
namespace {

QString endpointName(MIDIEndpointRef e) {
    CFStringRef s = nullptr;
    if (MIDIObjectGetStringProperty(e, kMIDIPropertyDisplayName, &s) != noErr || !s) return {};
    const QString name = QString::fromCFString(s);
    CFRelease(s);
    return name;
}

class CoreMidiConnection : public MidiConnection {
public:
    CoreMidiConnection(MIDIEndpointRef source, MIDIEndpointRef destination)
        : destination_(destination), parser_([this](const std::vector<unsigned char>& m) { deliver(m); }) {
        MIDIClientCreate(CFSTR("Cutthulhu"), nullptr, nullptr, &client_);
        MIDIInputPortCreate(client_, CFSTR("Cutthulhu In"), &CoreMidiConnection::read, this, &in_);
        MIDIOutputPortCreate(client_, CFSTR("Cutthulhu Out"), &out_);
        MIDIPortConnectSource(in_, source, nullptr);
        source_ = source;
    }
    ~CoreMidiConnection() override {
        MIDIPortDisconnectSource(in_, source_);
        MIDIPortDispose(in_);
        MIDIPortDispose(out_);
        MIDIClientDispose(client_);
    }
    bool send(const std::vector<unsigned char>& message) override {
        std::vector<Byte> buffer(message.size() + 256);
        auto* list = reinterpret_cast<MIDIPacketList*>(buffer.data());
        MIDIPacket* packet = MIDIPacketListInit(list);
        packet = MIDIPacketListAdd(list, buffer.size(), packet, 0, message.size(), message.data());
        return packet && MIDISend(out_, destination_, list) == noErr;
    }
    void setReceiver(std::function<void(const std::vector<unsigned char>&)> receiver) override {
        const std::lock_guard<std::mutex> lock(mutex_);
        receiver_ = std::move(receiver);
    }

private:
    static void read(const MIDIPacketList* list, void* self, void*) {
        auto* me = static_cast<CoreMidiConnection*>(self);
        const MIDIPacket* p = &list->packet[0];
        for (UInt32 i = 0; i < list->numPackets; ++i) {
            me->parser_.feed(p->data, p->length);
            p = MIDIPacketNext(p);
        }
    }
    void deliver(const std::vector<unsigned char>& m) {
        std::function<void(const std::vector<unsigned char>&)> r;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            r = receiver_;
        }
        if (r) r(m);
    }
    MIDIClientRef client_ = 0;
    MIDIPortRef in_ = 0;
    MIDIPortRef out_ = 0;
    MIDIEndpointRef source_ = 0;
    MIDIEndpointRef destination_ = 0;
    std::mutex mutex_;
    std::function<void(const std::vector<unsigned char>&)> receiver_;
    MidiParser parser_;
};

} // namespace

static QList<MidiPortInfo> systemMidiPorts() {
    QList<MidiPortInfo> out;
    QStringList destinations;
    for (ItemCount i = 0; i < MIDIGetNumberOfDestinations(); ++i) destinations << endpointName(MIDIGetDestination(i));
    for (ItemCount i = 0; i < MIDIGetNumberOfSources(); ++i) {
        const QString name = endpointName(MIDIGetSource(i));
        if (!name.isEmpty() && destinations.contains(name)) out << MidiPortInfo{name, name};
    }
    return out;
}

static std::unique_ptr<MidiConnection> openSystemMidiPort(const QString& id, QString* error) {
    MIDIEndpointRef source = 0;
    MIDIEndpointRef destination = 0;
    for (ItemCount i = 0; i < MIDIGetNumberOfSources(); ++i) {
        if (endpointName(MIDIGetSource(i)) == id) source = MIDIGetSource(i);
    }
    for (ItemCount i = 0; i < MIDIGetNumberOfDestinations(); ++i) {
        if (endpointName(MIDIGetDestination(i)) == id) destination = MIDIGetDestination(i);
    }
    if (!source || !destination) {
        if (error) *error = QObject::tr("The MIDI port %1 cannot be opened.").arg(id);
        return nullptr;
    }
    return std::make_unique<CoreMidiConnection>(source, destination);
}
#pragma clang diagnostic pop

// ---------------------------------------------------------------- Windows: the multimedia MIDI API

#elif defined(_WIN32)
namespace {

class WinMidiConnection : public MidiConnection {
public:
    explicit WinMidiConnection(HMIDIOUT out) : out_(out), parser_([this](const std::vector<unsigned char>& m) { deliver(m); }) {}
    // The input opened with this connection as its instance: System Exclusive comes into buffers handed to the driver.
    void start(HMIDIIN in) {
        in_ = in;
        for (auto& b : buffers_) {
            b.data.resize(1024);
            b.header = {};
            b.header.lpData = reinterpret_cast<LPSTR>(b.data.data());
            b.header.dwBufferLength = static_cast<DWORD>(b.data.size());
            midiInPrepareHeader(in_, &b.header, sizeof(MIDIHDR));
            midiInAddBuffer(in_, &b.header, sizeof(MIDIHDR));
        }
        midiInStart(in_);
    }
    ~WinMidiConnection() override {
        closing_ = true;
        if (in_) {
            midiInStop(in_);
            midiInReset(in_);
            for (auto& b : buffers_) midiInUnprepareHeader(in_, &b.header, sizeof(MIDIHDR));
            midiInClose(in_);
        }
        midiOutReset(out_);
        midiOutClose(out_);
    }
    bool send(const std::vector<unsigned char>& message) override {
        if (message.empty()) return false;
        if (message.front() != 0xF0 && message.size() <= 3) {
            DWORD packed = 0;
            for (std::size_t i = 0; i < message.size(); ++i) packed |= static_cast<DWORD>(message[i]) << (8 * i);
            return midiOutShortMsg(out_, packed) == MMSYSERR_NOERROR;
        }
        std::vector<unsigned char> data = message;
        MIDIHDR header{};
        header.lpData = reinterpret_cast<LPSTR>(data.data());
        header.dwBufferLength = static_cast<DWORD>(data.size());
        if (midiOutPrepareHeader(out_, &header, sizeof header) != MMSYSERR_NOERROR) return false;
        const bool ok = midiOutLongMsg(out_, &header, sizeof header) == MMSYSERR_NOERROR;
        while (ok && !(header.dwFlags & MHDR_DONE)) Sleep(1);
        midiOutUnprepareHeader(out_, &header, sizeof header);
        return ok;
    }
    void setReceiver(std::function<void(const std::vector<unsigned char>&)> receiver) override {
        const std::lock_guard<std::mutex> lock(mutex_);
        receiver_ = std::move(receiver);
    }
    static void CALLBACK callback(HMIDIIN, UINT message, DWORD_PTR self, DWORD_PTR p1, DWORD_PTR) {
        auto* me = reinterpret_cast<WinMidiConnection*>(self);
        if (message == MIM_DATA) {
            const unsigned char bytes[3] = {static_cast<unsigned char>(p1 & 0xFF), static_cast<unsigned char>((p1 >> 8) & 0xFF),
                                            static_cast<unsigned char>((p1 >> 16) & 0xFF)};
            const std::lock_guard<std::mutex> lock(me->parseMutex_);
            me->parser_.feed(bytes, 1 + dataBytesOf(bytes[0]));
        } else if (message == MIM_LONGDATA) {
            auto* header = reinterpret_cast<MIDIHDR*>(p1);
            {
                const std::lock_guard<std::mutex> lock(me->parseMutex_);
                me->parser_.feed(reinterpret_cast<unsigned char*>(header->lpData), header->dwBytesRecorded);
            }
            if (!me->closing_) midiInAddBuffer(me->in_, header, sizeof(MIDIHDR));
        }
    }

private:
    static std::size_t dataBytesOf(unsigned char status) {
        switch (status & 0xF0) {
        case 0x80: case 0x90: case 0xA0: case 0xB0: case 0xE0: return 2;
        case 0xC0: case 0xD0: return 1;
        default: return status == 0xF2 ? 2 : (status == 0xF1 || status == 0xF3) ? 1 : 0;
        }
    }
    void deliver(const std::vector<unsigned char>& m) {
        std::function<void(const std::vector<unsigned char>&)> r;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            r = receiver_;
        }
        if (r) r(m);
    }
    struct Buffer {
        std::vector<unsigned char> data;
        MIDIHDR header{};
    };
    HMIDIIN in_ = nullptr;
    HMIDIOUT out_ = nullptr;
    std::atomic<bool> closing_{false};
    std::mutex mutex_;
    std::mutex parseMutex_;
    std::function<void(const std::vector<unsigned char>&)> receiver_;
    MidiParser parser_;
    Buffer buffers_[4];
};

QString inName(UINT i) {
    MIDIINCAPSW caps{};
    return midiInGetDevCapsW(i, &caps, sizeof caps) == MMSYSERR_NOERROR ? QString::fromWCharArray(caps.szPname) : QString();
}
QString outName(UINT i) {
    MIDIOUTCAPSW caps{};
    return midiOutGetDevCapsW(i, &caps, sizeof caps) == MMSYSERR_NOERROR ? QString::fromWCharArray(caps.szPname) : QString();
}

} // namespace

static QList<MidiPortInfo> systemMidiPorts() {
    QList<MidiPortInfo> out;
    QStringList outs;
    for (UINT i = 0; i < midiOutGetNumDevs(); ++i) outs << outName(i);
    for (UINT i = 0; i < midiInGetNumDevs(); ++i) {
        const QString name = inName(i);
        // Windows names a device's output like its input, or with its own suffix: the first output starting alike.
        if (name.isEmpty()) continue;
        for (const QString& o : outs) {
            if (o == name || o.startsWith(name.left(std::max<qsizetype>(name.size() - 3, 1)))) {
                out << MidiPortInfo{name, name};
                break;
            }
        }
    }
    return out;
}

static std::unique_ptr<MidiConnection> openSystemMidiPort(const QString& id, QString* error) {
    UINT inIndex = UINT_MAX;
    UINT outIndex = UINT_MAX;
    for (UINT i = 0; i < midiInGetNumDevs(); ++i) {
        if (inName(i) == id) inIndex = i;
    }
    for (UINT i = 0; i < midiOutGetNumDevs() && inIndex != UINT_MAX; ++i) {
        const QString o = outName(i);
        if (o == id || o.startsWith(id.left(std::max<qsizetype>(id.size() - 3, 1)))) {
            outIndex = i;
            break;
        }
    }
    HMIDIOUT out = nullptr;
    if (inIndex == UINT_MAX || outIndex == UINT_MAX || midiOutOpen(&out, outIndex, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        if (error) *error = QObject::tr("The MIDI port %1 cannot be opened.").arg(id);
        return nullptr;
    }
    // The connection exists before the input opens, so the callback has it from the first message.
    auto made = std::make_unique<WinMidiConnection>(out);
    HMIDIIN in = nullptr;
    if (midiInOpen(&in, inIndex, reinterpret_cast<DWORD_PTR>(&WinMidiConnection::callback), reinterpret_cast<DWORD_PTR>(made.get()),
                   CALLBACK_FUNCTION) != MMSYSERR_NOERROR) {
        if (error) *error = QObject::tr("The MIDI port %1 cannot be opened.").arg(id);
        return nullptr;
    }
    made->start(in);
    return made;
}

#else
static static QList<MidiPortInfo> systemMidiPorts() { return {}; }
static std::unique_ptr<MidiConnection> openSystemMidiPort(const QString& id, QString* error) {
    if (error) *error = QObject::tr("There is no MIDI on this system: %1 cannot be opened.").arg(id);
    return nullptr;
}
#endif

QList<MidiPortInfo> midiPorts() {
    QList<MidiPortInfo> out;
    {
        const std::lock_guard<std::mutex> lock(virtualMutex());
        for (auto it = virtualPorts().cbegin(); it != virtualPorts().cend(); ++it) out << MidiPortInfo{kVirtual + it.key(), it.key()};
    }
    out += systemMidiPorts();
    return out;
}

std::unique_ptr<MidiConnection> openMidiPort(const QString& id, QString* error) {
    if (id.startsWith(kVirtual)) {
        std::function<std::unique_ptr<MidiConnection>()> factory;
        {
            const std::lock_guard<std::mutex> lock(virtualMutex());
            factory = virtualPorts().value(id.mid(kVirtual.size()));
        }
        if (factory) return factory();
        if (error) *error = QObject::tr("The MIDI port %1 cannot be opened.").arg(id.mid(kVirtual.size()));
        return nullptr;
    }
    return openSystemMidiPort(id, error);
}

} // namespace lumenis::media
