// The MOS Protocol's messages and running orders (lumenis/interop/mos.h). Section numbers are MOS 2.8.5's.
#include "lumenis/interop/mos.h"

#include <QDateTime>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include <algorithm>

namespace lumenis::interop::mos {

namespace {

// A small element tree, enough for the messages' structure.
struct Node {
    QString name;
    QString text;
    QMap<QString, QString> attributes;
    QList<Node> children;
    const Node* child(const QString& n) const {
        for (const Node& c : children) {
            if (c.name == n) return &c;
        }
        return nullptr;
    }
    QString value(const QString& n) const {
        const Node* c = child(n);
        return c ? c->text.trimmed() : QString();
    }
    QList<const Node*> all(const QString& n) const {
        QList<const Node*> out;
        for (const Node& c : children) {
            if (c.name == n) out << &c;
        }
        return out;
    }
};

// Text with the inline markup (<b>, <i>, <u>, <em>, <tab>) flattened.
void readNode(QXmlStreamReader& r, Node& node) {
    for (const QXmlStreamAttribute& a : r.attributes()) node.attributes.insert(a.name().toString(), a.value().toString());
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            Node child;
            child.name = r.name().toString();
            readNode(r, child);
            // Inline markup keeps its text in the paragraph.
            static const QStringList inline_{QStringLiteral("b"), QStringLiteral("i"), QStringLiteral("u"), QStringLiteral("em")};
            if (inline_.contains(child.name)) node.text += child.text;
            else if (child.name == QLatin1String("tab")) node.text += QLatin1Char('\t');
            node.children << child;
        } else if (r.isCharacters()) {
            node.text += r.text().toString();
        } else if (r.isEndElement()) {
            return;
        }
    }
}

std::optional<Node> parse(const QString& xml) {
    QXmlStreamReader r(xml);
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            Node root;
            root.name = r.name().toString();
            readNode(r, root);
            if (r.hasError()) return std::nullopt;
            return root;
        }
    }
    return std::nullopt;
}

Item itemOf(const Node& n) {
    Item i;
    i.id = n.value(QStringLiteral("itemID"));
    i.slug = n.value(QStringLiteral("itemSlug"));
    i.objectId = n.value(QStringLiteral("objID"));
    i.mosId = n.value(QStringLiteral("mosID"));
    i.abstract = n.value(QStringLiteral("mosAbstract"));
    i.editorialStart = n.value(QStringLiteral("itemEdStart")).toLongLong();
    i.editorialDuration = n.value(QStringLiteral("itemEdDur")).toLongLong();
    i.userTimingDuration = n.value(QStringLiteral("itemUserTimingDur")).toLongLong();
    return i;
}

Story storyOf(const Node& n) {
    Story s;
    s.id = n.value(QStringLiteral("storyID"));
    s.slug = n.value(QStringLiteral("storySlug"));
    s.number = n.value(QStringLiteral("storyNum"));
    for (const Node* item : n.all(QStringLiteral("item"))) s.items << itemOf(*item);
    return s;
}

RunningOrder orderOf(const Node& n) {
    RunningOrder o;
    o.id = n.value(QStringLiteral("roID"));
    o.slug = n.value(QStringLiteral("roSlug"));
    o.editorialStart = n.value(QStringLiteral("roEdStart"));
    o.editorialDuration = n.value(QStringLiteral("roEdDur"));
    for (const Node* s : n.all(QStringLiteral("story"))) o.stories << storyOf(*s);
    return o;
}

QString escaped(const QString& s) { return s.toHtmlEscaped(); }

} // namespace

QString Story::text() const {
    QStringList paragraphs;
    for (const BodyPart& p : body) {
        if (p.kind == BodyPart::Kind::Text) paragraphs << p.text.simplified();
    }
    return paragraphs.join(QLatin1Char('\n'));
}

const Story* RunningOrder::story(const QString& storyId) const {
    for (const Story& s : stories) {
        if (s.id == storyId) return &s;
    }
    return nullptr;
}

Story* RunningOrder::story(const QString& storyId) {
    for (Story& s : stories) {
        if (s.id == storyId) return &s;
    }
    return nullptr;
}

QString decode(const QByteArray& bytes) {
    QString out;
    out.reserve(bytes.size() / 2);
    for (qsizetype i = 0; i + 1 < bytes.size(); i += 2) {
        out += QChar(static_cast<char16_t>((static_cast<unsigned char>(bytes[i]) << 8) | static_cast<unsigned char>(bytes[i + 1])));
    }
    return out;
}

QByteArray encode(const QString& text) {
    QByteArray out;
    out.reserve(text.size() * 2);
    for (const QChar c : text) {
        out += static_cast<char>(c.unicode() >> 8);
        out += static_cast<char>(c.unicode() & 0xFF);
    }
    return out;
}

QList<Message> takeMessages(QString& buffer) {
    QList<Message> out;
    static const QRegularExpression start(QStringLiteral("<mos[\\s>]"));
    for (;;) {
        const auto m = start.match(buffer);
        if (!m.hasMatch()) {
            // Nothing that starts a message: keep only a possible partial "<mo".
            if (buffer.size() > 8) buffer = buffer.right(8);
            break;
        }
        const qsizetype begin = m.capturedStart();
        const qsizetype end = buffer.indexOf(QStringLiteral("</mos>"), begin);
        if (end < 0) {
            buffer = buffer.mid(begin);
            break;
        }
        const QString xml = buffer.mid(begin, end + 6 - begin);
        buffer = buffer.mid(end + 6);
        Message message;
        message.xml = xml;
        if (const auto root = parse(xml)) {
            message.mosId = root->value(QStringLiteral("mosID"));
            message.ncsId = root->value(QStringLiteral("ncsID"));
            message.messageId = root->value(QStringLiteral("messageID"));
            for (const Node& c : root->children) {
                if (c.name != QLatin1String("mosID") && c.name != QLatin1String("ncsID") && c.name != QLatin1String("messageID")) {
                    message.type = c.name;
                    break;
                }
            }
        }
        out << message;
    }
    return out;
}

const RunningOrder* Store::runningOrder(const QString& id) const {
    for (const RunningOrder& o : orders_) {
        if (o.id == id) return &o;
    }
    return nullptr;
}

RunningOrder* Store::order(const QString& id) {
    for (RunningOrder& o : orders_) {
        if (o.id == id) return &o;
    }
    return nullptr;
}

QString Store::reply(const QString& inner) const {
    return QStringLiteral("<mos><mosID>%1</mosID><ncsID>%2</ncsID>%3</mos>").arg(escaped(mosId_), escaped(ncsId_), inner);
}

// 3.4.1 roAck.
QString Store::ack(const QString& roId, const QString& status) const {
    return reply(QStringLiteral("<roAck><roID>%1</roID><roStatus>%2</roStatus></roAck>").arg(escaped(roId), escaped(status)));
}

QString Store::apply(const Message& message) {
    const auto root = parse(message.xml);
    if (!root) return {};
    const Node* body = root->child(message.type);
    if (!body) return {};
    if (!message.ncsId.isEmpty() && ncsId_.isEmpty()) ncsId_ = message.ncsId;
    const QString type = message.type;
    const QString now = QDateTime::currentDateTime().toString(Qt::ISODate);
    // Profile 0 (section 2): heartbeat answered with a heartbeat, reqMachInfo with listMachInfo.
    if (type == QLatin1String("heartbeat")) {
        return reply(QStringLiteral("<heartbeat><time>%1</time></heartbeat>").arg(now));
    }
    if (type == QLatin1String("reqMachInfo")) {
        return reply(QStringLiteral("<listMachInfo><manufacturer>Cutthulhu</manufacturer><model>Cutthulhu</model><hwRev></hwRev>"
                                    "<swRev>1</swRev><DOM></DOM><SN>%1</SN><ID>%1</ID><time>%2</time><mosRev>2.8.5</mosRev>"
                                    "<supportedProfiles deviceType=\"MOS\"><mosProfile number=\"0\">YES</mosProfile>"
                                    "<mosProfile number=\"1\">NO</mosProfile><mosProfile number=\"2\">YES</mosProfile>"
                                    "<mosProfile number=\"3\">NO</mosProfile><mosProfile number=\"4\">YES</mosProfile>"
                                    "</supportedProfiles></listMachInfo>")
                         .arg(escaped(mosId_), now));
    }
    const QString roId = body->value(QStringLiteral("roID"));
    // 3.4.2 roCreate and 3.4.3 roReplace: the whole running order.
    if (type == QLatin1String("roCreate") || type == QLatin1String("roReplace")) {
        RunningOrder made = orderOf(*body);
        if (RunningOrder* was = order(roId)) {
            // Bodies already sent stay with their stories.
            for (Story& s : made.stories) {
                if (const Story* old = was->story(s.id); old && old->hasBody) {
                    s.body = old->body;
                    s.hasBody = true;
                }
            }
            *was = made;
        } else {
            orders_ << made;
        }
        ++revision_;
        return ack(roId, QStringLiteral("OK"));
    }
    if (type == QLatin1String("roDelete")) {
        orders_.erase(std::remove_if(orders_.begin(), orders_.end(), [&](const RunningOrder& o) { return o.id == roId; }), orders_.end());
        ++revision_;
        return ack(roId, QStringLiteral("OK"));
    }
    RunningOrder* ro = order(roId);
    if (type == QLatin1String("roMetadataReplace")) {
        if (!ro) return ack(roId, QStringLiteral("Unknown running order"));
        if (const QString slug = body->value(QStringLiteral("roSlug")); !slug.isEmpty()) ro->slug = slug;
        if (body->child(QStringLiteral("roEdStart"))) ro->editorialStart = body->value(QStringLiteral("roEdStart"));
        if (body->child(QStringLiteral("roEdDur"))) ro->editorialDuration = body->value(QStringLiteral("roEdDur"));
        ++revision_;
        return ack(roId, QStringLiteral("OK"));
    }
    // 3.8.1 roStorySend: the story's body.
    if (type == QLatin1String("roStorySend")) {
        const QString storyId = body->value(QStringLiteral("storyID"));
        Story* s = ro ? ro->story(storyId) : nullptr;
        if (!s) return ack(roId, QStringLiteral("Unknown story ") + storyId);
        if (const QString slug = body->value(QStringLiteral("storySlug")); !slug.isEmpty()) s->slug = slug;
        if (const QString num = body->value(QStringLiteral("storyNum")); !num.isEmpty()) s->number = num;
        s->body.clear();
        if (const Node* b = body->child(QStringLiteral("storyBody"))) {
            for (const Node& part : b->children) {
                BodyPart p;
                if (part.name == QLatin1String("p")) {
                    // A paragraph of presenter instructions only (<pi>) is not read.
                    const bool instruction = part.text.trimmed().isEmpty() && part.child(QStringLiteral("pi"));
                    p.kind = instruction ? BodyPart::Kind::Instruction : BodyPart::Kind::Text;
                    QString text = part.text;
                    if (!instruction) {
                        for (const Node& c : part.children) {
                            if (c.name == QLatin1String("pi") || c.name == QLatin1String("pkg")) text.remove(c.text);
                        }
                    } else {
                        text = part.child(QStringLiteral("pi"))->text;
                    }
                    p.text = text.simplified();
                } else if (part.name == QLatin1String("storyItem")) {
                    p.kind = BodyPart::Kind::Item;
                    p.item = itemOf(part);
                } else if (part.name == QLatin1String("storyPresenter")) {
                    p.kind = BodyPart::Kind::Presenter;
                    p.text = part.text.trimmed();
                } else if (part.name == QLatin1String("storyPresenterRR")) {
                    // The read rate goes with the presenter named before it.
                    for (auto it = s->body.rbegin(); it != s->body.rend(); ++it) {
                        if (it->kind == BodyPart::Kind::Presenter) {
                            it->readRate = part.text.trimmed().toInt();
                            break;
                        }
                    }
                    continue;
                } else {
                    continue;
                }
                s->body << p;
            }
        }
        s->hasBody = true;
        ++revision_;
        return ack(roId, QStringLiteral("OK"));
    }
    // 3.6.12 roElementAction: stories or items inserted, replaced, moved, deleted or swapped.
    if (type == QLatin1String("roElementAction")) {
        if (!ro) return ack(roId, QStringLiteral("Unknown running order"));
        const QString operation = body->attributes.value(QStringLiteral("operation")).toUpper();
        const Node* target = body->child(QStringLiteral("element_target"));
        const Node* source = body->child(QStringLiteral("element_source"));
        const QString targetStory = target ? target->value(QStringLiteral("storyID")) : QString();
        const QString targetItem = target ? target->value(QStringLiteral("itemID")) : QString();
        QList<Story> stories;
        QList<Item> items;
        QStringList ids;
        if (source) {
            for (const Node* s : source->all(QStringLiteral("story"))) stories << storyOf(*s);
            for (const Node* i : source->all(QStringLiteral("item"))) items << itemOf(*i);
            for (const Node* i : source->all(QStringLiteral("storyID"))) ids << i->text.trimmed();
            for (const Node* i : source->all(QStringLiteral("itemID"))) ids << i->text.trimmed();
        }
        auto storyIndex = [&](const QString& id) {
            for (qsizetype i = 0; i < ro->stories.size(); ++i) {
                if (ro->stories.at(i).id == id) return i;
            }
            return qsizetype(-1);
        };
        if (!targetItem.isEmpty() || !items.isEmpty()) {
            // Items within the target story.
            Story* s = ro->story(targetStory);
            if (!s) return ack(roId, QStringLiteral("Unknown story ") + targetStory);
            auto itemIndex = [&](const QString& id) {
                for (qsizetype i = 0; i < s->items.size(); ++i) {
                    if (s->items.at(i).id == id) return i;
                }
                return qsizetype(-1);
            };
            const qsizetype at = targetItem.isEmpty() ? s->items.size() : itemIndex(targetItem);
            if (operation == QLatin1String("INSERT")) {
                for (qsizetype k = 0; k < items.size(); ++k) s->items.insert(std::max<qsizetype>(at, 0) + k, items.at(k));
            } else if (operation == QLatin1String("REPLACE") && at >= 0 && at < s->items.size()) {
                s->items.remove(at);
                for (qsizetype k = 0; k < items.size(); ++k) s->items.insert(at + k, items.at(k));
            } else if (operation == QLatin1String("DELETE")) {
                s->items.erase(std::remove_if(s->items.begin(), s->items.end(), [&](const Item& i) { return ids.contains(i.id); }),
                               s->items.end());
            }
        } else if (operation == QLatin1String("INSERT")) {
            const qsizetype at = targetStory.isEmpty() ? ro->stories.size() : storyIndex(targetStory);
            for (qsizetype k = 0; k < stories.size(); ++k) ro->stories.insert(std::max<qsizetype>(at, 0) + k, stories.at(k));
        } else if (operation == QLatin1String("REPLACE")) {
            const qsizetype at = storyIndex(targetStory);
            if (at < 0) return ack(roId, QStringLiteral("Unknown story ") + targetStory);
            ro->stories.remove(at);
            for (qsizetype k = 0; k < stories.size(); ++k) ro->stories.insert(at + k, stories.at(k));
        } else if (operation == QLatin1String("DELETE")) {
            ro->stories.erase(std::remove_if(ro->stories.begin(), ro->stories.end(), [&](const Story& s) { return ids.contains(s.id); }),
                              ro->stories.end());
        } else if (operation == QLatin1String("MOVE")) {
            QList<Story> moved;
            for (const QString& id : ids) {
                const qsizetype i = storyIndex(id);
                if (i >= 0) moved << ro->stories.takeAt(i);
            }
            const qsizetype at = targetStory.isEmpty() ? ro->stories.size() : storyIndex(targetStory);
            for (qsizetype k = 0; k < moved.size(); ++k) ro->stories.insert(std::max<qsizetype>(at, 0) + k, moved.at(k));
        } else if (operation == QLatin1String("SWAP") && ids.size() == 2) {
            const qsizetype a = storyIndex(ids.at(0));
            const qsizetype b = storyIndex(ids.at(1));
            if (a >= 0 && b >= 0) ro->stories.swapItemsAt(a, b);
        } else {
            return ack(roId, QStringLiteral("Unsupported operation ") + operation);
        }
        ++revision_;
        return ack(roId, QStringLiteral("OK"));
    }
    // Other running order messages (roReadyToAir, roItemCue ...) are acknowledged.
    if (type.startsWith(QLatin1String("ro"))) return ack(roId, QStringLiteral("OK"));
    return {};
}

} // namespace lumenis::interop::mos
