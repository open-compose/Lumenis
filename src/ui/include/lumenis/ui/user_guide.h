#pragma once

#include <QString>
#include <QUrl>

// The user guide (docs/user/user-guide.md, made into a PDF by scripts/make-user-guide.py) as the packages install it
// beside the program (cmake/UserGuide.cmake): Help > User Guide and `--user-guide` (the Linux menu entry's command)
// open it through userGuideUrl().
namespace lumenis::ui {

// The PDF's file name in the packages: "<Product> User Guide.pdf".
QString userGuideFileName();

// The installed PDF for a program in `appDir` (QCoreApplication::applicationDirPath()), or empty when there is none:
//   <appDir>/../share/doc/<name>/   Windows (.msi, .zip), Linux (.deb, .tar.gz, AppImage's usr/bin)
//   <appDir>/../Resources/          macOS, from Contents/MacOS
QString userGuidePath(const QString& appDir);

// What to open: the installed PDF, or, in a build without one (development), the guide's source on the project's
// GitHub page, which GitHub shows formatted.
QUrl userGuideUrl(const QString& appDir);

} // namespace lumenis::ui
