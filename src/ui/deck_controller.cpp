// The Deck Controller window (lumenis/ui/deck_controller.h; Editing Guide p.94-95, p.194).
#include "lumenis/ui/deck_controller.h"

#include "lumenis/core/timecode.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace lumenis::ui {

DeckController::DeckController(QWidget* parent) : QWidget(parent, Qt::Window) {
    setWindowTitle(tr("Deck Controller"));
    setFocusPolicy(Qt::StrongFocus);
    auto* layout = new QVBoxLayout(this);
    auto* top = new QHBoxLayout;
    timecode_ = new QLabel;
    timecode_->setAccessibleName(tr("Timecode display"));
    QFont f = timecode_->font();
    f.setPointSizeF(f.pointSizeF() * 1.5);
    timecode_->setFont(f);
    top->addWidget(timecode_, 1);
    // "Flashes green during playback ... to indicate that the system is receiving valid timecode" (p.95).
    indicator_ = new QLabel;
    indicator_->setFixedSize(12, 12);
    indicator_->setAccessibleName(tr("Timecode indicator"));
    top->addWidget(indicator_);
    layout->addLayout(top);
    auto* controls = new QHBoxLayout;
    auto button = [&](const QString& text, const QString& tip, auto slot) {
        auto* b = new QPushButton(text);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        connect(b, &QPushButton::clicked, this, slot);
        controls->addWidget(b);
    };
    button(tr("<<"), tr("Rewind"), [this] { setSpeed(-8); });
    button(tr("<"), tr("Step Backward"), [this] {
        setSpeed(0);
        cue(position_ - 1);
    });
    button(tr("Stop"), tr("Stop"), [this] { setSpeed(0); });
    button(tr("Pause"), tr("Pause"), [this] { setSpeed(0); });
    button(tr("Play"), tr("Play"), [this] { setSpeed(1); });
    button(tr(">"), tr("Step Forward"), [this] {
        setSpeed(0);
        cue(position_ + 1);
    });
    button(tr(">>"), tr("Fast Forward"), [this] { setSpeed(8); });
    button(tr("Eject"), tr("Eject"), [this] { eject(); });
    layout->addLayout(controls);
    deckMenu_ = new QComboBox;
    deckMenu_->setToolTip(tr("Deck"));
    deckMenu_->setFocusPolicy(Qt::NoFocus);
    connect(deckMenu_, &QComboBox::activated, this, [this](int index) {
        if (deckMenu_->itemData(index).toString() == QLatin1String("check")) {
            emit checkDecksRequested();
            return;
        }
        openDeck();
    });
    layout->addWidget(deckMenu_);
    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, &DeckController::advance);
    refresh();
}

DeckController::~DeckController() = default;

void DeckController::setDecks(std::vector<std::shared_ptr<ext::CaptureDeckProvider>> providers) {
    const QString was = deck_ ? deckMenu_->currentText() : QString();
    decks_.clear();
    deckMenu_->clear();
    for (const auto& p : providers) {
        for (const ext::DeckInfo& d : p->decks()) decks_.emplace_back(p, d);
    }
    int pick = -1;
    for (std::size_t i = 0; i < decks_.size(); ++i) {
        const QString name = QString::fromStdString(decks_[i].second.name);
        deckMenu_->addItem(name, static_cast<int>(i));
        if (!decks_[i].second.online) {
            QFont italic = deckMenu_->font();
            italic.setItalic(true);
            deckMenu_->setItemData(deckMenu_->count() - 1, italic, Qt::FontRole);
        } else if (pick < 0 || name == was) {
            pick = deckMenu_->count() - 1;
        }
    }
    deckMenu_->addItem(tr("Check Decks"), QStringLiteral("check"));
    deckMenu_->setCurrentIndex(std::max(pick, 0));
    openDeck();
}

bool DeckController::chooseDeck(const QString& name) {
    const int i = deckMenu_->findText(name);
    if (i < 0) return false;
    deckMenu_->setCurrentIndex(i);
    openDeck();
    return deck_ != nullptr;
}

void DeckController::openDeck() {
    setSpeed(0);
    deck_.reset();
    ejected_ = false;
    const QVariant chosen = deckMenu_->currentData();
    if (chosen.typeId() == QMetaType::Int) {
        const auto& [provider, info] = decks_.at(static_cast<std::size_t>(chosen.toInt()));
        std::string why;
        if (info.online) deck_ = provider->openPlayback(info.id, &why);
    }
    tape_ = deck_ ? deck_->tape() : ext::DeckTape{};
    position_ = tape_.first;
    refresh();
}

QString DeckController::display() const {
    if (!deck_) return tr("NO DECK");
    if (ejected_ || tape_.name.empty()) return tr("NO TAPE");
    const Rational rate(tape_.rateNum, std::max(tape_.rateDen, 1));
    return QString::fromStdString(Timecode(position_, TimecodeFormat::forRate(rate, false)).toString());
}

void DeckController::refresh() {
    timecode_->setText(display());
    indicator_->setStyleSheet(speed_ != 0 ? QStringLiteral("background: #20c020; border-radius: 6px;")
                                          : QStringLiteral("background: #404040; border-radius: 6px;"));
}

void DeckController::cue(std::int64_t frame) {
    if (!deck_ || ejected_) return;
    position_ = std::clamp<std::int64_t>(frame, tape_.first, std::max(tape_.end - 1, tape_.first));
    refresh();
}

void DeckController::setSpeed(int speed) {
    speed_ = deck_ && !ejected_ ? speed : 0;
    if (speed_ == 0) timer_->stop();
    else if (!timer_->isActive()) {
        const double fps = static_cast<double>(tape_.rateNum) / std::max(tape_.rateDen, 1);
        timer_->start(static_cast<int>(1000.0 / std::max(fps, 1.0)));
    }
    refresh();
}

void DeckController::advance() {
    if (speed_ == 0) return;
    const std::int64_t next = position_ + speed_;
    cue(next);
    // The tape's ends stop it.
    if (next <= tape_.first || next >= tape_.end - 1) setSpeed(0);
}

void DeckController::eject() {
    setSpeed(0);
    ejected_ = true;
    refresh();
}

// "You can use the J-K-L keys to control a deck ... in the same way as they do in the Source and Record monitors" (p.194):
// L plays, L again faster; J plays backward, J again faster; K stops; K with J or L steps.
void DeckController::keyPressEvent(QKeyEvent* event) {
    switch (event->key()) {
    case Qt::Key_L: setSpeed(speed_ > 0 ? std::min(speed_ * 2, 8) : 1); return;
    case Qt::Key_J: setSpeed(speed_ < 0 ? std::max(speed_ * 2, -8) : -1); return;
    case Qt::Key_K: setSpeed(0); return;
    default: QWidget::keyPressEvent(event);
    }
}

} // namespace lumenis::ui
