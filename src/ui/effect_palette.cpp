#include "lumenis/ui/effect_palette.h"

#include "lumenis/model/shown_names.h"

#include "lumenis/media/ofx_host.h"
#include "lumenis/media/plasma_wipe.h"

#include "lumenis/media/audio_fx.h"
#include "lumenis/ui/bin_dock.h"

#include <QContextMenuEvent>
#include <QDrag>
#include <QFile>
#include <QFontDialog>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMenu>
#include <QKeyEvent>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>
#include <QSplitter>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <memory>

// The Effect Palette (effect_palette.h): the built-in effect catalog read from resources/effects.json,
// the drag data that carries an effect to the Timeline (timeline.cpp takes the drop), the effect icon,
// and the palette widget. Applying an effect to a segment or transition is the Timeline's and the
// sequence model's (model::Effect in src/model/sequence.*); its parameters are effect_editor.*.

namespace lumenis::ui {

namespace {

// The category entry that lists every category's effects.
const QString kAll = QStringLiteral("All");

// Our own effect tile colours (the guide's icons are not copied).
constexpr QRgb kTile = 0xff8f5fc8;
constexpr QRgb kTileDark = 0xff4b2f72;
constexpr QRgb kRealTime = 0xff3cc85a;

// The effect list's item data for a bin's template: its bin and item ids.
constexpr int kTemplateBinRole = Qt::UserRole + 2;
constexpr int kTemplateItemRole = Qt::UserRole + 3;
// An effect's or a category's stored name; the item shows model::shownName() of it (shown_names.h, 9.8c).
constexpr int kNameRole = Qt::UserRole + 4;

// The stored name of an effect or category item: its kNameRole, else its text (templates show their own names).
QString storedName(const QListWidgetItem* item) {
    const QVariant v = item->data(kNameRole);
    return v.isValid() ? v.toString() : item->text();
}

} // namespace

// ---------------------------------------------------------------- EffectCatalog

// effects.json holds "tabs" (name and kind) and "categories", each with its "effects". An effect's
// "realTime" is true when left out.
const EffectCatalog& EffectCatalog::builtin() {
    static const EffectCatalog catalog = [] {
        EffectCatalog c;
        QFile f(QStringLiteral(":/lumenis/ui/effects.json"));
        if (!f.open(QIODevice::ReadOnly)) return c;
        const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
        for (const QJsonValue& v : root.value(QStringLiteral("tabs")).toArray()) {
            const QJsonObject o = v.toObject();
            c.tabs_ << Tab{o.value(QStringLiteral("name")).toString(), o.value(QStringLiteral("kind")).toString()};
        }
        for (const QJsonValue& v : root.value(QStringLiteral("categories")).toArray()) {
            const QJsonObject o = v.toObject();
            const QString category = o.value(QStringLiteral("name")).toString();
            c.categories_ << category;
            for (const QJsonValue& ev : o.value(QStringLiteral("effects")).toArray()) {
                const QJsonObject e = ev.toObject();
                EffectInfo info;
                info.category = category;
                info.name = e.value(QStringLiteral("name")).toString();
                info.page = e.value(QStringLiteral("page")).toInt();
                info.transition = e.value(QStringLiteral("transition")).toBool();
                info.segment = e.value(QStringLiteral("segment")).toBool();
                info.realTime = e.value(QStringLiteral("realTime")).toBool(true);
                info.correctionPreset = e.value(QStringLiteral("correction")).toObject();
                for (const QJsonValue& p : e.value(QStringLiteral("parameters")).toArray()) {
                    info.parameters << p.toString();
                }
                c.effects_ << info;
            }
        }
        // PlasmaWipe effects (FX Guide p.442-455, p.478): ours and the PlasmaWipes folders', each folder's category after
        // the PlasmaWipe categories already listed. Frame effects are segment effects only (p.452-453).
        qsizetype at = 0;
        for (qsizetype i = 0; i < c.categories_.size(); ++i) {
            if (c.categories_.at(i).startsWith(QLatin1String("PlasmaWipe "))) at = i + 1;
        }
        for (const media::PlasmaWipe& w : media::plasmaWipes()) {
            if (!c.categories_.contains(w.category)) c.categories_.insert(at++, w.category);
            EffectInfo info;
            info.category = w.category;
            info.name = w.name;
            info.page = 478;
            info.transition = !w.frame;
            info.segment = true;
            info.realTime = true;
            info.parameters = {QStringLiteral("Acceleration"), QStringLiteral("Border"), QStringLiteral("Foreground"), QStringLiteral("Grid")};
            c.effects_ << info;
        }
        // OFX plug-in effects (FX Guide p.157; media/ofx_host.h), registered at start-up before the catalog is first read:
        // each in its vendor's category, after ours. Filter, Generator and General plug-ins apply to segments, Transition
        // ones to transitions. They are not real time (ours: a plug-in renders on the processor).
        for (const media::OfxPluginInfo& p : media::ofxPlugins()) {
            if (!p.usable()) continue;
            const QString category = p.category();
            if (!c.categories_.contains(category)) c.categories_ << category;
            EffectInfo info;
            info.category = category;
            info.name = p.label;
            info.page = 157;
            info.transition = p.transition();
            info.segment = p.segment();
            info.realTime = false;
            info.ofxPlugin = p.id;
            // Its parameters, the Effect Editor's controls (6.11b1).
            if (!media::ofxEditorParameters(p).isEmpty()) info.parameters = {media::ofxParameterCategory(p)};
            // Two plug-ins of one name in a category: the second is named by its identifier too.
            if (c.find(category, info.name)) info.name = QStringLiteral("%1 (%2)").arg(p.label, p.id);
            c.effects_ << info;
        }
        return c;
    }();
    return catalog;
}

QStringList EffectCatalog::categories() const {
    return categories_;
}

QList<EffectInfo> EffectCatalog::effectsIn(const QString& category) const {
    QList<EffectInfo> out;
    for (const EffectInfo& e : effects_) {
        if (e.category == category) out << e;
    }
    return out;
}

const EffectInfo* EffectCatalog::find(const QString& category, const QString& name) const {
    for (const EffectInfo& e : effects_) {
        if (e.category == category && e.name == name) return &e;
    }
    return nullptr;
}

// The Audio Track tab's effects (p.791-792): media::audioEffects() as palette entries, by category.
QList<EffectInfo> audioTrackEffects() {
    QList<EffectInfo> out;
    for (const media::AudioEffectInfo& a : media::audioEffects()) {
        EffectInfo e;
        e.category = a.category;
        e.name = a.name;
        e.audioEffect = a.id;
        out << e;
    }
    return out;
}

QMimeData* effectMime(const EffectInfo& effect) {
    auto* mime = new QMimeData;
    QJsonObject o{{QStringLiteral("category"), effect.category}, {QStringLiteral("name"), effect.name}};
    if (!effect.audioEffect.isEmpty()) o.insert(QStringLiteral("audioEffect"), effect.audioEffect);
    mime->setData(QString::fromLatin1(kEffectMimeType), QJsonDocument(o).toJson(QJsonDocument::Compact));
    mime->setText(model::shownName(effect.name));
    return mime;
}

std::optional<EffectInfo> effectFromMime(const QMimeData* mime) {
    if (!mime || !mime->hasFormat(QString::fromLatin1(kEffectMimeType))) return std::nullopt;
    const QJsonObject o = QJsonDocument::fromJson(mime->data(QString::fromLatin1(kEffectMimeType))).object();
    if (const QString id = o.value(QStringLiteral("audioEffect")).toString(); !id.isEmpty()) {
        for (const EffectInfo& a : audioTrackEffects()) {
            if (a.audioEffect == id) return a;
        }
        return std::nullopt;
    }
    const EffectInfo* e = EffectCatalog::builtin().find(o.value(QStringLiteral("category")).toString(),
                                                        o.value(QStringLiteral("name")).toString());
    if (!e) return std::nullopt;
    return *e;
}

// A 26x18 pixmap: the optional green dot on the left, then a purple tile.
QIcon effectIcon(bool transition, bool realTimeDot, bool plugin) {
    QPixmap pm(26, 18);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    if (realTimeDot) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(kRealTime));
        p.drawEllipse(QRectF(1, 7, 4, 4));
    }
    const QRectF tile(8, 2, 17, 14);
    p.setPen(QPen(QColor(kTileDark), 1));
    p.setBrush(QColor(kTile));
    p.drawRoundedRect(tile, 2, 2);
    p.setBrush(QColor(kTileDark));
    if (transition) {
        // Two pictures meeting: a diagonal split.
        p.drawPolygon(QPolygonF{tile.topRight(), tile.bottomRight(), tile.bottomLeft() + QPointF(5, 0)});
    } else {
        // A picture within the frame.
        p.drawRect(tile.adjusted(4, 3, -4, -3));
    }
    if (plugin) {
        // A plug at the tile's top right: a body and two prongs.
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(kRealTime).lighter(130));
        p.drawRect(QRectF(18, 6, 5, 5));
        p.drawRect(QRectF(19, 3, 1, 3));
        p.drawRect(QRectF(21, 3, 1, 3));
    }
    return QIcon(pm);
}

// ---------------------------------------------------------------- EffectList

void EffectList::keyPressEvent(QKeyEvent* event) {
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && currentItem()) {
        emit enterPressed(currentItem());
        return;
    }
    QListWidget::keyPressEvent(event);
}

// Each item's text is the effect's name and its Qt::UserRole its category, which find the effect.
void EffectList::startDrag(Qt::DropActions) {
    QListWidgetItem* item = currentItem();
    if (!item) return;
    // A bin's effect template: the item itself, as a bin drags it.
    if (const QString bin = item->data(kTemplateBinRole).toString(); !bin.isEmpty()) {
        auto* mime = new QMimeData;
        mime->setData(binItemsMime(), (bin + QLatin1Char('\n') + item->data(kTemplateItemRole).toString()).toUtf8());
        mime->setText(item->text());
        auto* drag = new QDrag(this);
        drag->setMimeData(mime);
        drag->setPixmap(item->icon().pixmap(26, 18));
        drag->exec(Qt::CopyAction);
        return;
    }
    const EffectInfo* e = EffectCatalog::builtin().find(item->data(Qt::UserRole).toString(), storedName(item));
    if (!e) return;
    auto* drag = new QDrag(this);
    drag->setMimeData(effectMime(*e));
    drag->setPixmap(item->icon().pixmap(26, 18));
    drag->exec(Qt::CopyAction);
}

// ---------------------------------------------------------------- EffectPalette

// The tab bar, Quick Find, then the categories and effects side by side in a splitter.
EffectPalette::EffectPalette(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("effectPalette"));
    tabs_ = new QTabBar(this);
    tabs_->setObjectName(QStringLiteral("effectTabs"));
    tabs_->setDrawBase(false);
    for (const EffectCatalog::Tab& t : EffectCatalog::builtin().tabs()) tabs_->addTab(model::shownName(t.name)); // shown in the language installed
    find_ = new QLineEdit(this);
    find_->setObjectName(QStringLiteral("effectQuickFind"));
    find_->setPlaceholderText(tr("Quick Find"));
    find_->setClearButtonEnabled(true);
    find_->setMaximumWidth(190);

    categories_ = new QListWidget(this);
    categories_->setObjectName(QStringLiteral("effectCategories"));
    categories_->setAccessibleName(tr("Effect categories")); // screen readers (10.3)
    effects_ = new EffectList(this);
    effects_->setObjectName(QStringLiteral("effectList"));
    effects_->setAccessibleName(tr("Effects")); // screen readers (10.3)
    effects_->setDragEnabled(true);
    effects_->setDragDropMode(QAbstractItemView::DragOnly);
    effects_->setIconSize(QSize(26, 18));
    // The open bins with templates, below the categories (p.38).
    bins_ = new QListWidget(this);
    bins_->setObjectName(QStringLiteral("effectTemplateBins"));
    bins_->setToolTip(tr("Open bins with effect templates"));
    bins_->setVisible(false);
    auto* left = new QSplitter(Qt::Vertical, this);
    left->addWidget(categories_);
    left->addWidget(bins_);
    left->setChildrenCollapsible(false);
    left->setSizes({300, 90});
    auto* split = new QSplitter(Qt::Horizontal, this);
    split->addWidget(left);
    split->addWidget(effects_);
    split->setChildrenCollapsible(false);
    split->setSizes({200, 240});

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);
    layout->addWidget(tabs_);
    auto* findRow = new QHBoxLayout;
    findRow->addWidget(find_);
    findRow->addStretch(1);
    // The Title Templates tab's List View and Frame View (2026.12 FX Guide p.321).
    listButton_ = new QToolButton(this);
    listButton_->setObjectName(QStringLiteral("titleTemplatesListView"));
    listButton_->setText(tr("List"));
    listButton_->setToolTip(tr("List View"));
    listButton_->setCheckable(true);
    listButton_->setChecked(true);
    frameButton_ = new QToolButton(this);
    frameButton_->setObjectName(QStringLiteral("titleTemplatesFrameView"));
    frameButton_->setText(tr("Frame"));
    frameButton_->setToolTip(tr("Frame View"));
    frameButton_->setCheckable(true);
    connect(listButton_, &QToolButton::clicked, this, [this] { setTitleTemplateFrameView(false); });
    connect(frameButton_, &QToolButton::clicked, this, [this] { setTitleTemplateFrameView(true); });
    findRow->addWidget(listButton_);
    findRow->addWidget(frameButton_);
    listButton_->hide();
    frameButton_->hide();
    layout->addLayout(findRow);
    layout->addWidget(split, 1);

    connect(tabs_, &QTabBar::currentChanged, this, [this] { fillCategories(); });
    connect(categories_, &QListWidget::currentRowChanged, this, [this] {
        bins_->setCurrentRow(-1);
        fillEffects();
    });
    // Clicking the category already current leaves a bin's templates too.
    connect(categories_, &QListWidget::itemClicked, this, [this] {
        if (bins_->currentRow() < 0) return;
        bins_->setCurrentRow(-1);
        fillEffects();
    });
    connect(bins_, &QListWidget::currentRowChanged, this, [this] { fillEffects(); });
    connect(find_, &QLineEdit::textChanged, this, [this] { fillEffects(); });
    const auto activate = [this](QListWidgetItem* item) {
        if (const auto t = templateAt(effects_->row(item))) {
            emit templateActivated(t->first, t->second);
        } else if (const auto e = effectAt(effects_->row(item))) {
            emit effectActivated(*e);
        }
    };
    connect(effects_, &QListWidget::itemDoubleClicked, this, activate);
    connect(effects_, &EffectList::enterPressed, this, activate);
    fillCategories();
}

bool EffectPalette::tabShows(const EffectInfo& effect) const {
    const QList<EffectCatalog::Tab>& tabs = EffectCatalog::builtin().tabs();
    const int i = tabs_->currentIndex();
    if (i < 0 || i >= tabs.size()) return false;
    const QString& kind = tabs.at(i).kind;
    // Filters lists every video effect, as in the picture on p.37 (where
    // Illusion FX shows its transitions too); Transitions only those that
    // apply to transitions; Audio Track the audio track effects (p.792).
    // Audio Clip effects come later.
    if (kind == QLatin1String("audioTrack")) return !effect.audioEffect.isEmpty();
    if (!effect.audioEffect.isEmpty()) return false;
    if (kind == QLatin1String("video")) return true;
    if (kind == QLatin1String("transitions")) return effect.transition;
    return false;
}

// The current tab's effects: the catalog's, or the audio track effects.
QList<EffectInfo> EffectPalette::tabEffects() const {
    const QList<EffectCatalog::Tab>& tabs = EffectCatalog::builtin().tabs();
    const int i = tabs_->currentIndex();
    if (i >= 0 && i < tabs.size() && tabs.at(i).kind == QLatin1String("audioTrack")) return audioTrackEffects();
    return EffectCatalog::builtin().all();
}

void EffectPalette::fillCategories() {
    const bool titles = showsTitleTemplates();
    listButton_->setVisible(titles);
    frameButton_->setVisible(titles);
    if (titles) {
        bins_->setVisible(false);
        fillTitleCategories();
        return;
    }
    bins_->setVisible(!templateBins_.isEmpty());
    effects_->setViewMode(QListView::ListMode);
    effects_->setIconSize(QSize(26, 18));
    const QString was = category();
    categories_->blockSignals(true);
    categories_->clear();
    categories_->addItem(kAll);
    QStringList names = EffectCatalog::builtin().categories();
    for (const EffectInfo& e : tabEffects()) {
        if (!names.contains(e.category)) names << e.category;
    }
    const QList<EffectInfo> effects = tabEffects();
    for (const QString& c : names) {
        bool shown = tabs_->currentIndex() == 0; // Filters lists every category (p.37)
        for (const EffectInfo& e : effects) shown = shown || (e.category == c && tabShows(e));
        if (!shown) continue;
        auto* item = new QListWidgetItem(model::shownName(c), categories_);
        item->setData(kNameRole, c);
    }
    QListWidgetItem* again = categories_->item(0);
    for (int i = 0; i < categories_->count(); ++i) {
        if (storedName(categories_->item(i)) == was) again = categories_->item(i);
    }
    categories_->setCurrentItem(again);
    categories_->blockSignals(false);
    fillEffects();
}

// Effects that apply only to transitions get the transition icon. In "All" the tooltip names the
// category too.
void EffectPalette::fillEffects() {
    if (showsTitleTemplates()) {
        fillTitleTemplates();
        return;
    }
    effects_->clear();
    // A bin's templates (p.38), by the effect icon and the template's name.
    if (const QString binId = templateBin(); !binId.isEmpty()) {
        for (const TemplateBin& bin : templateBins_) {
            if (bin.binId != binId) continue;
            const QString text = find_->text().trimmed();
            for (const TemplateBin::Entry& e : bin.templates) {
                if (!text.isEmpty() && !e.name.contains(text, Qt::CaseInsensitive)) continue;
                auto* item = new QListWidgetItem(effectIcon(e.transition, false), e.name, effects_);
                item->setData(kTemplateBinRole, bin.binId);
                item->setData(kTemplateItemRole, e.itemId);
                item->setToolTip(bin.name + QStringLiteral(": ") + e.name);
            }
        }
        return;
    }
    const QString cat = category();
    const QString text = find_->text().trimmed();
    QList<EffectInfo> list;
    for (const EffectInfo& e : tabEffects()) {
        if (!tabShows(e)) continue;
        if (cat != kAll && e.category != cat) continue;
        if (!text.isEmpty() && !e.name.contains(text, Qt::CaseInsensitive) &&
            !model::shownName(e.name).contains(text, Qt::CaseInsensitive))
            continue;
        list << e;
    }
    for (const EffectInfo& e : list) {
        const QString shown = model::shownName(e.name);
        auto* item = new QListWidgetItem(effectIcon(e.transition && !e.segment, e.realTime, !e.ofxPlugin.isEmpty()), shown, effects_);
        item->setData(Qt::UserRole, e.category);
        item->setData(Qt::UserRole + 1, e.audioEffect);
        item->setData(kNameRole, e.name);
        item->setToolTip(cat == kAll ? model::shownName(e.category) + QStringLiteral(": ") + shown : shown);
    }
}

void EffectPalette::setTab(int index) {
    tabs_->setCurrentIndex(index);
}

void EffectPalette::setCategory(const QString& name) {
    for (int i = 0; i < categories_->count(); ++i) {
        if (storedName(categories_->item(i)) == name) {
            categories_->setCurrentItem(categories_->item(i));
            return;
        }
    }
}

QString EffectPalette::category() const {
    return categories_->currentItem() ? storedName(categories_->currentItem()) : kAll;
}

void EffectPalette::setQuickFind(const QString& text) {
    find_->setText(text);
}

QStringList EffectPalette::shownEffects() const {
    QStringList out;
    for (int i = 0; i < effects_->count(); ++i) out << storedName(effects_->item(i));
    return out;
}

void EffectPalette::setTemplateBins(const QList<TemplateBin>& bins) {
    QList<TemplateBin> kept;
    for (const TemplateBin& b : bins) {
        if (!b.templates.isEmpty()) kept << b;
    }
    if (kept == templateBins_) return;
    const QString was = templateBin();
    templateBins_ = kept;
    bins_->blockSignals(true);
    bins_->clear();
    int selected = -1;
    for (const TemplateBin& b : templateBins_) {
        auto* item = new QListWidgetItem(b.name, bins_);
        item->setData(Qt::UserRole, b.binId);
        if (b.binId == was) selected = bins_->count() - 1;
    }
    bins_->setCurrentRow(selected);
    bins_->blockSignals(false);
    bins_->setVisible(!templateBins_.isEmpty() && !showsTitleTemplates());
    fillEffects();
}

void EffectPalette::setTemplateBin(const QString& binId) {
    for (int i = 0; i < bins_->count(); ++i) {
        if (bins_->item(i)->data(Qt::UserRole).toString() == binId) {
            bins_->setCurrentRow(i);
            return;
        }
    }
    bins_->setCurrentRow(-1);
}

QString EffectPalette::templateBin() const {
    const QListWidgetItem* item = bins_->currentRow() >= 0 ? bins_->currentItem() : nullptr;
    return item ? item->data(Qt::UserRole).toString() : QString();
}

std::optional<std::pair<QString, QString>> EffectPalette::templateAt(int row) const {
    const QListWidgetItem* item = effects_->item(row);
    if (!item || item->data(kTemplateBinRole).toString().isEmpty()) return std::nullopt;
    return std::pair{item->data(kTemplateBinRole).toString(), item->data(kTemplateItemRole).toString()};
}

std::optional<EffectInfo> EffectPalette::effectAt(int row) const {
    const QListWidgetItem* item = effects_->item(row);
    if (!item || !item->data(kTemplateBinRole).toString().isEmpty()) return std::nullopt;
    for (const EffectInfo& a : audioTrackEffects()) {
        if (a.audioEffect == item->data(Qt::UserRole + 1).toString() && !a.audioEffect.isEmpty()) return a;
    }
    const EffectInfo* e = EffectCatalog::builtin().find(item->data(Qt::UserRole).toString(), storedName(item));
    if (!e) return std::nullopt;
    return *e;
}

bool EffectPalette::showsTitleTemplates() const {
    const QList<EffectCatalog::Tab>& tabs = EffectCatalog::builtin().tabs();
    const int i = tabs_->currentIndex();
    return i >= 0 && i < tabs.size() && tabs.at(i).kind == QLatin1String("titleTemplates");
}

void EffectPalette::setTitleTemplates(const QList<TemplateBin>& bins) {
    // User Templates always shows; other bins only with templates in them.
    QList<TemplateBin> kept;
    for (const TemplateBin& b : bins) {
        if (b.binId == QLatin1String(kUserTitleTemplates) || !b.templates.isEmpty()) kept << b;
    }
    if (kept == titleTemplates_) return;
    titleTemplates_ = kept;
    if (showsTitleTemplates()) fillTitleCategories();
}

// "All", then each template bin by name ("User Templates" first), selected by bin id.
void EffectPalette::fillTitleCategories() {
    const QString was = categories_->currentItem() ? storedName(categories_->currentItem()) : QString();
    categories_->blockSignals(true);
    categories_->clear();
    auto* all = new QListWidgetItem(tr("All"), categories_);
    all->setData(kNameRole, kAll);
    QListWidgetItem* again = all;
    for (const TemplateBin& b : titleTemplates_) {
        auto* item = new QListWidgetItem(b.binId == QLatin1String(kUserTitleTemplates) ? tr("User Templates") : b.name, categories_);
        item->setData(kNameRole, b.binId);
        if (b.binId == was) again = item;
    }
    categories_->setCurrentItem(again);
    categories_->blockSignals(false);
    fillTitleTemplates();
}

void EffectPalette::fillTitleTemplates() {
    effects_->clear();
    const QString cat = categories_->currentItem() ? storedName(categories_->currentItem()) : QString(kAll);
    const QString text = find_->text().trimmed();
    const QSize frame(96, 54);
    effects_->setViewMode(frameView_ ? QListView::IconMode : QListView::ListMode);
    effects_->setIconSize(frameView_ ? frame : QSize(26, 18));
    effects_->setMovement(QListView::Static);
    effects_->setResizeMode(QListView::Adjust);
    for (const TemplateBin& b : titleTemplates_) {
        if (cat != kAll && cat != b.binId) continue;
        for (const TemplateBin::Entry& e : b.templates) {
            if (!text.isEmpty() && !e.name.contains(text, Qt::CaseInsensitive)) continue;
            QIcon icon = effectIcon(false, false);
            if (frameView_ && titlePicture_) {
                const QImage still = titlePicture_(b.binId, e.itemId, frame);
                if (!still.isNull()) icon = QIcon(QPixmap::fromImage(still));
            }
            auto* item = new QListWidgetItem(icon, e.name, effects_);
            item->setData(kTemplateBinRole, b.binId);
            item->setData(kTemplateItemRole, e.itemId);
            const QString where = b.binId == QLatin1String(kUserTitleTemplates) ? tr("User Templates") : b.name;
            item->setToolTip(where + QStringLiteral(": ") + e.name);
        }
    }
}

void EffectPalette::setTitleTemplateFrameView(bool frame) {
    frameView_ = frame;
    listButton_->setChecked(!frame);
    frameButton_->setChecked(frame);
    if (showsTitleTemplates()) fillTitleTemplates();
}

// "Right-click in the Title Templates tab and select one of the following: New Titler+ Template, Edit Titler+ Template,
// Rename, Duplicate, Delete" (2026.12 FX Guide p.322), under our name for Titler+ (docs/spec/trademarks.md).
QMenu* EffectPalette::titleTemplateMenu(int row) {
    auto* menu = new QMenu(this);
    const auto t = templateAt(row);
    const QString cat = categories_->currentItem() ? storedName(categories_->currentItem()) : QString(kAll);
    const QString newBin = cat == kAll ? QString(kUserTitleTemplates) : cat;
    auto add = [&](const QString& text, const char* action, bool onTemplate) {
        QAction* a = menu->addAction(text);
        a->setObjectName(QStringLiteral("titleTemplate:") + QLatin1String(action));
        a->setEnabled(!onTemplate || t.has_value());
        const QString bin = onTemplate && t ? t->first : newBin;
        const QString item = onTemplate && t ? t->second : QString();
        connect(a, &QAction::triggered, this, [this, action, bin, item] { emit titleTemplateRequested(QLatin1String(action), bin, item); });
    };
    add(tr("New Title Designer Template"), "new", false);
    add(tr("Edit Title Designer Template"), "edit", true);
    add(tr("Rename"), "rename", true);
    add(tr("Duplicate"), "duplicate", true);
    add(tr("Delete"), "delete", true);
    return menu;
}

void EffectPalette::contextMenuEvent(QContextMenuEvent* event) {
    // Set Font (p.38); on the Title Templates tab, its template commands first.
    QMenu menu(this);
    if (showsTitleTemplates()) {
        const QPoint at = effects_->viewport()->mapFromGlobal(event->globalPos());
        const int row = effects_->viewport()->rect().contains(at) ? effects_->row(effects_->itemAt(at)) : -1;
        std::unique_ptr<QMenu> items(titleTemplateMenu(row));
        for (QAction* a : items->actions()) {
            a->setParent(&menu);
            menu.addAction(a);
        }
        menu.addSeparator();
    }
    menu.addAction(tr("Set Font..."), this, [this] {
        bool ok = false;
        const QFont f = QFontDialog::getFont(&ok, categories_->font(), this, tr("Set Font"));
        if (!ok) return;
        categories_->setFont(f);
        effects_->setFont(f);
    });
    menu.exec(event->globalPos());
}

} // namespace lumenis::ui
