// The last Bin settings (Editing Guide p.1153-1154; docs/spec/bin-settings.md): Frame View border
// colours and icons, Show local media icons, and Save single floating Bin Containers in Workspaces.
#include "lumenis/ext/provider.h"
#include "lumenis/media/media.h"
#include "lumenis/model/bin.h"
#include "lumenis/ui/bin_container.h"
#include "lumenis/ui/bin_view.h"
#include "lumenis/ui/command_registry.h"
#include "lumenis/ui/main_window.h"
#include "lumenis/ui/media_frames.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/theme.h"
#include "lumenis/ui/workspace.h"

#include <QAction>
#include <QDir>
#include <QHeaderView>
#include <QScrollBar>
#include <QTableView>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace lumenis;
using namespace lumenis::ui;

namespace {

void settle() {
    for (int i = 0; i < 3; ++i) {
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
}

struct Window {
    QTemporaryDir dir;
    ext::ProviderRegistry providers;
    CommandRegistry commands;
    std::unique_ptr<MainWindow> window;
    Window() {
        commands.loadBuiltin();
        window = std::make_unique<MainWindow>(commands, providers);
        window->resize(1100, 700);
        window->settings().setUser(dir.filePath("Users"), QStringLiteral("ed"));
        model::ProjectEntry project;
        project.folder = dir.filePath("Film");
        project.settings.name = QStringLiteral("Film");
        QDir().mkpath(project.folder);
        window->setProject(project);
        settle();
    }
};

// A mono WAV at 48 kHz: a second of silence, then a second swinging between -0.8 and 0.8.
QString writeWav(const QString& path) {
    media::WriterSettings ws;
    ws.format = QStringLiteral("wav");
    ws.audioCodec = QStringLiteral("pcm_f32le");
    ws.channels = 1;
    ws.sampleRate = 48000;
    media::MediaWriter w;
    if (!w.open(path, ws)) return {};
    std::vector<float> v(96000, 0.0f);
    for (int i = 48000; i < 96000; ++i) v[static_cast<std::size_t>(i)] = i % 2 ? 0.8f : -0.8f;
    return w.writeAudio(v.data(), 96000) && w.finish() ? path : QString();
}

// Whether a picture is a waveform thumbnail rather than the grey placeholder: some of it is the waveform's blue.
bool hasWaveform(const QImage& image) {
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = image.pixelColor(x, y);
            if (c.blue() > c.red() + 40) return true;
        }
    }
    return false;
}

// The widest number of bright rows in a column of the left and right halves.
int tallest(const QImage& image, bool left) {
    int best = 0;
    for (int x = left ? 0 : image.width() / 2 + 2; x < (left ? image.width() / 2 - 2 : image.width()); ++x) {
        int n = 0;
        for (int y = 0; y < image.height(); ++y) n += image.pixelColor(x, y).blue() > 100 ? 1 : 0;
        best = std::max(best, n);
    }
    return best;
}

} // namespace

class TestBinSettings : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { applyTheme(*qApp); }

    void frameView() {
        // "Blue - Precomputes and source side motion effects; Green - Master clips; Dark Green - Subclips
        // and Group clips; Red - Sequences" (p.1154).
        using K = model::BinItemKind;
        QVERIFY(BinAppearance::typeColor(K::MotionEffect).blue() > BinAppearance::typeColor(K::MotionEffect).red());
        QVERIFY(BinAppearance::typeColor(K::MasterClip).green() > BinAppearance::typeColor(K::MasterClip).red());
        QVERIFY(BinAppearance::typeColor(K::Subclip).green() < BinAppearance::typeColor(K::MasterClip).green());
        QCOMPARE(BinAppearance::typeColor(K::Subclip), BinAppearance::typeColor(K::Group));
        QVERIFY(BinAppearance::typeColor(K::Sequence).red() > BinAppearance::typeColor(K::Sequence).green());
        QVERIFY(!BinAppearance::typeColor(K::Title).isValid());

        Window w;
        Settings& s = w.window->settings();
        QCOMPARE(BinAppearance::current().frameBorders, BinAppearance::FrameBorders::Type);
        QVERIFY(BinAppearance::current().frameIcons);
        s.setValue(QStringLiteral("Bin"), QStringLiteral("frameBorders"), QStringLiteral("clip"));
        s.setValue(QStringLiteral("Bin"), QStringLiteral("frameIcons"), false);
        settle();
        QCOMPARE(BinAppearance::current().frameBorders, BinAppearance::FrameBorders::ClipColor);
        QVERIFY(!BinAppearance::current().frameIcons);
    }

    void localMediaIcons() {
        // "Clip icons will appear blue to indicate the media is local" (p.1154).
        Window w;
        QVERIFY(BinAppearance::mediaTint());
        const QString file = w.dir.filePath("clip.mov");
        {
            QFile f(file);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("x");
        }
        model::BinItem clip;
        clip.id = QStringLiteral("c");
        clip.kind = model::BinItemKind::MasterClip;
        clip.link = QJsonObject{{QStringLiteral("path"), file}};
        qputenv("LUMENIS_SHARED_BINS", "none");
        const QColor local = BinAppearance::mediaTint()(clip);
        QVERIFY(local.isValid());
        QVERIFY(local.blue() > local.red());
        // On shared storage, or with the file gone, the icon stays as it is.
        qputenv("LUMENIS_SHARED_BINS", "all");
        QVERIFY(!BinAppearance::mediaTint()(clip).isValid());
        qputenv("LUMENIS_SHARED_BINS", "none");
        QFile::remove(file);
        QVERIFY(!BinAppearance::mediaTint()(clip).isValid());
        qunsetenv("LUMENIS_SHARED_BINS");
        // Off by default; the setting turns it on.
        QVERIFY(!BinAppearance::current().localMediaIcons);
        w.window->settings().setValue(QStringLiteral("Bin"), QStringLiteral("localMediaIcons"), true);
        settle();
        QVERIFY(BinAppearance::current().localMediaIcons);
    }

    void leftLock() {
        // "Use the Bin Left Lock to lock the columns when performing horizontal scrolling ... the columns to the left
        // of the Bin Left Lock remain in place" (2026.12 guide p.272-273).
        Window w;
        BinContainer& bins = w.window->binContainer();
        const QString binId = bins.newBin();
        BinDocument* doc = bins.openBin(binId);
        QVERIFY(doc);
        BinView* view = bins.viewFor(doc);
        QVERIFY(view);
        view->setMode(model::BinViewMode::Text);
        w.window->show();
        bins.resize(500, 400);
        settle();
        // Shown by default, locking Name (with the icon column before it).
        QVERIFY(doc->bin().display.leftLock);
        QVERIFY(view->leftLockShown());
        QCOMPARE(view->leftLockAfter(), QStringLiteral("Name"));
        QTableView* locked = view->lockedTable();
        QVERIFY(locked);
        QVERIFY(locked->isVisible());
        QVERIFY(!locked->isColumnHidden(BinItemModel::kNameColumn));
        QVERIFY(locked->isColumnHidden(BinItemModel::kNameColumn + 1));
        QCOMPARE(locked->columnWidth(BinItemModel::kNameColumn), view->table()->columnWidth(BinItemModel::kNameColumn));

        // Scrolled right, the bin's table moves and the locked columns stay at the left.
        QScrollBar* scroll = view->table()->horizontalScrollBar();
        QVERIFY(scroll->maximum() > 0);
        const int lockedLeft = locked->geometry().left();
        scroll->setValue(scroll->maximum());
        settle();
        QVERIFY(view->table()->horizontalHeader()->offset() > 0);
        QCOMPARE(locked->horizontalHeader()->offset(), 0);
        QCOMPARE(locked->geometry().left(), lockedLeft);
        // The rows scroll together.
        model::BinItem clip;
        for (int i = 0; i < 60; ++i) {
            clip.id = QStringLiteral("c%1").arg(i);
            clip.name = QStringLiteral("Clip %1").arg(i);
            doc->addItem(clip);
        }
        settle();
        view->table()->verticalScrollBar()->setValue(view->table()->verticalScrollBar()->maximum());
        QCOMPARE(locked->verticalScrollBar()->value(), view->table()->verticalScrollBar()->value());
        // Selecting in the locked columns selects the row in the bin's table (one selection).
        QCOMPARE(locked->selectionModel(), view->table()->selectionModel());

        // Moved to the next heading: two columns locked, kept with the bin.
        const QString next = doc->bin().display.columns.first();
        view->setLeftLockAfter(next);
        settle();
        QCOMPARE(doc->bin().display.leftLockAfter, next);
        QVERIFY(!locked->isColumnHidden(BinItemModel::kNameColumn + 1));
        QVERIFY(locked->isColumnHidden(BinItemModel::kNameColumn + 2));
        // A heading the bin does not show falls back to Name.
        view->setLeftLockAfter(QStringLiteral("No Such Column"));
        QCOMPARE(view->leftLockAfter(), next);

        // Dragging the handle to Name's right edge locks Name alone again.
        scroll->setValue(0);
        settle();
        QWidget* handle = view->table()->findChild<QWidget*>(QStringLiteral("binLeftLockHandle"));
        QVERIFY(handle && handle->isVisible());
        QHeaderView* header = view->table()->horizontalHeader();
        const int edge = view->table()->frameWidth() + header->sectionPosition(BinItemModel::kNameColumn) +
                         header->sectionSize(BinItemModel::kNameColumn);
        QTest::mousePress(handle, Qt::LeftButton, {}, QPoint(2, 5));
        QTest::mouseMove(handle, handle->mapFrom(view->table(), QPoint(edge + 3, handle->y() + 5)));
        QTest::mouseRelease(handle, Qt::LeftButton, {}, handle->mapFrom(view->table(), QPoint(edge + 3, handle->y() + 5)));
        settle();
        QCOMPARE(doc->bin().display.leftLockAfter, QStringLiteral("Name"));

        // Only in Text view (p.273).
        view->setMode(model::BinViewMode::Frame);
        settle();
        QVERIFY(!view->leftLockShown());
        QVERIFY(!view->lockedTable());
        view->setMode(model::BinViewMode::Text);
        settle();

        // Bin > Hide Left Lock, then Show Left Lock: the item's text follows the active bin.
        QAction* item = w.commands.action(QStringLiteral("bin.left_lock"));
        bins.activateWindow();
        QCOMPARE(bins.activeView(), view);
        QCOMPARE(item->text(), QStringLiteral("Hide Left Lock"));
        QVERIFY(item->isEnabled());
        item->trigger();
        settle();
        QVERIFY(!doc->bin().display.leftLock);
        QVERIFY(!view->lockedTable());
        QCOMPARE(item->text(), QStringLiteral("Show Left Lock"));
        // Kept with the bin.
        QVERIFY(bins.saveBin(doc));
        QVERIFY(!model::BinFile::read(doc->path())->display.leftLock);

        // Override Left Lock for all Bins to be Visible: every bin shows it, and the bin's own Show/Hide is refused.
        Settings& s = w.window->settings();
        const QString ui = QStringLiteral("Interface");
        s.setValue(ui, QStringLiteral("overrideLeftLock"), true);
        s.setValue(ui, QStringLiteral("overrideLeftLockTo"), QStringLiteral("visible"));
        settle();
        QVERIFY(view->leftLockShown());
        QVERIFY(view->lockedTable());
        item->trigger();
        settle();
        QVERIFY(!doc->bin().display.leftLock);
        s.setValue(ui, QStringLiteral("overrideLeftLockTo"), QStringLiteral("hidden"));
        settle();
        QVERIFY(!view->lockedTable());
        s.setValue(ui, QStringLiteral("overrideLeftLock"), false);
        settle();

        // Show Bin Left Lock by default for new Bins, off.
        s.setValue(ui, QStringLiteral("leftLockDefault"), false);
        settle();
        const QString other = bins.newBin();
        BinDocument* otherDoc = bins.openBin(other);
        QVERIFY(otherDoc);
        QVERIFY(!otherDoc->bin().display.leftLock);
        QVERIFY(otherDoc->bin().display.waveformThumbnails);
    }

    void waveformThumbnails() {
        // "Audio-only clips can display an audio waveform thumbnail instead of a representative video frame"; "While
        // a waveform thumbnail is being generated, a grayscale placeholder is displayed. If media is offline, the
        // thumbnail displays "Audio Offline."" (2026.12 guide p.252-253).
        Window w;
        BinContainer& bins = w.window->binContainer();
        const QString binId = bins.newBin();
        BinDocument* doc = bins.openBin(binId);
        QVERIFY(doc);
        BinView* view = bins.viewFor(doc);
        const QString wav = writeWav(w.dir.filePath(QStringLiteral("dialogue.wav")));
        QVERIFY(!wav.isEmpty());
        const QStringList ids = w.window->linkFiles(binId, {wav});
        QCOMPARE(ids.size(), 1);
        const model::BinItem clip = *doc->bin().item(ids.first());
        const QSize size(96, 54);

        QVERIFY(BinAppearance::waveformPicture());
        std::optional<QImage> picture = BinAppearance::waveformPicture()(clip, size);
        QVERIFY(picture);
        QCOMPARE(picture->size(), size);
        // Worked out on the cache's thread, then drawn: silence on the left, the loud second on the right.
        QTRY_VERIFY_WITH_TIMEOUT(hasWaveform(*BinAppearance::waveformPicture()(clip, size)), 10000);
        picture = BinAppearance::waveformPicture()(clip, size);
        QVERIFY(tallest(*picture, false) > size.height() / 2);
        QVERIFY(tallest(*picture, true) <= 2);
        // The Frame view shows it while the bin shows thumbnails (on by default).
        view->setMode(model::BinViewMode::Frame);
        settle();
        QVERIFY(view->waveformThumbnailsShown());
        QVERIFY(hasWaveform(view->frameView()->picture(clip.id, size)));

        // Bin > Hide Audio Waveform Thumbnails: the clip shows its frame (none for sound) again.
        QAction* item = w.commands.action(QStringLiteral("bin.waveform_thumbnails"));
        bins.activateWindow();
        QCOMPARE(bins.activeView(), view);
        QCOMPARE(item->text(), QStringLiteral("Hide Audio Waveform Thumbnails"));
        item->trigger();
        settle();
        QVERIFY(!doc->bin().display.waveformThumbnails);
        QVERIFY(!hasWaveform(view->frameView()->picture(clip.id, size)));
        QCOMPARE(item->text(), QStringLiteral("Show Audio Waveform Thumbnails"));
        // Override audio waveform for all Bins to be Visible.
        Settings& s = w.window->settings();
        const QString ui = QStringLiteral("Interface");
        s.setValue(ui, QStringLiteral("overrideWaveform"), true);
        s.setValue(ui, QStringLiteral("overrideWaveformTo"), QStringLiteral("visible"));
        settle();
        QVERIFY(hasWaveform(view->frameView()->picture(clip.id, size)));
        s.setValue(ui, QStringLiteral("overrideWaveform"), false);
        settle();

        // A clip with picture keeps its frame.
        model::BinItem video = clip;
        QJsonObject link = video.link;
        link.insert(QStringLiteral("videoStream"), 0);
        video.link = link;
        QVERIFY(!BinAppearance::waveformPicture()(video, size));
        // Offline media: grey, with no waveform.
        QVERIFY(QFile::remove(wav));
        if (MediaFrames* frames = MediaFrames::instance()) frames->clear();
        model::BinItem offline = clip;
        offline.id = QStringLiteral("offline");
        offline.link = QJsonObject(clip.link);
        QJsonObject moved = offline.link;
        moved.insert(QStringLiteral("path"), w.dir.filePath(QStringLiteral("gone.wav")));
        offline.link = moved;
        picture = BinAppearance::waveformPicture()(offline, size);
        QVERIFY(picture);
        QVERIFY(!hasWaveform(*picture));
        const QColor middle = picture->pixelColor(2, 2);
        QCOMPARE(middle.red(), middle.blue());
    }

    void singleFloatingInWorkspaces() {
        // "Select this option if you want a floating Bin Container that is not tabbed or paneled with other
        // tools or Bin Containers to be saved into a workspace" (p.1153).
        Window w;
        MainWindow& win = *w.window;
        BinContainer& bins = win.binContainer();
        const QString a = bins.newBin();
        settle();
        win.settings().setValue(QStringLiteral("Bin"), QStringLiteral("saveSingleFloating"), true);
        settle();
        bins.floatBin(bins.document(a), QRect(80, 80, 420, 320));
        settle();
        WorkspaceManager& spaces = win.workspaces();
        spaces.saveCurrent();
        const QString home = spaces.active();
        // Docked again, then the workspace is applied again: the bin floats where it was.
        bins.dockBin(bins.document(a), nullptr, BinDropSide::Tab);
        settle();
        QCOMPARE(bins.floatingContainers().size(), 0);
        QString other;
        for (const QString& n : spaces.names()) {
            if (n != home && other.isEmpty()) other = n;
        }
        QVERIFY(spaces.activate(other));
        spaces.restoreToSaved();
        QVERIFY(spaces.activate(home));
        spaces.restoreToSaved();
        settle();
        QCOMPARE(bins.floatingContainers().size(), 1);
        QCOMPARE(bins.floatingContainers().first()->geometry().size(), QSize(420, 320));
    }
};

QTEST_MAIN(TestBinSettings)
#include "tst_bin_settings.moc"
