// The user guide beside the program (cmake/UserGuide.cmake, user_guide.h): found where each package puts it, the
// guide on GitHub without one, and Help > User Guide placed and handled.
#include "lumenis/core/branding.h"
#include "lumenis/ui/command_registry.h"
#include "lumenis/ui/user_guide.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

using namespace lumenis;
using namespace lumenis::ui;

class TestUserGuide : public QObject {
    Q_OBJECT

    static void touch(const QString& path) {
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("%PDF-1.4\n");
    }

private slots:
    void fileName() {
        QCOMPARE(userGuideFileName(), QStringLiteral("%1 User Guide.pdf").arg(QString::fromUtf8(branding::kProductName)));
    }

    // Windows and Linux: bin/ beside share/doc/<name>/.
    void besideTheProgram() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString bin = root.filePath(QStringLiteral("bin"));
        QVERIFY(QDir().mkpath(bin));
        QVERIFY(userGuidePath(bin).isEmpty());
        const QString pdf = root.filePath(
            QStringLiteral("share/doc/%1/%2").arg(QString::fromUtf8(branding::kExecutableName), userGuideFileName()));
        touch(pdf);
        QCOMPARE(userGuidePath(bin), QFileInfo(pdf).canonicalFilePath());
        QCOMPARE(userGuideUrl(bin), QUrl::fromLocalFile(QFileInfo(pdf).canonicalFilePath()));
    }

    // macOS: Contents/MacOS beside Contents/Resources.
    void inTheBundle() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString macos = root.filePath(QStringLiteral("App.app/Contents/MacOS"));
        QVERIFY(QDir().mkpath(macos));
        const QString pdf = root.filePath(QStringLiteral("App.app/Contents/Resources/") + userGuideFileName());
        touch(pdf);
        QCOMPARE(userGuidePath(macos), QFileInfo(pdf).canonicalFilePath());
    }

    // A development build has none: the guide on the project's GitHub page.
    void onGitHubWithoutOne() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QUrl url = userGuideUrl(root.path());
        QVERIFY(!url.isLocalFile());
        QVERIFY(url.toString().startsWith(QString::fromUtf8(branding::kHomepage)));
        QVERIFY(url.toString().endsWith(QStringLiteral("/docs/user/user-guide.md")));
    }

    void helpMenuCommand() {
        CommandRegistry registry;
        registry.loadBuiltin();
        QVERIFY(registry.contains(QStringLiteral("help.user_guide")));
    }
};

QTEST_MAIN(TestUserGuide)
#include "tst_user_guide.moc"
