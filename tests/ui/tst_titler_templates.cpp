// Titler+ templates in the application (ROADMAP 6.8c4a; FX Guide p.319-320; MainWindow::editTitleTemplate,
// saveTitleTemplate): a template opens in the Record monitor (Edit Template, or dragged there), the Dashboard's Save
// updates it and Save As makes a copy, and opening another sequence asks to save unsaved changes. The Effect Palette's
// Title Templates tab (15.5; 2026.12 FX Guide p.321-322, What's New 2026.12 p.17-18): All, User Templates kept outside the
// project, the bins' templates, List and Frame views, New/Edit/Rename/Duplicate/Delete, drops on segments and empty tracks.
#include "lumenis/ext/provider.h"
#include "lumenis/model/bin.h"
#include "lumenis/model/effect_template.h"
#include "lumenis/model/sequence.h"
#include "lumenis/model/titler.h"
#include "lumenis/ui/bin_container.h"
#include "lumenis/ui/command_registry.h"
#include "lumenis/ui/composer.h"
#include "lumenis/ui/effect_editor.h"
#include "lumenis/ui/effect_palette.h"
#include "lumenis/ui/timeline.h"
#include "lumenis/ui/main_window.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/theme.h"
#include "lumenis/ui/titler_tool.h"

#include <QDir>
#include <QFileInfo>
#include <QListWidget>
#include <QMenu>
#include <QTabBar>
#include <QTemporaryDir>
#include <QMimeData>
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

// A template of a red "Lower Third", 50 frames at 25 fps.
model::BinItem titleTemplate() {
    model::Effect e = model::titlerEffect();
    model::Title t;
    t.objects << model::textObject(t, QStringLiteral("Lower Third"), QPointF(-400, 300));
    t.objects[0].fill.color.color = QStringLiteral("#ff0000");
    model::setTitle(e, t);
    model::EffectTemplate tpl;
    tpl.effect = e;
    tpl.length = 50;
    tpl.editRate = Rational(25);
    return model::effectTemplateItem(tpl, QStringLiteral("Lower Third"), QDateTime::currentDateTimeUtc());
}

QString fillOf(const model::BinItem& item) {
    const auto t = model::effectTemplateOf(item);
    return t ? model::titleOf(t->effect).objects.value(0).fill.color.color : QString();
}

} // namespace

class TestTitlerTemplates : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { applyTheme(*qApp); }

    void editAndSave() {
        QTemporaryDir dir;
        ext::ProviderRegistry providers;
        CommandRegistry commands;
        commands.loadBuiltin();
        MainWindow window(commands, providers);
        window.settings().setUser(dir.filePath("Users"), QStringLiteral("ed"));
        model::ProjectEntry project;
        project.folder = dir.filePath("Film");
        project.settings.name = QStringLiteral("Film");
        QDir().mkpath(project.folder);
        window.setProject(project);
        settle();
        BinContainer& bins = window.binContainer();
        const QString binId = bins.newBin();
        settle();
        BinDocument* doc = bins.document(binId);
        QVERIFY(doc);
        const model::BinItem tpl = titleTemplate();
        doc->addItem(tpl);
        QVERIFY(model::isTitleTemplate(tpl));

        // "Either method opens the template in the Record monitor" (p.320).
        QVERIFY(window.editTitleTemplate(binId, tpl.id));
        settle();
        Composer& composer = window.composer();
        const model::LoadedClip* rec = composer.state(MonitorId::Record).current();
        QVERIFY(rec);
        QCOMPARE(rec->item.name, QStringLiteral("Lower Third"));
        const model::Sequence seq = model::Sequence::fromItem(rec->item);
        QCOMPARE(seq.track(QStringLiteral("V1"))->segments.size(), 1);
        QCOMPARE(seq.track(QStringLiteral("V1"))->segments.at(0).length, 50);
        EffectEditor& editor = window.effectEditor();
        QVERIFY(editor.shownTitlerEffect());

        // A change, then Save: the template takes it.
        TitlerTool* tool = editor.titlerTool();
        tool->select({QStringLiteral("Text 1")});
        QVERIFY(tool->modifySelected(QStringLiteral("Color"), [](model::TitleObject& o) { o.fill.color.color = QStringLiteral("#00ff00"); }));
        settle();
        QCOMPARE(fillOf(*doc->bin().item(tpl.id)), QStringLiteral("#ff0000"));
        QVERIFY(window.saveTitleTemplate(false));
        QCOMPARE(fillOf(*doc->bin().item(tpl.id)), QStringLiteral("#00ff00"));

        // Save As: a copy with the changes, edited from then on.
        tool->select({QStringLiteral("Text 1")});
        QVERIFY(tool->modifySelected(QStringLiteral("Color"), [](model::TitleObject& o) { o.fill.color.color = QStringLiteral("#0000ff"); }));
        settle();
        QVERIFY(window.saveTitleTemplate(true));
        QCOMPARE(doc->bin().items.size(), 2);
        const model::BinItem* copy = nullptr;
        for (const model::BinItem& i : doc->bin().items) {
            if (i.id != tpl.id) copy = &i;
        }
        QVERIFY(copy);
        QCOMPARE(copy->name, QStringLiteral("Lower Third Copy"));
        QCOMPARE(fillOf(*copy), QStringLiteral("#0000ff"));
        QCOMPARE(fillOf(*doc->bin().item(tpl.id)), QStringLiteral("#00ff00"));
        const QString copyId = copy->id;

        // "Open another sequence in the Record monitor, which prompts you to save".
        tool->select({QStringLiteral("Text 1")});
        QVERIFY(tool->modifySelected(QStringLiteral("Color"), [](model::TitleObject& o) { o.fill.color.color = QStringLiteral("#ffff00"); }));
        settle();
        QStringList asked;
        window.setTemplateSavePrompt([&](const QString& name) {
            asked << name;
            return true;
        });
        model::BinItem other;
        other.id = model::newItemId();
        other.name = QStringLiteral("Cut");
        other.kind = model::BinItemKind::Sequence;
        other.editRate = Rational(25);
        model::Sequence::withDefaultTracks().storeIn(other);
        doc->addItem(other);
        composer.load(MonitorId::Record, binId, other);
        settle();
        QCOMPARE(asked, QStringList{QStringLiteral("Lower Third Copy")});
        QCOMPARE(fillOf(*doc->bin().item(copyId)), QStringLiteral("#ffff00"));
        // Unchanged: no question.
        composer.loadFromBin(MonitorId::Record, binId, {tpl.id}); // "Drag the template to the Record monitor"
        settle();
        QCOMPARE(composer.state(MonitorId::Record).current()->item.name, QStringLiteral("Lower Third"));
        composer.load(MonitorId::Record, binId, other);
        settle();
        QCOMPARE(asked.size(), 1);
        // Not a template: nothing opens.
        QVERIFY(!window.editTitleTemplate(binId, other.id));
    }

    void paletteTab() {
        QTemporaryDir dir;
        ext::ProviderRegistry providers;
        CommandRegistry commands;
        commands.loadBuiltin();
        MainWindow window(commands, providers);
        window.settings().setUser(dir.filePath("Users"), QStringLiteral("ed"));
        model::ProjectEntry project;
        project.folder = dir.filePath("Film");
        project.settings.name = QStringLiteral("Film");
        project.settings.format.editRate = Rational(25);
        QDir().mkpath(project.folder);
        window.setProject(project);
        settle();
        BinContainer& bins = window.binContainer();
        const QString binId = bins.newBin();
        settle();
        BinDocument* doc = bins.document(binId);
        const model::BinItem tpl = titleTemplate();
        doc->addItem(tpl);
        settle();

        // The tab: All, User Templates, then the bin with a template.
        EffectPalette& palette = window.effectPalette();
        int tab = -1;
        for (int i = 0; i < palette.tabBar()->count(); ++i)
            if (palette.tabBar()->tabText(i) == QLatin1String("Title Templates")) tab = i;
        QVERIFY(tab >= 0);
        palette.setTab(tab);
        QVERIFY(palette.showsTitleTemplates());
        QListWidget* cats = palette.categoryList();
        QCOMPARE(cats->count(), 3);
        QCOMPARE(cats->item(1)->text(), QStringLiteral("User Templates"));
        QCOMPARE(palette.effectList()->count(), 1);
        QCOMPARE(palette.templateAt(0)->second, tpl.id);
        // Frame View shows the first frame.
        palette.setTitleTemplateFrameView(true);
        QCOMPARE(palette.effectList()->viewMode(), QListView::IconMode);
        QCOMPARE(palette.effectList()->iconSize(), QSize(96, 54));
        palette.setTitleTemplateFrameView(false);

        // New in User Templates: kept beside the user's settings, opened in the Record monitor.
        const QString user = QString::fromLatin1(EffectPalette::kUserTitleTemplates);
        cats->setCurrentRow(1);
        std::unique_ptr<QMenu> menu(palette.titleTemplateMenu(-1));
        QVERIFY(menu->findChild<QAction*>(QStringLiteral("titleTemplate:new"))->isEnabled());
        QVERIFY(!menu->findChild<QAction*>(QStringLiteral("titleTemplate:delete"))->isEnabled());
        QVERIFY(window.titleTemplateAction(QStringLiteral("new"), user, {}, QStringLiteral("Logo Bug")));
        settle();
        BinDocument* users = window.userTitleTemplates();
        QCOMPARE(users->bin().items.size(), qsizetype(1));
        const QString logo = users->bin().items.first().id;
        QCOMPARE(window.composer().state(MonitorId::Record).current()->item.name, QStringLiteral("Logo Bug"));
        QVERIFY(QFileInfo::exists(window.userTitleTemplatesPath()));
        QCOMPARE(palette.effectList()->count(), 1);
        // Save from the Dashboard goes back into User Templates.
        QVERIFY(window.saveTitleTemplate(false));
        // Rename, Duplicate, Delete.
        QVERIFY(window.titleTemplateAction(QStringLiteral("rename"), user, logo, QStringLiteral("Corner Bug")));
        QCOMPARE(users->bin().item(logo)->name, QStringLiteral("Corner Bug"));
        QVERIFY(window.titleTemplateAction(QStringLiteral("duplicate"), user, logo));
        QCOMPARE(users->bin().items.size(), qsizetype(2));
        QCOMPARE(users->bin().items.last().name, QStringLiteral("Corner Bug Copy"));
        QVERIFY(!window.titleTemplateAction(QStringLiteral("delete"), user, users->bin().items.last().id, QStringLiteral("no")));
        QVERIFY(window.titleTemplateAction(QStringLiteral("delete"), user, users->bin().items.last().id, QStringLiteral("yes")));
        QCOMPARE(users->bin().items.size(), qsizetype(1));
        // All lists both places.
        cats->setCurrentRow(0);
        QCOMPARE(palette.effectList()->count(), 2);

        // "Available across projects": another window of the same user reads them.
        {
            CommandRegistry otherCommands;
            otherCommands.loadBuiltin();
            MainWindow other(otherCommands, providers);
            other.settings().setUser(dir.filePath("Users"), QStringLiteral("ed"));
            settle();
            QCOMPARE(other.userTitleTemplates()->bin().items.size(), qsizetype(1));
            QCOMPARE(other.userTitleTemplates()->bin().items.first().name, QStringLiteral("Corner Bug"));
        }

        // "Drag a template ... to a segment or to an empty track in the Timeline": the bin item drag lands on V2, empty.
        model::BinItem cut;
        cut.id = model::newItemId();
        cut.name = QStringLiteral("Cut");
        cut.kind = model::BinItemKind::Sequence;
        cut.editRate = Rational(25);
        model::Sequence::withDefaultTracks().storeIn(cut);
        doc->addItem(cut);
        window.composer().load(MonitorId::Record, binId, cut);
        settle();
        Timeline& timeline = window.timeline();
        model::Sequence seq = model::Sequence::fromItem(window.composer().state(MonitorId::Record).current()->item);
        if (!seq.track(QStringLiteral("V2"))) {
            seq.addTrack(model::TrackKind::Video);
            model::BinItem withV2 = window.composer().state(MonitorId::Record).current()->item;
            seq.storeIn(withV2);
            doc->replaceItem(withV2);
            window.composer().load(MonitorId::Record, binId, withV2);
            settle();
        }
        QMimeData mime;
        mime.setData(binItemsMime(), (user + QLatin1Char('\n') + logo).toUtf8());
        const auto dropped = timeline.droppedTemplate(&mime);
        QVERIFY(dropped);
        QVERIFY2(timeline.dropTemplate(QStringLiteral("V2"), 25, *dropped), qPrintable(timeline.lastMessage()));
        seq = model::Sequence::fromItem(window.composer().state(MonitorId::Record).current()->item);
        const model::Track* v2 = seq.track(QStringLiteral("V2"));
        QCOMPARE(v2->segments.size(), qsizetype(2));
        QVERIFY(v2->segments.at(1).effect && model::isTitlerEffect(*v2->segments.at(1).effect));
        QCOMPARE(v2->segments.at(1).length, 250); // ten seconds: the template says no length
    }
};

QTEST_MAIN(TestTitlerTemplates)
#include "tst_titler_templates.moc"
