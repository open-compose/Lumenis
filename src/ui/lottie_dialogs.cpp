// The Lottie effect's windows (lottie_dialogs.h): the Select Lottie Animation window, its thumbnails drawn by ThorVG
// (lumenis/media/lottie.h) as the folder is read, and the Lottie Editor, which changes the animation's JSON text layers
// (media::withLottieText) and previews each change.
#include "lumenis/ui/lottie_dialogs.h"

#include "lumenis/core/timecode.h"
#include "lumenis/ui/tool_windows.h"

#include <QAbstractItemView>
#include <QDir>
#include <QDoubleSpinBox>
#include <QHeaderView>
#include <QPainter>
#include <QSaveFile>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace lumenis::ui {

namespace {

constexpr int kThumbnailSize = 160; // the Size slider's first value (ours)

} // namespace

QString LottieBrowser::describe(const media::LottieInfo& info) {
    return tr("%1s · %2 fr · %3 fps")
        .arg(info.duration, 0, 'f', 2)
        .arg(std::lround(info.frames))
        .arg(QString::number(info.frameRate, 'g', 4));
}

LottieBrowser::LottieBrowser(const QString& folder, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("selectLottieAnimation"));
    setWindowTitle(tr("Select Lottie Animation"));
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("lottieSearch"));
    search_->setPlaceholderText(tr("Filter Lottie files"));
    search_->setClearButtonEnabled(true);
    path_ = new QLineEdit(this);
    path_->setObjectName(QStringLiteral("lottiePath"));
    auto* browse = new QPushButton(tr("Browse"), this);
    browse->setObjectName(QStringLiteral("lottieBrowse"));
    auto* top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Search"), this));
    top->addWidget(search_, 1);
    top->addWidget(new QLabel(tr("Path"), this));
    top->addWidget(path_, 2);
    top->addWidget(browse);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("lottieList"));
    list_->setViewMode(QListView::IconMode);
    list_->setResizeMode(QListView::Adjust);
    list_->setMovement(QListView::Static);
    list_->setWordWrap(true);
    list_->setMouseTracking(true);
    list_->viewport()->installEventFilter(this);
    status_ = new QLabel(this);
    status_->setObjectName(QStringLiteral("lottieStatus"));
    size_ = new QSlider(Qt::Horizontal, this);
    size_->setObjectName(QStringLiteral("lottieSize"));
    size_->setAccessibleName(tr("Thumbnail size")); // screen readers (10.3)
    size_->setRange(80, 240);
    size_->setValue(kThumbnailSize);
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(status_, 1);
    bottom->addWidget(new QLabel(tr("Size"), this));
    bottom->addWidget(size_);

    scrubButton_ = new QPushButton(tr("Scrub"), this);
    scrubButton_->setObjectName(QStringLiteral("lottieScrub"));
    scrubButton_->setCheckable(true);
    play_ = new QPushButton(tr("Play"), this);
    play_->setObjectName(QStringLiteral("lottiePlay"));
    play_->setCheckable(true);
    auto* refreshButton = new QPushButton(tr("Refresh"), this);
    refreshButton->setObjectName(QStringLiteral("lottieRefresh"));
    load_ = new QPushButton(tr("Load"), this);
    load_->setObjectName(QStringLiteral("lottieLoad"));
    load_->setDefault(true);
    auto* cancel = new QPushButton(tr("Cancel"), this);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    for (QPushButton* b : {scrubButton_, play_, refreshButton, load_, cancel}) buttons->addWidget(b);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(list_, 1);
    layout->addLayout(bottom);
    layout->addLayout(buttons);
    resize(860, 600);

    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, [this] {
        // Play: the chosen thumbnail at its own rate, round and round.
        QListWidgetItem* item = list_->currentItem();
        if (!item) return;
        const Entry& e = entries_[item->data(Qt::UserRole).toString()];
        playFrame_ = std::fmod(playFrame_ + 1.0, std::max(e.info.frames, 1.0));
        setThumbnail(item, playFrame_);
    });
    connect(play_, &QPushButton::toggled, this, [this](bool on) {
        QListWidgetItem* item = list_->currentItem();
        if (!on || !item) {
            timer_->stop();
            return;
        }
        const Entry& e = entries_[item->data(Qt::UserRole).toString()];
        playFrame_ = 0;
        timer_->start(static_cast<int>(1000.0 / std::clamp(e.info.frameRate, 1.0, 120.0)));
    });
    connect(search_, &QLineEdit::textChanged, this, [this] { filter(); });
    connect(path_, &QLineEdit::editingFinished, this, [this] {
        if (path_->text() != folder_) setFolder(path_->text());
    });
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString chosen = QFileDialog::getExistingDirectory(this, tr("Select a Folder of Lottie Animations"), folder_);
        if (!chosen.isEmpty()) setFolder(chosen);
    });
    connect(refreshButton, &QPushButton::clicked, this, [this] { refresh(); });
    connect(size_, &QSlider::valueChanged, this, [this](int s) {
        list_->setIconSize(QSize(s, s * 9 / 16));
        list_->setGridSize(QSize(s + 24, s * 9 / 16 + 56));
    });
    connect(list_, &QListWidget::currentItemChanged, this, [this] {
        play_->setChecked(false);
        showChosen();
    });
    connect(list_, &QListWidget::itemDoubleClicked, this, &QDialog::accept);
    connect(load_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    emit size_->valueChanged(size_->value());
    setFolder(folder);
}

void LottieBrowser::setFolder(const QString& folder) {
    folder_ = folder;
    path_->setText(QDir::toNativeSeparators(folder));
    refresh();
}

void LottieBrowser::refresh() {
    const QString chosen = list_->currentItem() ? list_->currentItem()->data(Qt::UserRole).toString() : QString();
    list_->clear();
    entries_.clear();
    const QDir dir(folder_);
    for (const QFileInfo& f : dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::Name | QDir::IgnoreCase)) {
        QFile file(f.absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly)) continue;
        Entry e{f.absoluteFilePath(), file.readAll(), {}};
        const auto info = media::lottieInfo(e.json);
        if (!info) continue; // not Lottie (ours: left out)
        e.info = *info;
        entries_.insert(f.fileName(), e);
        auto* item = new QListWidgetItem(QStringLiteral("%1\n%2").arg(f.fileName(), describe(e.info)), list_);
        item->setData(Qt::UserRole, f.fileName());
        setThumbnail(item, e.info.frames / 2);
    }
    filter();
    if (!chosen.isEmpty()) selectFile(chosen);
    showChosen();
}

void LottieBrowser::setThumbnail(QListWidgetItem* item, double frame) {
    const Entry& e = entries_[item->data(Qt::UserRole).toString()];
    // Drawn at the largest thumbnail size, the animation fitted in it.
    const QSizeF fitted = e.info.size.scaled(QSizeF(240, 135), Qt::KeepAspectRatio);
    const QImage picture = media::lottieFrame(e.json, frame, fitted.toSize().expandedTo(QSize(1, 1)));
    item->setIcon(QIcon(QPixmap::fromImage(picture)));
    item->setData(Qt::UserRole + 1, picture);
}

QImage LottieBrowser::thumbnail(const QString& fileName) const {
    QListWidgetItem* item = itemOf(fileName);
    return item ? item->data(Qt::UserRole + 1).value<QImage>() : QImage();
}

QListWidgetItem* LottieBrowser::itemOf(const QString& fileName) const {
    for (int i = 0; i < list_->count(); ++i) {
        if (list_->item(i)->data(Qt::UserRole).toString() == fileName) return list_->item(i);
    }
    return nullptr;
}

void LottieBrowser::filter() {
    const QString text = search_->text().trimmed();
    for (int i = 0; i < list_->count(); ++i) {
        QListWidgetItem* item = list_->item(i);
        item->setHidden(!text.isEmpty() && !item->data(Qt::UserRole).toString().contains(text, Qt::CaseInsensitive));
    }
}

QStringList LottieBrowser::shownFiles() const {
    QStringList out;
    for (int i = 0; i < list_->count(); ++i) {
        if (!list_->item(i)->isHidden()) out << list_->item(i)->data(Qt::UserRole).toString();
    }
    return out;
}

QString LottieBrowser::selectedFile() const {
    QListWidgetItem* item = list_->currentItem();
    if (!item || item->isHidden()) return {};
    return entries_.value(item->data(Qt::UserRole).toString()).path;
}

bool LottieBrowser::selectFile(const QString& fileName) {
    QListWidgetItem* item = itemOf(fileName);
    if (!item) return false;
    list_->setCurrentItem(item);
    return true;
}

void LottieBrowser::showChosen() {
    QListWidgetItem* item = list_->currentItem();
    const bool chosen = item && !item->isHidden();
    load_->setEnabled(chosen);
    play_->setEnabled(chosen);
    if (!chosen) {
        status_->setText(entries_.isEmpty() ? tr("No Lottie animations in this folder.") : QString());
        return;
    }
    const QString name = item->data(Qt::UserRole).toString();
    status_->setText(QStringLiteral("%1 · %2").arg(name, describe(entries_[name].info)));
}

void LottieBrowser::scrub(const QString& fileName, double fraction) {
    QListWidgetItem* item = itemOf(fileName);
    if (!item) return;
    const Entry& e = entries_[fileName];
    setThumbnail(item, std::clamp(fraction, 0.0, 1.0) * std::max(e.info.frames - 1.0, 0.0));
}

bool LottieBrowser::eventFilter(QObject* watched, QEvent* event) {
    if (watched == list_->viewport() && event->type() == QEvent::MouseMove && scrubButton_->isChecked()) {
        // Scrub: the frame across the thumbnail under the pointer.
        const QPoint at = static_cast<QMouseEvent*>(event)->position().toPoint();
        if (QListWidgetItem* item = list_->itemAt(at)) {
            const QRect r = list_->visualItemRect(item);
            if (r.width() > 0) scrub(item->data(Qt::UserRole).toString(), static_cast<double>(at.x() - r.left()) / r.width());
        }
    }
    return QDialog::eventFilter(watched, event);
}

// --- the Lottie Editor -------------------------------------------------------------------------------------------------

namespace {

constexpr int kViewerWidth = 480; // the Viewer's first size (ours)
constexpr int kViewerHeight = 270;
constexpr int kLargestTextSize = 400; // the Size slider's range (ours)

// The position bar: the animation's frames, its keyframes as dots and the frame shown as a line, as pictured.
class LottieBar : public QWidget {
public:
    LottieBar(QWidget* parent, std::function<void(double)> clicked) : QWidget(parent), clicked_(std::move(clicked)) {
        setObjectName(QStringLiteral("lottieBar"));
        setMinimumHeight(18);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    void set(double frames, const QList<double>& dots, double at) {
        frames_ = frames;
        dots_ = dots;
        at_ = at;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), palette().color(QPalette::Highlight));
        const auto x = [&](double frame) { return frames_ > 0 ? 4.0 + (width() - 8.0) * frame / frames_ : 4.0; };
        p.setPen(Qt::NoPen);
        p.setBrush(palette().color(QPalette::BrightText));
        for (double d : dots_) p.drawEllipse(QPointF(x(d), height() / 2.0), 2.5, 2.5);
        p.setPen(QPen(palette().color(QPalette::BrightText), 2));
        p.drawLine(QPointF(x(at_), 0), QPointF(x(at_), height()));
    }
    void mousePressEvent(QMouseEvent* e) override { clickedAt(e->position().x()); }
    void mouseMoveEvent(QMouseEvent* e) override { clickedAt(e->position().x()); }

private:
    void clickedAt(double px) {
        if (frames_ <= 0 || width() <= 8) return;
        clicked_(std::clamp((px - 4.0) / (width() - 8.0), 0.0, 1.0) * frames_);
    }
    std::function<void(double)> clicked_;
    double frames_ = 0;
    QList<double> dots_;
    double at_ = 0;
};

} // namespace

LottieEditor::LottieEditor(const LottieEditorContext& context, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("lottieEditor"));
    setWindowTitle(tr("Lottie Editor"));
    context_ = context;
    context_.length = std::max<std::int64_t>(context_.length, 1);

    // The Viewer and what is under it.
    auto* viewerTitle = new QLabel(tr("Viewer"), this);
    viewer_ = new QLabel(this);
    viewer_->setObjectName(QStringLiteral("lottieViewer"));
    viewer_->setAlignment(Qt::AlignCenter);
    viewer_->setMinimumSize(kViewerWidth / 2, kViewerHeight / 2);
    viewer_->resize(kViewerWidth, kViewerHeight);
    viewer_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    viewer_->setAutoFillBackground(true);
    positionLabel_ = new QLabel(this);
    positionLabel_->setObjectName(QStringLiteral("lottiePosition"));
    durationLabel_ = new QLabel(this);
    durationLabel_->setObjectName(QStringLiteral("lottieDuration"));
    durationLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    const auto button = [&](const QString& text, const QString& name) {
        auto* b = new QPushButton(text, this);
        b->setObjectName(name);
        b->setAutoDefault(false);
        return b;
    };
    auto* first = button(QStringLiteral("\u23EE"), QStringLiteral("lottieStart"));
    first->setToolTip(tr("Go to Start"));
    play_ = button(QStringLiteral("\u25B6"), QStringLiteral("lottiePlay"));
    play_->setToolTip(tr("Play"));
    play_->setCheckable(true);
    auto* last = button(QStringLiteral("\u23ED"), QStringLiteral("lottieEnd"));
    last->setToolTip(tr("Go to End"));
    auto* transport = new QHBoxLayout;
    transport->addWidget(first);
    transport->addWidget(play_);
    transport->addWidget(last);
    for (int step : {-10, -1, 1, 10}) {
        auto* b = button(step > 0 ? QStringLiteral("+%1").arg(step) : QString::number(step), QStringLiteral("lottieStep%1").arg(step));
        b->setToolTip(step > 0 ? tr("Forward %n frame(s)", nullptr, step) : tr("Back %n frame(s)", nullptr, -step));
        connect(b, &QPushButton::clicked, this, [this, step] { setPosition(position_ + step); });
        transport->addWidget(b);
    }
    auto* speedButton = button(tr("Speed"), QStringLiteral("lottieSpeed"));
    speedButton->setToolTip(tr("Back to 100%"));
    speedSlider_ = new QSlider(Qt::Horizontal, this);
    speedSlider_->setObjectName(QStringLiteral("lottieSpeedSlider"));
    speedSlider_->setRange(0, 400); // as the effect's Playback Speed (%)
    speedSlider_->setAccessibleName(tr("Speed"));
    speedBox_ = new QDoubleSpinBox(this);
    speedBox_->setObjectName(QStringLiteral("lottieSpeedBox"));
    speedBox_->setRange(0, 400);
    speedBox_->setDecimals(0);
    speedBox_->setSuffix(QStringLiteral("%"));
    speedBox_->setAccessibleName(tr("Speed"));
    fill_ = button(tr("Fill"), QStringLiteral("lottieFill"));
    fill_->setCheckable(true);
    fill_->setToolTip(tr("Fill the Viewer with the frame"));
    auto* loopLabel = new QLabel(tr("Loop"), this);
    loop_ = new QSpinBox(this);
    loop_->setObjectName(QStringLiteral("lottieLoop"));
    loop_->setRange(0, 99);
    loop_->setAccessibleName(tr("Loop"));
    loopLabel->setBuddy(loop_);
    transport->addSpacing(12);
    transport->addWidget(speedButton);
    transport->addWidget(speedSlider_, 1);
    transport->addWidget(speedBox_);
    transport->addWidget(fill_);
    transport->addWidget(loopLabel);
    transport->addWidget(loop_);
    transport->addStretch();
    bar_ = new LottieBar(this, [this](double frame) {
        // The first time the animation reaches the frame clicked.
        const double rate = context_.rate.toDouble();
        const double ratio = rate > 0 && info_.frameRate > 0 ? info_.frameRate / rate : 1.0;
        const double step = ratio * std::max(speed(), 1e-6) / 100.0;
        setPosition(static_cast<std::int64_t>(std::lround(std::max(frame - context_.startFrame, 0.0) / step)));
    });

    // Text Layers, the fonts and Size.
    auto* layersTitle = new QLabel(tr("Text Layers"), this);
    auto* selectAllButton = button(tr("Select All"), QStringLiteral("lottieSelectAll"));
    layers_ = new QTableWidget(0, 2, this);
    layers_->setObjectName(QStringLiteral("lottieTextLayers"));
    layers_->setHorizontalHeaderLabels({tr("Layer"), tr("Text")});
    layers_->horizontalHeader()->setStretchLastSection(true);
    layers_->verticalHeader()->hide();
    layers_->setSelectionBehavior(QAbstractItemView::SelectRows);
    layers_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    layers_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
    noLayers_ = new QLabel(tr("No text layers to edit"), this);
    noLayers_->setObjectName(QStringLiteral("lottieNoTextLayers"));
    noLayers_->setAlignment(Qt::AlignCenter);
    layerStack_ = new QStackedWidget(this);
    layerStack_->addWidget(layers_);
    layerStack_->addWidget(noLayers_);
    auto* searchLabel = new QLabel(tr("Search"), this);
    fontSearch_ = new QLineEdit(this);
    fontSearch_->setObjectName(QStringLiteral("lottieFontSearch"));
    fontSearch_->setPlaceholderText(tr("Search fonts"));
    fontSearch_->setClearButtonEnabled(true);
    searchLabel->setBuddy(fontSearch_);
    families_ = new QListWidget(this);
    families_->setObjectName(QStringLiteral("lottieFontFamilies"));
    families_->setAccessibleName(tr("Fonts"));
    styles_ = new QListWidget(this);
    styles_->setObjectName(QStringLiteral("lottieFontStyles"));
    styles_->setAccessibleName(tr("Font styles"));
    auto* sizeLabel = new QLabel(tr("Size"), this);
    size_ = new QSlider(Qt::Horizontal, this);
    size_->setObjectName(QStringLiteral("lottieTextSize"));
    size_->setRange(1, kLargestTextSize);
    size_->setAccessibleName(tr("Size"));
    sizeLabel->setBuddy(size_);

    auto* resetButton = button(tr("Reset"), QStringLiteral("lottieReset"));
    auto* saveAsButton = button(tr("Save As..."), QStringLiteral("lottieSaveAs"));
    auto* cancel = button(tr("Cancel"), QStringLiteral("lottieCancel"));
    auto* apply = button(tr("Apply"), QStringLiteral("lottieApply"));
    apply->setDefault(true);

    auto* left = new QVBoxLayout;
    left->addWidget(viewerTitle);
    left->addWidget(viewer_, 1);
    auto* right = new QVBoxLayout;
    auto* layersRow = new QHBoxLayout;
    layersRow->addWidget(layersTitle);
    layersRow->addStretch();
    layersRow->addWidget(selectAllButton);
    right->addLayout(layersRow);
    right->addWidget(layerStack_, 2);
    auto* searchRow = new QHBoxLayout;
    searchRow->addWidget(searchLabel);
    searchRow->addWidget(fontSearch_, 1);
    right->addLayout(searchRow);
    auto* fontRow = new QHBoxLayout;
    fontRow->addWidget(families_, 3);
    fontRow->addWidget(styles_, 2);
    right->addLayout(fontRow, 1);
    auto* sizeRow = new QHBoxLayout;
    sizeRow->addWidget(sizeLabel);
    sizeRow->addWidget(size_, 1);
    right->addLayout(sizeRow);
    auto* top = new QHBoxLayout;
    top->addLayout(left, 3);
    top->addLayout(right, 2);
    auto* labels = new QHBoxLayout;
    labels->addWidget(positionLabel_);
    labels->addStretch();
    labels->addWidget(durationLabel_);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    buttons->addWidget(resetButton);
    buttons->addWidget(saveAsButton);
    buttons->addWidget(cancel);
    buttons->addWidget(apply);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top, 1);
    layout->addLayout(labels);
    layout->addLayout(transport);
    layout->addWidget(bar_);
    layout->addLayout(buttons);

    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, [this] {
        // Plays through the effect and round again (ours: as Loop Play in a monitor).
        setPosition(position_ + 1 >= context_.length ? 0 : position_ + 1);
    });
    connect(play_, &QPushButton::toggled, this, [this](bool on) {
        if (!on) {
            timer_->stop();
            return;
        }
        const double rate = context_.rate.toDouble();
        timer_->start(static_cast<int>(std::lround(1000.0 / (rate > 0 ? rate : 30.0))));
    });
    connect(first, &QPushButton::clicked, this, [this] { setPosition(0); });
    connect(last, &QPushButton::clicked, this, [this] { setPosition(context_.length - 1); });
    connect(speedButton, &QPushButton::clicked, this, [this] { speedBox_->setValue(100); });
    connect(speedSlider_, &QSlider::valueChanged, this, [this](int v) {
        if (syncing_) return;
        speedBox_->setValue(v);
    });
    connect(speedBox_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        const QSignalBlocker block(speedSlider_);
        speedSlider_->setValue(static_cast<int>(std::lround(v)));
        updatePicture();
    });
    connect(loop_, &QSpinBox::valueChanged, this, [this] { updatePicture(); });
    connect(fill_, &QPushButton::toggled, this, [this] { updatePicture(); });
    connect(selectAllButton, &QPushButton::clicked, this, [this] { selectAll(); });
    connect(layers_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        if (syncing_ || item->column() != 1) return;
        setLayerText(item->row(), item->text());
    });
    connect(layers_, &QTableWidget::itemSelectionChanged, this, [this] { layerSelectionChanged(); });
    connect(fontSearch_, &QLineEdit::textChanged, this, [this] { fillFamilies(); });
    connect(families_, &QListWidget::currentTextChanged, this, [this](const QString& family) {
        fillStyles(family);
        if (syncing_ || family.isEmpty()) return;
        // A family chosen alone takes its regular style, else its first.
        if (QListWidgetItem* style = styles_->currentItem()) setLayerFont(style->data(Qt::UserRole).toString());
    });
    connect(styles_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* item) {
        if (syncing_ || !item) return;
        setLayerFont(item->data(Qt::UserRole).toString());
    });
    connect(size_, &QSlider::valueChanged, this, [this](int v) {
        if (!syncing_) setLayerSize(v);
    });
    connect(resetButton, &QPushButton::clicked, this, [this] { reset(); });
    connect(saveAsButton, &QPushButton::clicked, this, [this] {
        const QString path = saveAsHook_ ? saveAsHook_()
                                         : QFileDialog::getSaveFileName(this, tr("Save Lottie Animation As"),
                                                                        animation_.file.isEmpty() ? QDir::homePath() : animation_.file,
                                                                        tr("Lottie animations (*.json)"));
        if (!path.isEmpty()) saveAs(path);
    });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(apply, &QPushButton::clicked, this, &QDialog::accept);

    fonts_ = media::lottieFonts();
    original_ = context_.animation;
    load(context_);
}

void LottieEditor::load(const LottieEditorContext& context) {
    animation_ = context.animation;
    info_ = media::lottieInfo(animation_.json).value_or(media::LottieInfo{});
    keyframes_ = media::lottieKeyframeTimes(animation_.json);
    textLayers_ = media::lottieTextLayers(animation_.json);
    {
        const QSignalBlocker a(speedBox_);
        const QSignalBlocker b(speedSlider_);
        const QSignalBlocker c(loop_);
        speedBox_->setValue(context.speed);
        speedSlider_->setValue(static_cast<int>(std::lround(context.speed)));
        loop_->setValue(std::max(context.repeats, 1) - 1);
    }
    fillLayers();
    fillFamilies();
    layerSelectionChanged();
    updatePicture();
}

double LottieEditor::speed() const {
    return speedBox_->value();
}

int LottieEditor::repeats() const {
    return loop_->value() + 1;
}

void LottieEditor::setPosition(std::int64_t position) {
    position_ = std::clamp<std::int64_t>(position, 0, context_.length - 1);
    updatePicture();
}

double LottieEditor::lottieFrame() const {
    return model::lottieFrameAt(context_.startFrame, speed(), repeats(), info_.frames, info_.frameRate, context_.rate.toDouble(), position_);
}

QString LottieEditor::timecode(std::int64_t frames, const Rational& rate, bool dropFrame) const {
    const TimecodeFormat format = TimecodeFormat::forRate(rate.num() > 0 ? rate : Rational(30), dropFrame);
    return QString::fromStdString(Timecode(frames, format).toString());
}

QString LottieEditor::positionText() const {
    const double frame = lottieFrame();
    const auto lottieRate = Rational(std::max<std::int64_t>(std::lround(info_.frameRate), 1));
    return tr("TC1 %1  Frame %2  Lottie TC %3  Lottie Frame %4")
        .arg(timecode(context_.startTimecode + position_, context_.rate, context_.dropFrame))
        .arg(position_)
        .arg(timecode(static_cast<std::int64_t>(std::floor(frame)), lottieRate, false))
        .arg(static_cast<std::int64_t>(std::floor(frame)));
}

QString LottieEditor::durationText() const {
    const auto frames = static_cast<std::int64_t>(std::lround(info_.frames));
    const auto lottieRate = Rational(std::max<std::int64_t>(std::lround(info_.frameRate), 1));
    // "Lottie Duration 00:00:07:11 Frame 179 Effect Duration 00:00:03:22 Frame 94", as pictured: the last frames.
    return tr("Lottie Duration %1  Frame %2  Effect Duration %3  Frame %4")
        .arg(timecode(std::max<std::int64_t>(frames - 1, 0), lottieRate, false))
        .arg(std::max<std::int64_t>(frames - 1, 0))
        .arg(timecode(context_.length - 1, context_.rate, context_.dropFrame))
        .arg(context_.length - 1);
}

void LottieEditor::fillLayers() {
    const QSignalBlocker block(layers_);
    syncing_ = true;
    layers_->setRowCount(static_cast<int>(textLayers_.size()));
    for (int row = 0; row < textLayers_.size(); ++row) {
        const media::LottieTextLayer& l = textLayers_.at(row);
        auto* name = new QTableWidgetItem(l.name.isEmpty() ? l.id : l.name);
        name->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled);
        layers_->setItem(row, 0, name);
        auto* text = new QTableWidgetItem(l.text);
        layers_->setItem(row, 1, text);
    }
    if (!textLayers_.isEmpty() && layers_->selectedItems().isEmpty()) layers_->selectRow(0);
    syncing_ = false;
    layerStack_->setCurrentWidget(textLayers_.isEmpty() ? static_cast<QWidget*>(noLayers_) : layers_);
    families_->setEnabled(!textLayers_.isEmpty());
    styles_->setEnabled(!textLayers_.isEmpty());
    size_->setEnabled(!textLayers_.isEmpty());
    findChild<QPushButton*>(QStringLiteral("lottieSelectAll"))->setEnabled(!textLayers_.isEmpty());
}

void LottieEditor::fillFamilies() {
    const QString wanted = families_->currentItem() ? families_->currentItem()->text() : QString();
    const QSignalBlocker block(families_);
    families_->clear();
    QStringList names;
    for (const media::LottieFont& f : fonts_) {
        if (!names.isEmpty() && names.last() == f.family) continue;
        if (!fontSearch_->text().isEmpty() && !f.family.contains(fontSearch_->text(), Qt::CaseInsensitive)) continue;
        names << f.family;
    }
    families_->addItems(names);
    if (const auto found = families_->findItems(wanted, Qt::MatchExactly); !found.isEmpty()) families_->setCurrentItem(found.first());
}

void LottieEditor::fillStyles(const QString& family) {
    const QSignalBlocker block(styles_);
    styles_->clear();
    QListWidgetItem* regular = nullptr;
    for (const media::LottieFont& f : fonts_) {
        if (f.family != family) continue;
        auto* item = new QListWidgetItem(f.style, styles_);
        item->setData(Qt::UserRole, f.name);
        if (!regular && (f.style == QLatin1String("Regular") || f.style == QLatin1String("Book") || f.style == QLatin1String("Roman"))) regular = item;
    }
    if (styles_->count() > 0) styles_->setCurrentItem(regular ? regular : styles_->item(0));
}

void LottieEditor::layerSelectionChanged() {
    if (syncing_) return;
    const QModelIndexList rows = layers_->selectionModel() ? layers_->selectionModel()->selectedRows() : QModelIndexList();
    if (rows.isEmpty() || textLayers_.isEmpty()) return;
    const media::LottieTextLayer& l = textLayers_.at(rows.first().row());
    syncing_ = true;
    size_->setValue(static_cast<int>(std::lround(l.size)));
    // The layer's font in the lists, when it is one of ours.
    for (const media::LottieFont& f : fonts_) {
        if (f.name != l.font) continue;
        if (const auto found = families_->findItems(f.family, Qt::MatchExactly); !found.isEmpty()) {
            families_->setCurrentItem(found.first());
            fillStyles(f.family);
            for (int i = 0; i < styles_->count(); ++i)
                if (styles_->item(i)->data(Qt::UserRole).toString() == f.name) styles_->setCurrentRow(i);
        }
        break;
    }
    syncing_ = false;
}

void LottieEditor::setLayerText(int row, const QString& text) {
    if (row < 0 || row >= textLayers_.size()) return;
    textLayers_[row].text = text;
    if (QTableWidgetItem* item = layers_->item(row, 1); item && item->text() != text) {
        const QSignalBlocker block(layers_);
        item->setText(text);
    }
    rebuildJson();
}

void LottieEditor::setLayerFont(const QString& postscriptName) {
    if (postscriptName.isEmpty()) return;
    bool changed = false;
    for (const QModelIndex& row : layers_->selectionModel()->selectedRows()) {
        textLayers_[row.row()].font = postscriptName;
        changed = true;
    }
    if (changed) rebuildJson();
}

void LottieEditor::setLayerSize(double size) {
    bool changed = false;
    for (const QModelIndex& row : layers_->selectionModel()->selectedRows()) {
        textLayers_[row.row()].size = size;
        changed = true;
    }
    if (changed) rebuildJson();
    if (!syncing_ && size_->value() != static_cast<int>(std::lround(size))) {
        const QSignalBlocker block(size_);
        size_->setValue(static_cast<int>(std::lround(size)));
    }
}

void LottieEditor::selectAll() {
    layers_->selectAll();
}

void LottieEditor::rebuildJson() {
    animation_.json = media::withLottieText(original_.json, textLayers_);
    updatePicture();
}

void LottieEditor::reset() {
    LottieEditorContext again = context_;
    again.animation = original_;
    play_->setChecked(false);
    load(again);
}

bool LottieEditor::saveAs(const QString& path) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(animation_.json) != animation_.json.size() || !file.commit()) {
        reportFailure(this, tr("Lottie Editor: %1 could not be written.").arg(QDir::toNativeSeparators(path)));
        return false;
    }
    animation_.file = path;
    return true;
}

void LottieEditor::resizeEvent(QResizeEvent* event) {
    QDialog::resizeEvent(event);
    updatePicture();
}

void LottieEditor::updatePicture() {
    QPalette pal = viewer_->palette();
    pal.setColor(QPalette::Window, Qt::black);
    viewer_->setPalette(pal);
    const QSize area = viewer_->size().isEmpty() ? QSize(kViewerWidth, kViewerHeight) : viewer_->size();
    shown_ = QImage();
    if (!info_.size.isEmpty()) {
        // Fit (or with Fill, fill) the Viewer at the animation's own shape, drawn at that size: resolution independent.
        QSizeF size = info_.size;
        size.scale(QSizeF(area), fill_->isChecked() ? Qt::KeepAspectRatioByExpanding : Qt::KeepAspectRatio);
        const QSize drawn(std::max(1, static_cast<int>(std::lround(size.width()))), std::max(1, static_cast<int>(std::lround(size.height()))));
        const QImage frame = media::lottieFrame(animation_.json, lottieFrame(), drawn);
        if (!frame.isNull()) {
            shown_ = QImage(area, QImage::Format_ARGB32_Premultiplied);
            shown_.fill(Qt::black);
            QPainter p(&shown_);
            p.drawImage(QPointF((area.width() - drawn.width()) / 2.0, (area.height() - drawn.height()) / 2.0), frame);
        }
    }
    viewer_->setPixmap(shown_.isNull() ? QPixmap() : QPixmap::fromImage(shown_));
    static_cast<LottieBar*>(bar_)->set(info_.frames, keyframes_, lottieFrame());
    updateLabels();
}

void LottieEditor::updateLabels() {
    positionLabel_->setText(positionText());
    durationLabel_->setText(durationText());
}

} // namespace lumenis::ui
