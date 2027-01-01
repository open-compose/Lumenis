// The Capture tool (lumenis/ui/capture_tool.h; Editing Guide p.144-175). Its parts follow the guide's pictures (p.145):
// at the top the Capture/Log Mode button, the track buttons, the Record button and the message bar; the Client monitor's
// picture; the Name and Cmnt boxes, the Resolution menu, the Single/Dual Drive Mode button and Target Drive menus with the
// time remaining; then the deck controls, marks, the Deck Selection menu and the Source Tape Display button.
#include "lumenis/ui/capture_tool.h"

#include "lumenis/core/timecode.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPixmap>
#include <QPushButton>
#include <QStorageInfo>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace lumenis::ui {

namespace {
constexpr int kMaxAudio = 8; // "one video track and up to eight audio tracks" (p.224)
}

CaptureTool::CaptureTool(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    // Top: mode, tracks, Record, message bar.
    auto* top = new QHBoxLayout;
    modeButton_ = new QPushButton(tr("Capture"));
    modeButton_->setToolTip(tr("Capture/Log Mode"));
    connect(modeButton_, &QPushButton::clicked, this, [this] { setLogMode(!logMode_); });
    top->addWidget(modeButton_);
    auto* v = new QPushButton(tr("V"));
    v->setCheckable(true);
    v->setChecked(true);
    v->setToolTip(tr("Capture the video track"));
    trackButtons_ << v;
    top->addWidget(v);
    for (int a = 1; a <= kMaxAudio; ++a) {
        auto* b = new QPushButton(tr("A%1").arg(a));
        b->setCheckable(true);
        b->setChecked(a <= 2);
        b->setToolTip(tr("Capture audio channel %1").arg(a));
        trackButtons_ << b;
        top->addWidget(b);
    }
    top->addStretch();
    auto* videoInput = new QPushButton(tr("Video Input"));
    videoInput->setToolTip(tr("Video Input Tool"));
    connect(videoInput, &QPushButton::clicked, this, &CaptureTool::videoInputToolRequested);
    top->addWidget(videoInput);
    recordButton_ = new QPushButton(tr("Record"));
    recordButton_->setToolTip(tr("Record (F4)"));
    connect(recordButton_, &QPushButton::clicked, this, &CaptureTool::record);
    top->addWidget(recordButton_);
    layout->addLayout(top);
    messageBar_ = new QLabel;
    messageBar_->setAccessibleName(tr("Message bar"));
    layout->addWidget(messageBar_);
    // The Client monitor's picture.
    picture_ = new QLabel;
    picture_->setMinimumSize(256, 144);
    picture_->setAlignment(Qt::AlignCenter);
    picture_->setAccessibleName(tr("Client monitor"));
    picture_->setStyleSheet(QStringLiteral("background: black;"));
    layout->addWidget(picture_, 1);
    // Name, comment, resolution and drives.
    auto* form = new QGridLayout;
    form->addWidget(new QLabel(tr("Name")), 0, 0);
    name_ = new QLineEdit;
    form->addWidget(name_, 0, 1, 1, 3);
    form->addWidget(new QLabel(tr("Cmnt")), 1, 0);
    comment_ = new QLineEdit;
    form->addWidget(comment_, 1, 1, 1, 3);
    form->addWidget(new QLabel(tr("Res")), 2, 0);
    resolution_ = new QComboBox;
    form->addWidget(resolution_, 2, 1);
    driveMode_ = new QPushButton(tr("Dual"));
    driveMode_->setCheckable(true);
    driveMode_->setChecked(true);
    driveMode_->setToolTip(tr("Single/Dual Drive Mode"));
    form->addWidget(driveMode_, 2, 2);
    videoDrive_ = new QComboBox;
    videoDrive_->setToolTip(tr("Video target drive"));
    audioDrive_ = new QComboBox;
    audioDrive_->setToolTip(tr("Audio target drive"));
    auto* drives = new QHBoxLayout;
    drives->addWidget(videoDrive_);
    drives->addWidget(audioDrive_);
    form->addLayout(drives, 3, 1, 1, 2);
    remaining_ = new QLabel;
    remaining_->setToolTip(tr("Time remaining on the target drives"));
    form->addWidget(remaining_, 3, 3);
    connect(driveMode_, &QPushButton::toggled, this, [this](bool dual) {
        driveMode_->setText(dual ? tr("Dual") : tr("Single"));
        audioDrive_->setVisible(dual);
    });
    auto updateRemaining = [this] {
        const QStorageInfo s(videoDrive_->currentData().toString());
        // DNx at about 145 Mb/s (Avid DNx HQ at 1080i/50): minutes of video the drive holds.
        const double minutes = s.isValid() ? static_cast<double>(s.bytesAvailable()) / (145e6 / 8.0) / 60.0 : 0.0;
        remaining_->setText(s.isValid() ? tr("%1 min").arg(static_cast<int>(minutes)) : QString());
    };
    connect(videoDrive_, &QComboBox::currentIndexChanged, this, updateRemaining);
    layout->addLayout(form);
    // Deck controls, marks, deck and tape.
    auto* transport = new QHBoxLayout;
    auto button = [&](const QString& text, const QString& tip, auto slot) {
        auto* b = new QPushButton(text);
        b->setToolTip(tip);
        connect(b, &QPushButton::clicked, this, slot);
        transport->addWidget(b);
        return b;
    };
    button(tr("|<"), tr("Rewind"), [this] { stop(); cue(tape_.first); });
    button(tr("<"), tr("Step Backward One Frame"), [this] { stop(); cue(position_ - 1); });
    button(tr("Stop"), tr("Stop"), [this] { stop(); });
    button(tr("Play"), tr("Play"), [this] { play(); });
    button(tr(">"), tr("Step Forward One Frame"), [this] { stop(); cue(position_ + 1); });
    button(tr(">|"), tr("Fast Forward"), [this] { stop(); cue(std::max(tape_.end - 1, tape_.first)); });
    position_label_ = new QLabel;
    position_label_->setAccessibleName(tr("Deck timecode"));
    transport->addWidget(position_label_);
    layout->addLayout(transport);
    auto* marks = new QGridLayout;
    auto* markInButton = new QPushButton(tr("Mark IN"));
    connect(markInButton, &QPushButton::clicked, this, [this] { setMarkIn(position_); });
    marks->addWidget(markInButton, 0, 0);
    inBox_ = new QLineEdit;
    inBox_->setAccessibleName(tr("Mark IN timecode"));
    connect(inBox_, &QLineEdit::editingFinished, this, [this] { typeMarkIn(inBox_->text()); });
    marks->addWidget(inBox_, 0, 1);
    auto* goIn = new QPushButton(tr("Go to IN"));
    connect(goIn, &QPushButton::clicked, this, [this] {
        if (in_) cue(*in_);
    });
    marks->addWidget(goIn, 0, 2);
    auto* markOutButton = new QPushButton(tr("Mark OUT"));
    connect(markOutButton, &QPushButton::clicked, this, [this] { setMarkOut(position_); });
    marks->addWidget(markOutButton, 1, 0);
    outBox_ = new QLineEdit;
    outBox_->setAccessibleName(tr("Mark OUT timecode"));
    connect(outBox_, &QLineEdit::editingFinished, this, [this] { typeMarkOut(outBox_->text()); });
    marks->addWidget(outBox_, 1, 1);
    auto* clear = new QPushButton(tr("Clear IN/OUT"));
    connect(clear, &QPushButton::clicked, this, [this] {
        setMarkIn(std::nullopt);
        setMarkOut(std::nullopt);
    });
    marks->addWidget(clear, 1, 2);
    marks->addWidget(new QLabel(tr("Duration")), 2, 0);
    durationBox_ = new QLineEdit;
    durationBox_->setAccessibleName(tr("Duration"));
    connect(durationBox_, &QLineEdit::editingFinished, this, [this] { typeDuration(durationBox_->text()); });
    marks->addWidget(durationBox_, 2, 1);
    layout->addLayout(marks);
    auto* deckRow = new QHBoxLayout;
    deckMenu_ = new QComboBox;
    deckMenu_->setToolTip(tr("Deck Selection"));
    connect(deckMenu_, &QComboBox::activated, this, [this](int index) {
        if (deckMenu_->itemData(index).toString() == QLatin1String("check")) {
            emit checkDecksRequested();
            return;
        }
        openDeck();
    });
    deckRow->addWidget(deckMenu_, 1);
    tapeButton_ = new QPushButton;
    tapeButton_->setToolTip(tr("Source Tape Display"));
    connect(tapeButton_, &QPushButton::clicked, this, &CaptureTool::chooseTape);
    deckRow->addWidget(tapeButton_, 1);
    layout->addLayout(deckRow);
    playTimer_ = new QTimer(this);
    connect(playTimer_, &QTimer::timeout, this, &CaptureTool::advance);
    setLogMode(false);
    refreshTape();
}

CaptureTool::~CaptureTool() = default;

void CaptureTool::setDecks(std::vector<std::shared_ptr<ext::CaptureDeckProvider>> providers) {
    providers_ = std::move(providers);
    decks_.clear();
    const QString was = deckName();
    deckMenu_->clear();
    for (const auto& p : providers_) {
        for (const ext::DeckInfo& d : p->decks()) decks_.emplace_back(p, d);
    }
    if (decks_.empty()) deckMenu_->addItem(tr("No Deck"), QStringLiteral("none"));
    int pick = -1;
    for (std::size_t i = 0; i < decks_.size(); ++i) {
        const QString name = QString::fromStdString(decks_[i].second.name);
        deckMenu_->addItem(name, static_cast<int>(i));
        // "If a deck name appears in italics ..., the deck has lost power or has been disconnected" (p.146).
        if (!decks_[i].second.online) {
            QFont f = deckMenu_->font();
            f.setItalic(true);
            deckMenu_->setItemData(deckMenu_->count() - 1, f, Qt::FontRole);
        } else if (pick < 0 || name == was) {
            pick = deckMenu_->count() - 1;
        }
    }
    deckMenu_->insertSeparator(deckMenu_->count());
    deckMenu_->addItem(tr("Check Decks"), QStringLiteral("check"));
    deckMenu_->setCurrentIndex(std::max(pick, 0));
    openDeck();
}

bool CaptureTool::chooseDeck(const QString& name) {
    const int i = deckMenu_->findText(name);
    if (i < 0) return false;
    deckMenu_->setCurrentIndex(i);
    openDeck();
    return deck_ != nullptr;
}

QString CaptureTool::deckName() const { return deck_ ? deckMenu_->currentText() : QString(); }

void CaptureTool::openDeck() {
    stop();
    deck_.reset();
    tapeOverride_.clear();
    const QVariant chosen = deckMenu_->currentData();
    if (chosen.typeId() == QMetaType::Int) {
        const auto& [provider, info] = decks_.at(static_cast<std::size_t>(chosen.toInt()));
        std::string why;
        if (info.online) deck_ = provider->openPlayback(info.id, &why);
        setMessage(deck_ ? QString() : QString::fromStdString(why));
    } else {
        setMessage(tr("No deck: connect a deck and choose Check Decks."));
    }
    refreshTape();
}

void CaptureTool::refreshTape() {
    tape_ = deck_ ? deck_->tape() : ext::DeckTape{};
    drop_ = false;
    for (int i = 1; i < trackButtons_.size(); ++i) trackButtons_[i]->setEnabled(!deck_ || i <= std::max(tape_.channels, 0));
    trackButtons_[0]->setEnabled(!deck_ || tape_.width > 0);
    tapeButton_->setText(tapeName().isEmpty() ? tr("No Tape") : tapeName());
    position_ = tape_.first;
    in_.reset();
    out_.reset();
    cue(position_);
    refreshMarks();
}

QString CaptureTool::tapeName() const {
    if (!tapeOverride_.isEmpty()) return tapeOverride_;
    return QString::fromStdString(tape_.name);
}

void CaptureTool::setTapeName(const QString& name) {
    tapeOverride_ = name;
    tapeButton_->setText(tapeName().isEmpty() ? tr("No Tape") : tapeName());
}

// The Select Tape dialog (p.147): the project's tapes, New for another name.
void CaptureTool::chooseTape() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Select Tape"));
    auto* list = new QListWidget;
    QStringList names = knownTapes_;
    if (!tapeName().isEmpty() && !names.contains(tapeName())) names.prepend(tapeName());
    list->addItems(names);
    if (const auto found = list->findItems(tapeName(), Qt::MatchExactly); !found.isEmpty()) list->setCurrentItem(found.first());
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto* fresh = buttons->addButton(tr("New"), QDialogButtonBox::ActionRole);
    connect(fresh, &QPushButton::clicked, &dialog, [&] {
        const QString name = QInputDialog::getText(&dialog, tr("New Tape"), tr("Tape name:")).trimmed();
        if (name.isEmpty()) return;
        list->addItem(name);
        list->setCurrentRow(list->count() - 1);
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(list);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted || !list->currentItem()) return;
    setTapeName(list->currentItem()->text());
    emit tapeChosen(tapeName());
}

void CaptureTool::setResolutions(const QList<QPair<QString, QString>>& resolutions, const QString& current) {
    resolution_->clear();
    for (const auto& [value, label] : resolutions) resolution_->addItem(label, value);
    resolution_->setCurrentIndex(std::max(resolution_->findData(current), 0));
}

QString CaptureTool::resolution() const { return resolution_->currentData().toString(); }

void CaptureTool::setDrives(const QStringList& drives, const QString& video, const QString& audio, bool dual) {
    for (QComboBox* box : {videoDrive_, audioDrive_}) {
        box->clear();
        for (const QString& d : drives) box->addItem(d, d);
    }
    videoDrive_->setCurrentIndex(std::max(videoDrive_->findData(video), 0));
    audioDrive_->setCurrentIndex(std::max(audioDrive_->findData(audio), 0));
    driveMode_->setChecked(dual);
    audioDrive_->setVisible(dual);
}

QString CaptureTool::videoDrive() const { return videoDrive_->currentData().toString(); }
QString CaptureTool::audioDrive() const { return driveMode_->isChecked() ? audioDrive_->currentData().toString() : videoDrive(); }

void CaptureTool::setLogMode(bool log) {
    logMode_ = log;
    modeButton_->setText(log ? tr("Log") : tr("Capture"));
    recordButton_->setText(log ? tr("Log") : tr("Record"));
    resolution_->setEnabled(!log);
    videoDrive_->setEnabled(!log);
    audioDrive_->setEnabled(!log);
}

QString CaptureTool::timecode(std::int64_t frame) const {
    const Rational rate(tape_.rateNum, std::max(tape_.rateDen, 1));
    return QString::fromStdString(Timecode(frame, TimecodeFormat::forRate(rate, drop_)).toString());
}

void CaptureTool::showFrame(std::int64_t frame) {
    position_label_->setText(timecode(frame));
    if (!deck_) {
        picture_->clear();
        return;
    }
    std::vector<unsigned char> rgba;
    std::vector<float> sound;
    int w = 0;
    int h = 0;
    std::string why;
    if (!deck_->read(frame, rgba, w, h, sound, &why)) return;
    const QImage read(rgba.data(), w, h, w * 4, QImage::Format_RGBA8888);
    const QImage image = adjust_ ? adjust_(read) : read;
    picture_->setPixmap(QPixmap::fromImage(image.scaled(picture_->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation)));
}

void CaptureTool::cue(std::int64_t frame) {
    position_ = std::max<std::int64_t>(frame, 0);
    showFrame(position_);
}

void CaptureTool::setMarkIn(std::optional<std::int64_t> frame) {
    in_ = frame;
    if (in_ && out_ && *out_ < *in_) out_.reset();
    refreshMarks();
}

void CaptureTool::setMarkOut(std::optional<std::int64_t> frame) {
    out_ = frame;
    if (in_ && out_ && *out_ < *in_) in_.reset();
    refreshMarks();
}

namespace {
std::optional<std::int64_t> parsed(const QString& text, int num, int den, bool drop) {
    const auto tc = Timecode::parse(text.trimmed().toStdString(), TimecodeFormat::forRate(Rational(num, std::max(den, 1)), drop));
    if (!tc) return std::nullopt;
    return tc->frameCount();
}
} // namespace

bool CaptureTool::typeMarkIn(const QString& text) {
    if (text.trimmed().isEmpty()) return true;
    const auto f = parsed(text, tape_.rateNum, tape_.rateDen, drop_);
    if (f) setMarkIn(*f);
    else refreshMarks();
    return f.has_value();
}

bool CaptureTool::typeMarkOut(const QString& text) {
    if (text.trimmed().isEmpty()) return true;
    const auto f = parsed(text, tape_.rateNum, tape_.rateDen, drop_);
    if (f) setMarkOut(*f);
    else refreshMarks();
    return f.has_value();
}

// "Type a timecode for the clip's duration ... Media Composer automatically calculates the appropriate timecode for the
// corresponding mark IN, mark OUT" (p.171).
bool CaptureTool::typeDuration(const QString& text) {
    if (text.trimmed().isEmpty()) return true;
    const auto d = parsed(text, tape_.rateNum, tape_.rateDen, drop_);
    if (!d || *d <= 0) {
        refreshMarks();
        return false;
    }
    if (in_) setMarkOut(*in_ + *d - 1);
    else if (out_) setMarkIn(*out_ - *d + 1);
    else refreshMarks();
    return true;
}

void CaptureTool::refreshMarks() {
    inBox_->setText(in_ ? timecode(*in_) : QString());
    outBox_->setText(out_ ? timecode(*out_) : QString());
    durationBox_->setText(in_ && out_ ? timecode(*out_ - *in_ + 1) : QString());
}

bool CaptureTool::videoSelected() const { return trackButtons_[0]->isChecked() && trackButtons_[0]->isEnabled(); }

QList<int> CaptureTool::audioSelected() const {
    QList<int> out;
    for (int i = 1; i < trackButtons_.size(); ++i) {
        if (trackButtons_[i]->isChecked() && trackButtons_[i]->isEnabled()) out << i;
    }
    return out;
}

void CaptureTool::selectTracks(bool video, const QList<int>& audio) {
    trackButtons_[0]->setChecked(video);
    for (int i = 1; i < trackButtons_.size(); ++i) trackButtons_[i]->setChecked(audio.contains(i));
}

QString CaptureTool::clipName() const { return name_->text().trimmed(); }
QString CaptureTool::comment() const { return comment_->text().trimmed(); }
void CaptureTool::setClipName(const QString& name) { name_->setText(name); }
void CaptureTool::setComment(const QString& text) { comment_->setText(text); }

void CaptureTool::play() {
    reverse_ = false;
    if (!deck_ || capturing_) return;
    const double rate = static_cast<double>(tape_.rateNum) / std::max(tape_.rateDen, 1);
    playTimer_->start(static_cast<int>(1000.0 / std::max(rate, 1.0)));
}

void CaptureTool::stop() { playTimer_->stop(); }

bool CaptureTool::playing() const { return playTimer_->isActive(); }

void CaptureTool::advance() {
    const std::int64_t next = position_ + (reverse_ ? -1 : 1);
    if (next >= tape_.end || next < tape_.first) {
        stop();
        return;
    }
    cue(next);
}

void CaptureTool::setCapturing(bool on) {
    capturing_ = on;
    stopRequested_ = false;
    recordButton_->setStyleSheet(on ? QStringLiteral("background: #e01010; color: white;") : QString());
    if (on) stop();
}

void CaptureTool::setPictureAdjust(std::function<QImage(const QImage&)> adjust) {
    adjust_ = std::move(adjust);
    showFrame(position_);
}

QImage CaptureTool::currentFrame() const {
    if (!deck_) return {};
    std::vector<unsigned char> rgba;
    std::vector<float> sound;
    int w = 0;
    int h = 0;
    std::string why;
    if (!deck_->read(position_, rgba, w, h, sound, &why)) return {};
    return QImage(rgba.data(), w, h, w * 4, QImage::Format_RGBA8888).copy();
}

void CaptureTool::setMessage(const QString& text) { messageBar_->setText(text); }
QString CaptureTool::message() const { return messageBar_->text(); }

void CaptureTool::record() {
    if (capturing_) {
        stopRequested_ = true;
        return;
    }
    if (logMode_) emit logRequested();
    else emit captureRequested();
}

void CaptureTool::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_F4) {
        record();
        return;
    }
    if (event->key() == Qt::Key_Escape && capturing_) {
        stopRequested_ = true;
        return;
    }
    // The J-K-L keys control the deck from the Capture tool (p.194).
    if (event->key() == Qt::Key_L) {
        play();
        return;
    }
    if (event->key() == Qt::Key_K) {
        stop();
        return;
    }
    if (event->key() == Qt::Key_J) {
        play();
        reverse_ = true;
        return;
    }
    QWidget::keyPressEvent(event);
}

} // namespace lumenis::ui
