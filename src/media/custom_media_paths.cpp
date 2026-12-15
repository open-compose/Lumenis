// Custom Media Paths (lumenis/media/custom_media_paths.h): the folder rules, statuses and the process-wide list that
// mediaDrives() reads.
#include "lumenis/media/custom_media_paths.h"

#include "lumenis/media/managed.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QStorageInfo>

#include <mutex>

namespace lumenis::media {

namespace {

std::mutex& listMutex() {
    static std::mutex m;
    return m;
}
QList<CustomMediaPath>& paths() {
    static QList<CustomMediaPath> list;
    return list;
}
QStringList& withdrawn() {
    static QStringList list;
    return list;
}

// Whether `inner` is `outer` or inside it, by cleaned paths (case-insensitively on Windows and macOS, whose usual file
// systems are).
bool within(const QString& inner, const QString& outer) {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    const Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
    const QString a = QDir::cleanPath(inner);
    const QString b = QDir::cleanPath(outer);
    if (a.compare(b, cs) == 0) return true;
    const QString prefix = b.endsWith(QLatin1Char('/')) ? b : b + QLatin1Char('/');
    return a.startsWith(prefix, cs);
}

} // namespace

QString currentPlatform() {
#if defined(Q_OS_WIN)
    return QStringLiteral("windows");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("macos");
#else
    return QStringLiteral("linux");
#endif
}

CustomPathStatus customPathStatus(const CustomMediaPath& path) {
    if (!path.platform.isEmpty() && path.platform != currentPlatform()) return CustomPathStatus::OtherPlatform;
    const QFileInfo info(path.folder);
    if (!info.isDir()) return CustomPathStatus::Offline;
    return info.isWritable() ? CustomPathStatus::Online : CustomPathStatus::OnlineReadOnly;
}

CustomMediaPath makeCustomMediaPath(const QString& folder) {
    const QString clean = QDir::cleanPath(folder);
    QString name = QDir(clean).dirName();
    if (name.isEmpty()) name = clean;
    return {name, clean, currentPlatform()};
}

CustomPathRefusal customPathRefusal(const QString& folder, const QList<CustomMediaPath>& existing, QString* other) {
    const QString clean = QDir::cleanPath(folder);
    if (clean.isEmpty() || !QFileInfo(clean).isDir()) return CustomPathRefusal::NotAFolder;
    // "You cannot add the root of a drive".
    if (QDir(clean).isRoot() || within(QStorageInfo(clean).rootPath(), clean)) return CustomPathRefusal::DriveRoot;
    // "a folder inside an Avid MediaFiles folder" (or that folder itself).
    for (const QString& part : clean.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        if (part.compare(QLatin1String("Avid MediaFiles"), Qt::CaseInsensitive) == 0) return CustomPathRefusal::InsideMediaFiles;
    }
    // "a folder that is nested inside or contains another custom media path".
    for (const CustomMediaPath& p : existing) {
        if (!p.platform.isEmpty() && p.platform != currentPlatform()) continue;
        if (other) *other = p.folder;
        if (within(clean, p.folder) && within(p.folder, clean)) return CustomPathRefusal::AlreadyAdded;
        if (within(clean, p.folder)) return CustomPathRefusal::InsidePath;
        if (within(p.folder, clean)) return CustomPathRefusal::ContainsPath;
    }
    if (other) other->clear();
    return CustomPathRefusal::None;
}

QJsonArray customMediaPathsToJson(const QList<CustomMediaPath>& list) {
    QJsonArray out;
    for (const CustomMediaPath& p : list) {
        out << QJsonObject{{QStringLiteral("name"), p.name}, {QStringLiteral("folder"), p.folder}, {QStringLiteral("platform"), p.platform}};
    }
    return out;
}

QList<CustomMediaPath> customMediaPathsFromJson(const QJsonArray& array) {
    QList<CustomMediaPath> out;
    for (const QJsonValue& v : array) {
        const QJsonObject o = v.toObject();
        CustomMediaPath p{o.value(QStringLiteral("name")).toString(), o.value(QStringLiteral("folder")).toString(),
                          o.value(QStringLiteral("platform")).toString()};
        if (p.folder.isEmpty()) continue;
        if (p.name.isEmpty()) p.name = QDir(p.folder).dirName();
        out << p;
    }
    return out;
}

void setCustomMediaPaths(const QList<CustomMediaPath>& list) {
    std::lock_guard lock(listMutex());
    paths() = list;
}

QList<CustomMediaPath> customMediaPaths() {
    std::lock_guard lock(listMutex());
    return paths();
}

QStringList searchedMediaDrives() {
    QStringList roots;
    for (const MediaDrive& d : mediaDrives()) roots << d.root;
    for (const CustomMediaPath& p : customMediaPaths()) {
        if (customPathStatus(p) == CustomPathStatus::OnlineReadOnly && !roots.contains(p.folder)) roots << p.folder;
    }
    return roots;
}

void setWithdrawnMediaFolders(const QStringList& folders) {
    std::lock_guard lock(listMutex());
    withdrawn() = folders;
}

QStringList withdrawnMediaFolders() {
    std::lock_guard lock(listMutex());
    return withdrawn();
}

bool isWithdrawnMedia(const QString& file) {
    std::lock_guard lock(listMutex());
    for (const QString& f : withdrawn()) {
        if (within(file, f)) return true;
    }
    return false;
}

} // namespace lumenis::media
