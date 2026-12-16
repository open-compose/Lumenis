// The Lottie Editor's text layers and fonts (lottie.h, 15.8c; docs/spec/lottie.md "The Lottie Editor"). Text layers are
// read and changed in the animation's JSON; fonts are the system's .ttf and .otf files, named from their own "name"
// tables (read here: Qt does not say which file a font family is in), and loaded into ThorVG under the names the
// animation asks for before it is drawn (registerLottieFonts, from lottie.cpp under its lock).
#include "lumenis/media/lottie.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QStandardPaths>

#include <thorvg.h>

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <optional>

namespace lumenis::media {

namespace {

// --- fonts -----------------------------------------------------------------------------------------------------------

struct FontState {
    std::mutex lock;
    std::optional<QStringList> folders; // unset: the system's
    std::optional<QList<LottieFont>> fonts;
    QSet<QString> registered; // names loaded into ThorVG
};

FontState& fontState() {
    static FontState s;
    return s;
}

QStringList systemFontFolders() {
    QStringList folders = QStandardPaths::standardLocations(QStandardPaths::FontsLocation);
#if defined(Q_OS_WIN)
    folders << QDir::fromNativeSeparators(qEnvironmentVariable("WINDIR", QStringLiteral("C:/Windows"))) + QStringLiteral("/Fonts");
    folders << QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA")) + QStringLiteral("/Microsoft/Windows/Fonts");
#elif defined(Q_OS_MACOS)
    folders << QStringLiteral("/System/Library/Fonts") << QStringLiteral("/Library/Fonts") << QDir::homePath() + QStringLiteral("/Library/Fonts");
#else
    folders << QStringLiteral("/usr/share/fonts") << QStringLiteral("/usr/local/share/fonts") << QDir::homePath() + QStringLiteral("/.fonts")
            << QDir::homePath() + QStringLiteral("/.local/share/fonts");
#endif
    folders.removeDuplicates();
    return folders;
}

std::uint32_t be32(const QByteArray& b, qsizetype at) {
    if (at < 0 || at + 4 > b.size()) return 0;
    const auto* p = reinterpret_cast<const unsigned char*>(b.constData() + at);
    return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) | (std::uint32_t{p[2]} << 8) | p[3];
}

std::uint16_t be16(const QByteArray& b, qsizetype at) {
    if (at < 0 || at + 2 > b.size()) return 0;
    const auto* p = reinterpret_cast<const unsigned char*>(b.constData() + at);
    return static_cast<std::uint16_t>((p[0] << 8) | p[1]);
}

// A font file's names from its "name" table, read without loading the whole file; nothing for a file ThorVG cannot draw
// (no "glyf" or "CFF " table: CFF2 and collections are left out).
std::optional<LottieFont> readFont(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return std::nullopt;
    const QByteArray head = f.read(12);
    const std::uint32_t version = be32(head, 0);
    if (version != 0x00010000 && version != 0x4F54544F /* OTTO */ && version != 0x74727565 /* true */) return std::nullopt;
    const int tables = be16(head, 4);
    if (tables <= 0 || tables > 512) return std::nullopt;
    const QByteArray dir = f.read(qint64{tables} * 16);
    qint64 nameAt = -1;
    qint64 nameSize = 0;
    bool outlines = false;
    for (int i = 0; i < tables; ++i) {
        const QByteArray tag = dir.mid(i * 16, 4);
        if (tag == "glyf" || tag == "CFF ") outlines = true;
        if (tag == "name") {
            nameAt = be32(dir, i * 16 + 8);
            nameSize = be32(dir, i * 16 + 12);
        }
    }
    if (!outlines || nameAt <= 0 || nameSize <= 6 || nameSize > (1 << 20) || !f.seek(nameAt)) return std::nullopt;
    const QByteArray name = f.read(nameSize);
    const int count = be16(name, 2);
    const int strings = be16(name, 4);
    // Windows Unicode English names first, then Macintosh Roman (ours: either is what font menus show).
    QString found[26];
    int rank[26] = {};
    for (int i = 0; i < count; ++i) {
        const qsizetype r = 6 + qsizetype{i} * 12;
        const int platform = be16(name, r);
        const int encoding = be16(name, r + 2);
        const int language = be16(name, r + 4);
        const int id = be16(name, r + 6);
        const int length = be16(name, r + 8);
        const qsizetype at = strings + be16(name, r + 10);
        if (id >= 26 || at + length > name.size()) continue;
        int score = 0;
        QString text;
        if (platform == 3 && (encoding == 1 || encoding == 0) && length % 2 == 0) {
            score = language == 0x409 ? 3 : 2;
            for (int c = 0; c < length; c += 2) text += QChar(be16(name, at + c));
        } else if (platform == 1 && encoding == 0 && language == 0) {
            score = 1;
            text = QString::fromLatin1(name.constData() + at, length);
        }
        if (score > rank[id] && !text.trimmed().isEmpty()) {
            rank[id] = score;
            found[id] = text.trimmed();
        }
    }
    LottieFont font;
    font.family = !found[16].isEmpty() ? found[16] : found[1];
    font.style = !found[17].isEmpty() ? found[17] : found[2];
    font.name = !found[6].isEmpty() ? found[6] : found[4];
    font.path = path;
    if (font.family.isEmpty()) return std::nullopt;
    if (font.style.isEmpty()) font.style = QStringLiteral("Regular");
    if (font.name.isEmpty()) font.name = font.family;
    return font;
}

// Under the state's lock.
const QList<LottieFont>& fontsLocked(FontState& s) {
    if (s.fonts) return *s.fonts;
    QList<LottieFont> fonts;
    QSet<QString> names;
    for (const QString& folder : s.folders ? *s.folders : systemFontFolders()) {
        if (folder.isEmpty()) continue;
        QDirIterator it(folder, {QStringLiteral("*.ttf"), QStringLiteral("*.otf"), QStringLiteral("*.TTF"), QStringLiteral("*.OTF")},
                        QDir::Files, QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
        while (it.hasNext()) {
            if (auto font = readFont(it.next()); font && !names.contains(font->name)) {
                names.insert(font->name);
                fonts.append(*font);
            }
        }
    }
    std::sort(fonts.begin(), fonts.end(), [](const LottieFont& a, const LottieFont& b) {
        const int c = QString::compare(a.family, b.family, Qt::CaseInsensitive);
        return c != 0 ? c < 0 : QString::compare(a.style, b.style, Qt::CaseInsensitive) < 0;
    });
    s.fonts = fonts;
    return *s.fonts;
}

bool isRegular(const QString& style) {
    return style.compare(QLatin1String("Regular"), Qt::CaseInsensitive) == 0 || style.compare(QLatin1String("Book"), Qt::CaseInsensitive) == 0 ||
           style.compare(QLatin1String("Roman"), Qt::CaseInsensitive) == 0;
}

// The font for a Lottie font: by PostScript name, family and style, full family name, then family alone (its regular
// style first); else a plain sans font so the text still shows (ours).
const LottieFont* matchFont(const QList<LottieFont>& fonts, const QString& name, const QString& family, const QString& style) {
    if (fonts.isEmpty()) return nullptr;
    for (const LottieFont& f : fonts)
        if (f.name.compare(name, Qt::CaseInsensitive) == 0) return &f;
    for (const LottieFont& f : fonts)
        if (!family.isEmpty() && f.family.compare(family, Qt::CaseInsensitive) == 0 && f.style.compare(style, Qt::CaseInsensitive) == 0) return &f;
    const QString wanted = family.isEmpty() ? name : family;
    const LottieFont* any = nullptr;
    for (const LottieFont& f : fonts) {
        if (f.family.compare(wanted, Qt::CaseInsensitive) != 0 && (f.family + QLatin1Char(' ') + f.style).compare(name, Qt::CaseInsensitive) != 0)
            continue;
        if (isRegular(f.style)) return &f;
        if (!any) any = &f;
    }
    if (any) return any;
    for (const char* fallback : {"DejaVu Sans", "Arial", "Helvetica", "Segoe UI", "Liberation Sans", "Noto Sans"})
        for (const LottieFont& f : fonts)
            if (f.family == QLatin1String(fallback) && isRegular(f.style)) return &f;
    for (const LottieFont& f : fonts)
        if (isRegular(f.style)) return &f;
    return &fonts.first();
}

// --- the JSON --------------------------------------------------------------------------------------------------------

// Each text layer's object, with its id, in the animation and its precompositions.
template <typename Fn>
void forTextLayers(const QJsonObject& root, Fn&& fn) {
    const auto walk = [&](const QJsonArray& layers, const QString& prefix) {
        for (int i = 0; i < layers.size(); ++i) {
            const QJsonObject layer = layers.at(i).toObject();
            if (layer.value(QLatin1String("ty")).toInt(-1) == 5 && layer.value(QLatin1String("t")).isObject())
                fn(prefix + QString::number(i), layer);
        }
    };
    walk(root.value(QLatin1String("layers")).toArray(), QStringLiteral("layers/"));
    const QJsonArray assets = root.value(QLatin1String("assets")).toArray();
    for (int a = 0; a < assets.size(); ++a)
        walk(assets.at(a).toObject().value(QLatin1String("layers")).toArray(), QStringLiteral("assets/%1/layers/").arg(a));
}

QJsonObject firstDocument(const QJsonObject& layer) {
    const QJsonArray keys = layer.value(QLatin1String("t")).toObject().value(QLatin1String("d")).toObject().value(QLatin1String("k")).toArray();
    return keys.isEmpty() ? QJsonObject() : keys.first().toObject().value(QLatin1String("s")).toObject();
}

std::optional<QJsonObject> rootOf(const QByteArray& json) {
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) return std::nullopt;
    return doc.object();
}

QJsonObject changedLayer(QJsonObject layer, const LottieTextLayer& to) {
    QJsonObject t = layer.value(QLatin1String("t")).toObject();
    QJsonObject d = t.value(QLatin1String("d")).toObject();
    QJsonArray keys = d.value(QLatin1String("k")).toArray();
    for (int k = 0; k < keys.size(); ++k) {
        QJsonObject key = keys.at(k).toObject();
        QJsonObject s = key.value(QLatin1String("s")).toObject();
        s.insert(QLatin1String("t"), to.text);
        if (!to.font.isEmpty()) s.insert(QLatin1String("f"), to.font);
        if (to.size > 0) {
            // The line height follows the size, as authoring tools set it (ours).
            const double old = s.value(QLatin1String("s")).toDouble();
            if (old > 0 && s.contains(QLatin1String("lh"))) s.insert(QLatin1String("lh"), s.value(QLatin1String("lh")).toDouble() * to.size / old);
            s.insert(QLatin1String("s"), to.size);
        }
        key.insert(QLatin1String("s"), s);
        keys.replace(k, key);
    }
    d.insert(QLatin1String("k"), keys);
    t.insert(QLatin1String("d"), d);
    layer.insert(QLatin1String("t"), t);
    return layer;
}

void collectTimes(const QJsonValue& v, QList<double>& times) {
    if (v.isArray()) {
        for (const QJsonValue& e : v.toArray()) collectTimes(e, times);
    } else if (v.isObject()) {
        const QJsonObject o = v.toObject();
        // An animated property: "a": 1 with "k" a list of keyframes each with "t".
        if (o.value(QLatin1String("a")).toInt() == 1 && o.value(QLatin1String("k")).isArray()) {
            for (const QJsonValue& key : o.value(QLatin1String("k")).toArray())
                if (key.toObject().value(QLatin1String("t")).isDouble()) times.append(key.toObject().value(QLatin1String("t")).toDouble());
        }
        for (auto it = o.begin(); it != o.end(); ++it)
            if (it.value().isObject() || it.value().isArray()) collectTimes(it.value(), times);
    }
}

} // namespace

QList<LottieTextLayer> lottieTextLayers(const QByteArray& json) {
    QList<LottieTextLayer> out;
    const auto root = rootOf(json);
    if (!root) return out;
    forTextLayers(*root, [&](const QString& id, const QJsonObject& layer) {
        const QJsonObject doc = firstDocument(layer);
        out.append(LottieTextLayer{id, layer.value(QLatin1String("nm")).toString(), doc.value(QLatin1String("t")).toString(),
                                   doc.value(QLatin1String("f")).toString(), doc.value(QLatin1String("s")).toDouble()});
    });
    return out;
}

QByteArray withLottieText(const QByteArray& json, const QList<LottieTextLayer>& layers) {
    auto root = rootOf(json);
    if (!root || layers.isEmpty()) return json;
    QJsonObject r = *root;
    QSet<QString> fontsUsed;
    for (const LottieTextLayer& to : layers) {
        const QStringList path = to.id.split(QLatin1Char('/'));
        bool ok = false;
        const int index = path.last().toInt(&ok);
        if (!ok) continue;
        if (path.size() == 2 && path.first() == QLatin1String("layers")) {
            QJsonArray list = r.value(QLatin1String("layers")).toArray();
            if (index < 0 || index >= list.size()) continue;
            list.replace(index, changedLayer(list.at(index).toObject(), to));
            r.insert(QLatin1String("layers"), list);
        } else if (path.size() == 4 && path.first() == QLatin1String("assets")) {
            const int a = path.at(1).toInt();
            QJsonArray assets = r.value(QLatin1String("assets")).toArray();
            if (a < 0 || a >= assets.size()) continue;
            QJsonObject asset = assets.at(a).toObject();
            QJsonArray list = asset.value(QLatin1String("layers")).toArray();
            if (index < 0 || index >= list.size()) continue;
            list.replace(index, changedLayer(list.at(index).toObject(), to));
            asset.insert(QLatin1String("layers"), list);
            assets.replace(a, asset);
            r.insert(QLatin1String("assets"), assets);
        } else {
            continue;
        }
        if (!to.font.isEmpty()) fontsUsed.insert(to.font);
    }
    // Fonts the list does not name yet.
    QJsonObject fonts = r.value(QLatin1String("fonts")).toObject();
    QJsonArray list = fonts.value(QLatin1String("list")).toArray();
    for (const QJsonValue& f : list) fontsUsed.remove(f.toObject().value(QLatin1String("fName")).toString());
    if (!fontsUsed.isEmpty()) {
        const QList<LottieFont> known = lottieFonts();
        QStringList added(fontsUsed.cbegin(), fontsUsed.cend());
        added.sort();
        for (const QString& name : added) {
            QJsonObject entry{{QStringLiteral("fName"), name}, {QStringLiteral("fFamily"), name}, {QStringLiteral("fStyle"), QStringLiteral("Regular")},
                              {QStringLiteral("ascent"), 75}};
            for (const LottieFont& f : known) {
                if (f.name != name) continue;
                entry.insert(QLatin1String("fFamily"), f.family);
                entry.insert(QLatin1String("fStyle"), f.style);
                break;
            }
            list.append(entry);
        }
        fonts.insert(QLatin1String("list"), list);
        r.insert(QLatin1String("fonts"), fonts);
    }
    return QJsonDocument(r).toJson(QJsonDocument::Compact);
}

QList<double> lottieKeyframeTimes(const QByteArray& json) {
    QList<double> times;
    const auto root = rootOf(json);
    if (!root) return times;
    collectTimes(root->value(QLatin1String("layers")), times);
    collectTimes(root->value(QLatin1String("assets")), times);
    std::sort(times.begin(), times.end());
    times.erase(std::unique(times.begin(), times.end()), times.end());
    return times;
}

QList<LottieFont> lottieFonts() {
    FontState& s = fontState();
    const std::lock_guard<std::mutex> hold(s.lock);
    return fontsLocked(s);
}

void setLottieFontFolders(const QStringList& folders) {
    FontState& s = fontState();
    const std::lock_guard<std::mutex> hold(s.lock);
    s.folders = folders;
    s.fonts.reset();
    // Fonts already loaded into ThorVG stay under their names (ThorVG keeps them until it is shut down).
}

namespace detail {

// Loads into ThorVG, under the names `json`'s text layers ask for, the fonts that draw them (lottie.cpp calls it under
// its own lock, before loading the animation). Fonts the animation carries (embedded or by path) ThorVG loads itself.
void registerLottieFonts(const QByteArray& json) {
    // Cheap test first: only animations with text have a fonts list.
    if (!json.contains("\"fonts\"")) return;
    const auto root = rootOf(json);
    if (!root) return;
    struct Wanted {
        QString name, family, style;
    };
    QList<Wanted> wanted;
    for (const QJsonValue& f : root->value(QLatin1String("fonts")).toObject().value(QLatin1String("list")).toArray()) {
        const QJsonObject o = f.toObject();
        if (o.contains(QLatin1String("fPath")) && !o.value(QLatin1String("fPath")).toString().isEmpty()) continue;
        wanted.append({o.value(QLatin1String("fName")).toString(), o.value(QLatin1String("fFamily")).toString(), o.value(QLatin1String("fStyle")).toString()});
    }
    forTextLayers(*root, [&](const QString&, const QJsonObject& layer) {
        const QString f = firstDocument(layer).value(QLatin1String("f")).toString();
        if (!f.isEmpty() && std::none_of(wanted.cbegin(), wanted.cend(), [&](const Wanted& w) { return w.name == f; })) wanted.append({f, {}, {}});
    });
    FontState& s = fontState();
    const std::lock_guard<std::mutex> hold(s.lock);
    for (const Wanted& w : wanted) {
        if (w.name.isEmpty() || s.registered.contains(w.name)) continue;
        const LottieFont* font = matchFont(fontsLocked(s), w.name, w.family, w.style);
        if (!font) continue;
        QFile file(font->path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > (64 << 20)) continue;
        const QByteArray data = file.readAll();
        const QByteArray key = w.name.toUtf8();
        // copy: ThorVG keeps its own copy of the font data.
        if (tvg::Text::load(key.constData(), data.constData(), static_cast<std::uint32_t>(data.size()), "ttf", true) == tvg::Result::Success)
            s.registered.insert(w.name);
    }
}

} // namespace detail

} // namespace lumenis::media
