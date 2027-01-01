// Where the packages put the user guide (cmake/UserGuide.cmake) and what Help > User Guide opens; see user_guide.h.
#include "lumenis/ui/user_guide.h"

#include "lumenis/core/branding.h"

#include <QDir>
#include <QFileInfo>

namespace lumenis::ui {

QString userGuideFileName() {
    return QStringLiteral("%1 User Guide.pdf").arg(QString::fromUtf8(branding::kProductName));
}

QString userGuidePath(const QString& appDir) {
    const QDir dir(appDir);
    const QString name = userGuideFileName();
    const QStringList candidates = {
        dir.filePath(QStringLiteral("../share/doc/%1/%2").arg(QString::fromUtf8(branding::kExecutableName), name)),
        dir.filePath(QStringLiteral("../Resources/%1").arg(name)),
    };
    for (const QString& candidate : candidates) {
        const QFileInfo info(candidate);
        if (info.isFile()) return info.canonicalFilePath();
    }
    return {};
}

QUrl userGuideUrl(const QString& appDir) {
    const QString path = userGuidePath(appDir);
    if (!path.isEmpty()) return QUrl::fromLocalFile(path);
    QString home = QString::fromUtf8(branding::kHomepage);
    while (home.endsWith(QLatin1Char('/'))) home.chop(1);
    return QUrl(home + QStringLiteral("/blob/main/docs/user/user-guide.md"));
}

} // namespace lumenis::ui
