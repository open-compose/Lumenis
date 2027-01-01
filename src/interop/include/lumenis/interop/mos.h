#pragma once

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QString>

#include <cstdint>
#include <optional>

// The MOS Protocol (Media Object Server; version 2.8.5, mosprotocol.com; ROADMAP 16.7; docs/spec/nrcs.md): the messages a
// newsroom system (the NCS) sends an editing system acting as a MOS device, as Unicode UCS-2 big-endian XML, and the
// running orders and stories they build. Profile 0 (heartbeat, reqMachInfo/listMachInfo), Profile 2's running order
// messages and Profile 4's roStorySend are read; the replies are made here and sent by the caller (MosServer).
namespace lumenis::interop::mos {

// One MOS media item of a story (roCreate's item, roStorySend's storyItem).
struct Item {
    QString id;
    QString slug;
    QString objectId;  // objID: the media object on the MOS device
    QString mosId;     // the MOS device the object is on
    QString abstract;  // mosAbstract
    std::int64_t editorialStart = 0;    // itemEdStart, in samples
    std::int64_t editorialDuration = 0; // itemEdDur, in samples (0: not given)
    std::int64_t userTimingDuration = 0;
};

// A story's body (roStorySend): its paragraphs in order with the items placed among them, and the presenters' read rates.
struct BodyPart {
    enum class Kind { Text, Instruction, Item, Presenter };
    Kind kind = Kind::Text;
    QString text;       // Text and Instruction (<pi>): the paragraph; Presenter: the name
    Item item;          // Item
    int readRate = 0;   // Presenter: storyPresenterRR, 0 when not given
};

struct Story {
    QString id;
    QString slug;
    QString number;      // storyNum, the page number
    QList<Item> items;   // from the running order
    QList<BodyPart> body; // from roStorySend; empty until it comes
    bool hasBody = false;
    // The story's plain text: its paragraphs, without presenter instructions.
    QString text() const;
};

struct RunningOrder {
    QString id;
    QString slug;
    QString editorialStart; // roEdStart, as sent ("2009-04-17T17:02:00")
    QString editorialDuration;
    QList<Story> stories;
    const Story* story(const QString& id) const;
    Story* story(const QString& id);
};

// A parsed message: its type (the element under <mos>), its IDs and its XML text.
struct Message {
    QString type;      // "heartbeat", "roCreate", "roStorySend" ...
    QString mosId;
    QString ncsId;
    QString messageId;
    QString xml;       // the whole <mos> document
};

// UCS-2 big-endian bytes to text and back ("All MOS message contents are transmitted in Unicode, high-order byte first,
// also known as big endian", "Encoding").
QString decode(const QByteArray& bytes);
QByteArray encode(const QString& text);

// Whole <mos> messages taken from the front of `buffer` (the rest stays for later bytes).
QList<Message> takeMessages(QString& buffer);

// The running orders a MOS device knows, changed by the NCS's messages.
class Store {
public:
    // Applies a message; returns the reply to send back (an roAck, a heartbeat, a listMachInfo, roListAll ...), or an
    // empty string when none is due. `mosId` and the machine's description go into the replies.
    QString apply(const Message& message);
    void setIdentity(const QString& mosId, const QString& ncsId) {
        mosId_ = mosId;
        ncsId_ = ncsId;
    }
    const QList<RunningOrder>& runningOrders() const { return orders_; }
    const RunningOrder* runningOrder(const QString& id) const;
    // A counter that changes whenever a running order or story does.
    int revision() const { return revision_; }

private:
    QString reply(const QString& inner) const;
    QString ack(const QString& roId, const QString& status) const;
    RunningOrder* order(const QString& id);

    QList<RunningOrder> orders_;
    QString mosId_ = QStringLiteral("cutthulhu");
    QString ncsId_;
    int revision_ = 0;
};

} // namespace lumenis::interop::mos
