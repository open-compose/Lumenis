// The Deck Controller (ROADMAP 16.5b; docs/spec/capture.md; Editing Guide p.94-95, p.194): Tools > New Deck Controller
// opens one of these windows, "direct ... control of an Avid-compatible tape deck at any time while you edit ... without
// opening the Capture tool". It shows the deck's timecode ("NO DECK" without one), an indicator lit green while the tape
// plays, the deck controls and the Deck menu, and takes the J-K-L keys (p.194).
#pragma once

#include "lumenis/ext/capture_deck.h"

#include <QWidget>

#include <cstdint>
#include <memory>
#include <vector>

class QComboBox;
class QLabel;
class QTimer;

namespace lumenis::ui {

class DeckController : public QWidget {
    Q_OBJECT
public:
    explicit DeckController(QWidget* parent = nullptr);
    ~DeckController() override;

    // The Deck menu: every capture provider's decks, then Check Decks; the first online deck is opened.
    void setDecks(std::vector<std::shared_ptr<ext::CaptureDeckProvider>> providers);
    bool chooseDeck(const QString& name);
    ext::DeckPlayback* deck() const { return deck_.get(); }

    // The timecode display's text: the tape's timecode, "NO DECK" or "NO TAPE" (after Eject).
    QString display() const;
    std::int64_t position() const { return position_; }
    // Play speed in frames a tick: 0 stopped, negative in reverse (J), positive forward (L); J and L again go faster.
    int speed() const { return speed_; }
    void cue(std::int64_t frame);
    void setSpeed(int speed);
    void eject();
    // One tick of play (the timer's; tests call it).
    void advance();

signals:
    void checkDecksRequested();

protected:
    void keyPressEvent(QKeyEvent* event) override;

private:
    void openDeck();
    void refresh();

    std::vector<std::pair<std::shared_ptr<ext::CaptureDeckProvider>, ext::DeckInfo>> decks_;
    std::unique_ptr<ext::DeckPlayback> deck_;
    ext::DeckTape tape_;
    bool ejected_ = false;
    std::int64_t position_ = 0;
    int speed_ = 0;
    QComboBox* deckMenu_ = nullptr;
    QLabel* timecode_ = nullptr;
    QLabel* indicator_ = nullptr;
    QTimer* timer_ = nullptr;
};

} // namespace lumenis::ui
