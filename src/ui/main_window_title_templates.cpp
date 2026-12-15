// Title Designer templates in the Effect Palette (2026.12 FX Guide p.321-322; What's New 2026.12 p.17-18; Phase 15.5;
// docs/spec/titler.md "15.5"): the Title Templates tab's User Templates, kept in a bin file beside the user's settings so
// every project sees them; the tab's list of the open bins' templates; its right-click New, Edit, Rename, Duplicate and
// Delete; and the template look-ups (templateDocument) that let User Templates be edited, saved and dropped as the
// bins' templates are.
#include "lumenis/ui/main_window.h"

#include "lumenis/media/titler.h"
#include "lumenis/model/effect_template.h"
#include "lumenis/model/titler.h"
#include "lumenis/ui/bin_container.h"
#include "lumenis/ui/bin_view.h"
#include "lumenis/ui/effect_palette.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/tool_windows.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QInputDialog>
#include <QMessageBox>

namespace lumenis::ui {

namespace {

const QString kUserBin = QString::fromLatin1(EffectPalette::kUserTitleTemplates);

} // namespace

QString MainWindow::userTitleTemplatesPath() const {
    // "User Templates are stored outside the project and are available across projects" (2026.12 FX Guide p.321). Ours:
    // a bin file beside the user's settings, as the classic Title_Templates folder is (p.360); none without a user.
    const QString settingsPath = settings_->path(model::SettingsScope::User);
    if (settingsPath.isEmpty()) return {};
    return QFileInfo(settingsPath).dir().filePath(QStringLiteral("Title Designer Templates.cthbin"));
}

void MainWindow::loadUserTitleTemplates() {
    const QString path = userTitleTemplatesPath();
    model::Bin bin;
    if (!path.isEmpty() && QFileInfo::exists(path)) {
        QString error;
        if (const auto read = model::BinFile::read(path, &error)) {
            bin = *read;
        } else {
            reportFailure(this, tr("User Templates: %1").arg(error));
        }
    }
    bin.name = tr("User Templates");
    delete userTitleTemplates_;
    userTitleTemplates_ = new BinDocument(kUserBin, path, bin, this);
    // Kept at once: there is no bin window to save it from.
    connect(userTitleTemplates_, &BinDocument::itemsChanged, this, [this] {
        if (!userTitleTemplates_->path().isEmpty()) {
            QString error;
            QDir().mkpath(QFileInfo(userTitleTemplates_->path()).path());
            if (!userTitleTemplates_->save(&error)) reportFailure(this, tr("User Templates: %1").arg(error));
        }
        refreshTemplateBins();
    });
    refreshTemplateBins();
}

void MainWindow::setUpTitleTemplates() {
    loadUserTitleTemplates();
    connect(settings_, &Settings::userChanged, this, &MainWindow::loadUserTitleTemplates);
    effectPalette_->setTitleTemplatePicture([this](const QString& binId, const QString& itemId, QSize size) -> QImage {
        const BinDocument* doc = templateDocument(binId);
        const model::BinItem* item = doc ? doc->bin().item(itemId) : nullptr;
        const auto t = item ? model::effectTemplateOf(*item) : std::nullopt;
        // "Avid Titler+ templates are displayed as a still image of the template's first frame, with titles displayed
        // over a black background" (p.322).
        return t ? media::titleFirstFrame(t->effect, t->length, size) : QImage();
    });
    connect(effectPalette_, &EffectPalette::titleTemplateRequested, this,
            [this](const QString& action, const QString& binId, const QString& itemId) { titleTemplateAction(action, binId, itemId); });
}

BinDocument* MainWindow::templateDocument(const QString& binId) const {
    if (binId == kUserBin) return userTitleTemplates_;
    return binContainer_->document(binId);
}

QList<TemplateBin> MainWindow::titleTemplateBins() const {
    QList<TemplateBin> out;
    auto add = [&out](const BinDocument& doc) {
        TemplateBin bin{doc.nodeId(), doc.bin().name, {}};
        for (const model::BinItem& item : doc.bin().items)
            if (model::isTitleTemplate(item)) bin.templates << TemplateBin::Entry{item.id, item.name, false};
        out << bin;
    };
    if (userTitleTemplates_) add(*userTitleTemplates_);
    for (const BinDocument* doc : binContainer_->openDocuments()) add(*doc);
    return out;
}

bool MainWindow::titleTemplateAction(const QString& action, const QString& binId, const QString& itemId, std::optional<QString> answer) {
    BinDocument* doc = templateDocument(binId);
    auto fail = [this](const QString& text) {
        reportFailure(this, tr("Title Templates: %1").arg(text));
        return false;
    };
    if (!doc) return fail(tr("The bin is not open."));
    const model::BinItem* item = itemId.isEmpty() ? nullptr : doc->bin().item(itemId);
    if (action != QLatin1String("new") && (!item || !model::isTitleTemplate(*item))) return fail(tr("Select a template first."));
    if (action == QLatin1String("edit")) return editTitleTemplate(binId, itemId);
    if (doc->isReadOnly()) return fail(tr("The bin is locked by another user."));
    QStringList names;
    for (const model::BinItem& i : doc->bin().items) names << i.name;
    auto freeName = [&names](const QString& base) {
        QString name = base;
        for (int n = 2; names.contains(name); ++n) name = QStringLiteral("%1 %2").arg(base).arg(n);
        return name;
    };
    const QDateTime now = QDateTime::currentDateTimeUtc();
    if (action == QLatin1String("new")) {
        // Ours: an empty title, opened at once in the Record monitor to be designed (the guide does not say).
        model::EffectTemplate t;
        t.effect = model::titlerEffect();
        t.editRate = project_ ? project_->settings.format.editRate : Rational(25);
        const model::BinItem made = model::effectTemplateItem(t, freeName(answer.value_or(tr("Title Template"))), now);
        doc->addItem(made);
        return editTitleTemplate(binId, made.id);
    }
    if (action == QLatin1String("rename")) {
        QString name = answer.value_or(QString());
        if (!answer) {
            bool ok = false;
            name = QInputDialog::getText(this, tr("Rename"), tr("Name:"), QLineEdit::Normal, item->name, &ok);
            if (!ok) return false;
        }
        name = name.trimmed();
        if (name.isEmpty() || name == item->name) return false;
        return doc->setField(itemId, QStringLiteral("Name"), name);
    }
    if (action == QLatin1String("duplicate")) {
        // Ours: "<name> Copy", as the Dashboard's Save As names its copy.
        model::BinItem copy = model::effectTemplateItem(*model::effectTemplateOf(*item), freeName(tr("%1 Copy").arg(item->name)), now);
        doc->addItem(copy);
        return true;
    }
    if (action == QLatin1String("delete")) {
        // Ours: asked first, as nothing undoes it in User Templates.
        if (!answer) {
            const auto reply = QMessageBox::question(this, tr("Delete"), tr("Delete the template \"%1\"?").arg(item->name));
            if (reply != QMessageBox::Yes) return false;
        } else if (*answer != QLatin1String("yes")) {
            return false;
        }
        doc->removeItems({itemId});
        return true;
    }
    return false;
}

} // namespace lumenis::ui
