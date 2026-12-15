#pragma once

// Custom Media Paths (2026.12 guide p.135-137; What's New 2026.12 p.7-9; Phase 15.6; docs/spec/custom-media-paths.md):
// folders the user adds as media drives. "Media Composer searches these folders for Avid MediaFiles, in addition to the
// top level of each drive. Each folder appears as its own drive in media creation target menus when you can write to
// it" (the window's picture, What's New p.8). The list is the project's (MainWindow keeps it in the Media Creation
// setting); here it is set process-wide, and mediaDrives() (lumenis/media/managed.h) adds the writable ones.

#include <QJsonArray>
#include <QList>
#include <QString>
#include <QStringList>

namespace lumenis::media {

// One folder. `platform` is the operating system it was added on ("windows", "macos" or "linux"): "Offline (other
// platform) — The path was added on the other operating system (macOS or Windows) and is not available on this system".
struct CustomMediaPath {
    QString name;   // the folder's own name (ours: the window's Name column)
    QString folder; // the cleaned path
    QString platform;
    bool operator==(const CustomMediaPath&) const = default;
};

// This system's platform, as CustomMediaPath::platform names it.
QString currentPlatform();

// "The Status column shows one of the following: Online — The folder is available and you can write to it. Online (read
// only) — The folder is available, but you cannot write to it. Media Composer still searches it for Avid MediaFiles.
// Offline — The folder is not currently available. Offline (other platform)".
enum class CustomPathStatus { Online, OnlineReadOnly, Offline, OtherPlatform };
CustomPathStatus customPathStatus(const CustomMediaPath& path);

// A path for `folder` added on this system.
CustomMediaPath makeCustomMediaPath(const QString& folder);

// Why `folder` cannot be added (None when it can): "A custom media path must be a folder on a local drive or a mounted
// network volume ... You cannot add the root of a drive, a folder inside an Avid MediaFiles folder, a folder that is
// nested inside or contains another custom media path" (What's New p.9). `existing` is the list so far (its paths on
// other platforms are not compared); `other` gets the custom path it clashes with.
enum class CustomPathRefusal { None, NotAFolder, DriveRoot, InsideMediaFiles, AlreadyAdded, InsidePath, ContainsPath };
CustomPathRefusal customPathRefusal(const QString& folder, const QList<CustomMediaPath>& existing, QString* other = nullptr);

QJsonArray customMediaPathsToJson(const QList<CustomMediaPath>& paths);
QList<CustomMediaPath> customMediaPathsFromJson(const QJsonArray& array);

// The project's list, process-wide (set by MainWindow when a project opens or the setting changes). mediaDrives() adds
// the Online ones as drives named after them.
void setCustomMediaPaths(const QList<CustomMediaPath>& paths);
QList<CustomMediaPath> customMediaPaths();
// Every folder searched for Avid MediaFiles: mediaDrives()' roots and the Online (read only) custom paths.
QStringList searchedMediaDrives();

// "Remove ... Media stored in the folder goes offline in the project. No files are deleted from the folder" (What's New
// p.8): the removed folders, whose managed media FrameCache::isOnline() then reports offline until the folder is added
// again. Process-wide, set by MainWindow from the project's setting.
void setWithdrawnMediaFolders(const QStringList& folders);
QStringList withdrawnMediaFolders();
bool isWithdrawnMedia(const QString& file);

} // namespace lumenis::media
