// The Lottie effect in the application (2026.12 FX Guide p.219-220; What's New 2026.12 p.19-20; ROADMAP 15.8b;
// docs/spec/lottie.md): the effect from the Effect Palette onto a clip, its Select Lottie File and Edit Lottie buttons
// in the Effect Editor, the animation kept in the effect as one undo step, and the Select Lottie Animation window. The
// animation is our own (tests/data/lottie/box.json). The Lottie Editor (15.8c) on our animation with a text layer
// (tests/data/lottie/title.json).
#include "lumenis/model/bin.h"
#include "lumenis/model/lottie_effect.h"
#include "lumenis/model/sequence.h"
#include "lumenis/ui/composer.h"
#include "lumenis/ui/effect_editor.h"
#include "lumenis/ui/effect_palette.h"
#include "lumenis/ui/lottie_dialogs.h"
#include "lumenis/ui/timeline.h"

#include <QApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QTableWidget>
#include <QFile>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>

using namespace lumenis;
using namespace lumenis::ui;
using lumenis::model::BinItem;
using lumenis::model::BinItemKind;

namespace {

QByteArray box() {
    QFile f(QStringLiteral(LUMENIS_TEST_DATA "/lottie/box.json"));
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QByteArray title() {
    QFile f(QStringLiteral(LUMENIS_TEST_DATA "/lottie/title.json"));
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

BinItem sequence() {
    BinItem s;
    s.id = model::newItemId();
    s.name = QStringLiteral("Cut");
    s.kind = BinItemKind::Sequence;
    s.editRate = Rational(25);
    model::Sequence seq = model::Sequence::withDefaultTracks();
    model::Segment a;
    a.clipId = QStringLiteral("a");
    a.name = QStringLiteral("A");
    a.sourceTrack = QStringLiteral("V1");
    a.length = 50;
    seq.splice(QStringLiteral("V1"), 0, {a});
    seq.storeIn(s);
    return s;
}

void settle() {
    for (int i = 0; i < 3; ++i) {
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
}

} // namespace

class TestLottieUi : public QObject {
    Q_OBJECT

private slots:
    // "Apply the Lottie Effect to a clip in the Timeline. Open the Effect Editor. Click Select Lottie File ... Click Load.
    // The Lottie animation is loaded into the effect and appears in the sequence" (p.219).
    void effectAndEditor() {
        Composer composer;
        Timeline timeline{composer};
        EffectEditor editor{timeline};
        timeline.setSequenceStore([](const QString&, const BinItem&, bool) { return true; });
        composer.load(MonitorId::Record, QStringLiteral("bin"), sequence());
        const EffectInfo* lottie = EffectCatalog::builtin().find(QString::fromLatin1(model::kLottieEffectCategory),
                                                                 QString::fromLatin1(model::kLottieEffectName));
        QVERIFY(lottie);
        QVERIFY(lottie->segment);
        QVERIFY(timeline.dropEffect(QStringLiteral("V1"), 10, *lottie));
        editor.show();
        composer.moveTo(MonitorId::Record, 10);
        settle();
        editor.refresh();
        QCOMPARE(editor.effectName(), QStringLiteral("Lottie Effect"));
        // The buttons tell MainWindow; Edit Lottie waits for an animation.
        QSignalSpy actions(&editor, &EffectEditor::lottieActionRequested);
        auto* select = editor.findChild<QToolButton*>(QStringLiteral("param:Lottie Effect/Select Lottie File"));
        auto* edit = editor.findChild<QToolButton*>(QStringLiteral("param:Lottie Animation/Edit Lottie"));
        QVERIFY(select && edit);
        QVERIFY(!edit->isEnabled());
        select->click();
        QCOMPARE(actions.size(), 1);
        QCOMPARE(actions.first().first().toString(), QStringLiteral("select"));
        // Load: the animation goes into the effect, one undo step.
        QVERIFY(editor.setLottieAnimation({QStringLiteral("/x/box.json"), box(), QStringLiteral("Box")}));
        settle();
        const model::Sequence seq = model::Sequence::fromItem(composer.state(MonitorId::Record).current()->item);
        const auto& effect = seq.track(QStringLiteral("V1"))->segments.first().effect;
        QVERIFY(effect && model::lottieAnimationOf(*effect));
        QCOMPARE(model::lottieAnimationOf(*effect)->json, box());
        editor.refresh();
        QCOMPARE(editor.findChild<QLabel*>(QStringLiteral("lottieFile"))->text(), QStringLiteral("box.json"));
        QVERIFY(editor.findChild<QToolButton*>(QStringLiteral("param:Lottie Animation/Edit Lottie"))->isEnabled());
        timeline.perform(QStringLiteral("edit.undo"));
        const model::Sequence undone = model::Sequence::fromItem(composer.state(MonitorId::Record).current()->item);
        QVERIFY(!model::lottieAnimationOf(*undone.track(QStringLiteral("V1"))->segments.first().effect));
    }

    // The Lottie Editor (What's New p.20's picture): text layers edited, fonts and Size, the transport and its labels,
    // Speed and Loop, Reset, Save As..., and Apply into the effect as one undo step.
    void lottieEditor() {
        // Our own fonts folder: the system's DejaVu Sans where there is one.
        QTemporaryDir fonts;
        const QString dejavu = QStringLiteral("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
        const bool haveFont = QFile::exists(dejavu) && QFile::copy(dejavu, fonts.filePath(QStringLiteral("DejaVuSans.ttf")));
        media::setLottieFontFolders({fonts.path()});

        LottieEditorContext context;
        context.animation = {QStringLiteral("/x/title.json"), title(), QStringLiteral("Title")};
        context.length = 60;
        context.rate = Rational(30);
        context.startTimecode = 108000; // 01:00:00:00
        context.speed = 100;
        context.repeats = 1;
        LottieEditor editor(context);
        editor.resize(900, 600);
        QCOMPARE(editor.textLayers()->rowCount(), 1);
        QCOMPARE(editor.textLayers()->item(0, 0)->text(), QStringLiteral("Headline"));
        QCOMPARE(editor.textLayers()->item(0, 1)->text(), QStringLiteral("GOAL"));
        QVERIFY(!editor.noLayersLabel()->isVisibleTo(&editor));
        QCOMPARE(editor.keyframeDots(), (QList<double>{0, 10, 30, 50}));
        QCOMPARE(editor.positionText(), QStringLiteral("TC1 01:00:00:00  Frame 0  Lottie TC 00:00:00:00  Lottie Frame 0"));
        QCOMPARE(editor.durationText(), QStringLiteral("Lottie Duration 00:00:01:29  Frame 59  Effect Duration 00:00:01:29  Frame 59"));
        QVERIFY(!editor.shownImage().isNull());
        // The transport.
        editor.findChild<QPushButton*>(QStringLiteral("lottieStep10"))->click();
        editor.findChild<QPushButton*>(QStringLiteral("lottieStep1"))->click();
        QCOMPARE(editor.position(), 11);
        QCOMPARE(editor.lottieFrame(), 11.0);
        editor.findChild<QPushButton*>(QStringLiteral("lottieEnd"))->click();
        QCOMPARE(editor.position(), 59);
        editor.findChild<QPushButton*>(QStringLiteral("lottieStart"))->click();
        QCOMPARE(editor.position(), 0);
        // Speed: half speed plays half the animation's frames; Loop plays it again.
        editor.setPosition(20);
        editor.speedBox()->setValue(50);
        QCOMPARE(editor.lottieFrame(), 10.0);
        editor.loopBox()->setValue(2);
        QCOMPARE(editor.repeats(), 3);
        // Text, font and size: the animation changes and the Viewer with it.
        editor.setPosition(0);
        const QImage before = editor.shownImage();
        auto* text = editor.textLayers()->item(0, 1);
        text->setText(QStringLiteral("WIN"));
        QCOMPARE(media::lottieTextLayers(editor.animation().json).first().text, QStringLiteral("WIN"));
        if (haveFont) QVERIFY(editor.shownImage() != before);
        editor.selectAll();
        editor.sizeSlider()->setValue(24);
        QCOMPARE(media::lottieTextLayers(editor.animation().json).first().size, 24.0);
        if (haveFont) {
            QCOMPARE(editor.families()->count(), 1);
            QCOMPARE(editor.families()->currentItem()->text(), QStringLiteral("DejaVu Sans"));
            editor.fontSearch()->setText(QStringLiteral("zzz"));
            QCOMPARE(editor.families()->count(), 0);
            editor.fontSearch()->clear();
            QCOMPARE(editor.families()->count(), 1);
        }
        // Save As...: the changed animation in a file of its own, which the effect then names.
        QTemporaryDir saved;
        const QString path = saved.filePath(QStringLiteral("win.json"));
        editor.setSaveAsHook([&] { return path; });
        editor.findChild<QPushButton*>(QStringLiteral("lottieSaveAs"))->click();
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(media::lottieTextLayers(file.readAll()).first().text, QStringLiteral("WIN"));
        QCOMPARE(editor.animation().file, path);
        // Reset: as the editor opened.
        editor.findChild<QPushButton*>(QStringLiteral("lottieReset"))->click();
        QCOMPARE(editor.textLayers()->item(0, 1)->text(), QStringLiteral("GOAL"));
        QCOMPARE(editor.animation().json, title());
        QCOMPARE(editor.speed(), 100.0);
        QCOMPARE(editor.repeats(), 1);

        // An animation without text says so.
        LottieEditorContext plain = context;
        plain.animation = {QStringLiteral("/x/box.json"), box(), QStringLiteral("Box")};
        LottieEditor none(plain);
        QCOMPARE(none.textLayers()->rowCount(), 0);
        QVERIFY(none.noLayersLabel()->isVisibleTo(&none));
        QCOMPARE(none.noLayersLabel()->text(), QStringLiteral("No text layers to edit"));
        media::setLottieFontFolders({});
    }

    // Apply through the Effect Editor: the changed animation, Speed and Repeat Count, one undo step.
    void applyEdits() {
        Composer composer;
        Timeline timeline{composer};
        EffectEditor editor{timeline};
        timeline.setSequenceStore([](const QString&, const BinItem&, bool) { return true; });
        composer.load(MonitorId::Record, QStringLiteral("bin"), sequence());
        const EffectInfo* lottie = EffectCatalog::builtin().find(QString::fromLatin1(model::kLottieEffectCategory),
                                                                 QString::fromLatin1(model::kLottieEffectName));
        QVERIFY(lottie && timeline.dropEffect(QStringLiteral("V1"), 10, *lottie));
        editor.show();
        composer.moveTo(MonitorId::Record, 10);
        settle();
        editor.refresh();
        QVERIFY(!editor.lottieShown());
        QVERIFY(editor.setLottieAnimation({QStringLiteral("/x/title.json"), title(), QStringLiteral("Title")}));
        settle();
        editor.refresh();
        const auto shown = editor.lottieShown();
        QVERIFY(shown);
        QCOMPARE(shown->length, 50);
        QCOMPARE(shown->speed, 100.0);
        QCOMPARE(shown->repeats, 1);
        QVERIFY(editor.findChild<QToolButton*>(QStringLiteral("param:Lottie Animation/Edit Lottie"))->isEnabled());
        QSignalSpy actions(&editor, &EffectEditor::lottieActionRequested);
        editor.findChild<QToolButton*>(QStringLiteral("param:Lottie Animation/Edit Lottie"))->click();
        QCOMPARE(actions.size(), 1);
        QCOMPARE(actions.first().first().toString(), QStringLiteral("edit"));
        QList<media::LottieTextLayer> layers = media::lottieTextLayers(title());
        layers.first().text = QStringLiteral("WIN");
        QVERIFY(editor.applyLottieEdit({QStringLiteral("/x/title.json"), media::withLottieText(title(), layers), QStringLiteral("Title")}, 50, 2));
        settle();
        const auto effectOf = [&] {
            return *model::Sequence::fromItem(composer.state(MonitorId::Record).current()->item).track(QStringLiteral("V1"))->segments.first().effect;
        };
        QCOMPARE(media::lottieTextLayers(model::lottieAnimationOf(effectOf())->json).first().text, QStringLiteral("WIN"));
        const QJsonObject params = effectOf().parameters.value(QString::fromLatin1(model::kLottieAnimationCategory)).toObject();
        QCOMPARE(params.value(QStringLiteral("Playback Speed (%)")).toDouble(), 50.0);
        QCOMPARE(params.value(QStringLiteral("Repeat Count")).toInt(), 2);
        timeline.perform(QStringLiteral("edit.undo"));
        QCOMPARE(media::lottieTextLayers(model::lottieAnimationOf(effectOf())->json).first().text, QStringLiteral("GOAL"));
    }

    // The Select Lottie Animation window (What's New p.19's picture).
    void selectWindow() {
        QTemporaryDir dir;
        QVERIFY(QFile::copy(QStringLiteral(LUMENIS_TEST_DATA "/lottie/box.json"), dir.filePath(QStringLiteral("box.json"))));
        QVERIFY(QFile::copy(QStringLiteral(LUMENIS_TEST_DATA "/lottie/box.json"), dir.filePath(QStringLiteral("Logo.json"))));
        QFile other(dir.filePath(QStringLiteral("settings.json")));
        QVERIFY(other.open(QIODevice::WriteOnly));
        other.write("{\"not\": \"lottie\"}");
        other.close();
        LottieBrowser browser(dir.path());
        // The animations only, with their lengths as pictured.
        QCOMPARE(browser.shownFiles(), (QStringList{"box.json", "Logo.json"}));
        QCOMPARE(LottieBrowser::describe(*media::lottieInfo(box())), QStringLiteral("2.00s · 50 fr · 25 fps"));
        QVERIFY(!browser.loadButton()->isEnabled());
        // Search: "Filter Lottie files".
        browser.searchBox()->setText(QStringLiteral("logo"));
        QCOMPARE(browser.shownFiles(), QStringList{QStringLiteral("Logo.json")});
        browser.searchBox()->clear();
        QVERIFY(browser.selectFile(QStringLiteral("box.json")));
        QVERIFY(browser.loadButton()->isEnabled());
        QCOMPARE(browser.selectedFile(), dir.filePath(QStringLiteral("box.json")));
        QCOMPARE(browser.statusLine()->text(), QStringLiteral("box.json · 2.00s · 50 fr · 25 fps"));
        // Scrub: the frame across the thumbnail.
        browser.scrub(QStringLiteral("box.json"), 0.0);
        const QImage first = browser.thumbnail(QStringLiteral("box.json"));
        browser.scrub(QStringLiteral("box.json"), 1.0);
        QVERIFY(browser.thumbnail(QStringLiteral("box.json")) != first);
        // Refresh after a file goes: listed no more.
        QVERIFY(QFile::remove(dir.filePath(QStringLiteral("Logo.json"))));
        browser.refresh();
        QCOMPARE(browser.shownFiles(), QStringList{QStringLiteral("box.json")});
        QCOMPARE(browser.selectedFile(), dir.filePath(QStringLiteral("box.json")));
        // An empty folder says so.
        QTemporaryDir empty;
        browser.setFolder(empty.path());
        QVERIFY(browser.shownFiles().isEmpty());
        QVERIFY(!browser.statusLine()->text().isEmpty());
    }
};

QTEST_MAIN(TestLottieUi)
#include "tst_lottie_ui.moc"
