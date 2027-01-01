// The Capture tool (ROADMAP 16.5; docs/spec/capture.md; Editing Guide p.144-175): File > Input > Tape Capture and Bin >
// Go To Capture Mode. It controls a play deck (ext::CaptureDeckProvider), shows the tape's picture as the Client monitor
// does (p.144), and collects the marks, the clip's name and comment, the tracks, the resolution and the drives. In
// Capture mode the Record button asks MainWindow to capture (captureRequested), which reads the frames through
// media::captureClip while the tool says so; in Log mode it asks for a logged clip (logRequested).
#pragma once

#include "lumenis/ext/capture_deck.h"

#include <QPair>
#include <QStringList>
#include <QWidget>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTimer;

namespace lumenis::ui {

class CaptureTool : public QWidget {
    Q_OBJECT
public:
    explicit CaptureTool(QWidget* parent = nullptr);
    ~CaptureTool() override;

    // The Deck Selection menu (p.146): every capture provider's decks, "No Deck" without any, then Check Decks. The first
    // online deck is chosen and opened.
    void setDecks(std::vector<std::shared_ptr<ext::CaptureDeckProvider>> providers);
    bool chooseDeck(const QString& name);
    QString deckName() const;
    // The open deck; null without one.
    ext::DeckPlayback* deck() const { return deck_.get(); }
    // The tape's name as the Source Tape Display button shows it: the name chosen in the Select Tape dialog, else the
    // tape's own (p.147).
    QString tapeName() const;
    void setTapeName(const QString& name);
    // Tape names the Select Tape dialog lists (the project's tapes).
    void setKnownTapes(const QStringList& names) { knownTapes_ = names; }

    // The Resolution menu (p.150) and the Target Drive menus (p.145): values and labels.
    void setResolutions(const QList<QPair<QString, QString>>& resolutions, const QString& current);
    QString resolution() const;
    void setDrives(const QStringList& drives, const QString& video, const QString& audio, bool dual);
    QString videoDrive() const;
    QString audioDrive() const;

    // Log or Capture mode (the Capture/Log Mode button, p.146).
    bool logMode() const { return logMode_; }
    void setLogMode(bool log);

    // The deck's position, in tape timecode frames; cueing shows the frame there.
    std::int64_t position() const { return position_; }
    void cue(std::int64_t frame);
    // Marks in tape timecode frames; nullopt when not set.
    std::optional<std::int64_t> markIn() const { return in_; }
    std::optional<std::int64_t> markOut() const { return out_; }
    void setMarkIn(std::optional<std::int64_t> frame);
    void setMarkOut(std::optional<std::int64_t> frame);
    // The IN, OUT or Duration boxes take typed timecode (p.171); false for text that is not timecode.
    bool typeMarkIn(const QString& text);
    bool typeMarkOut(const QString& text);
    bool typeDuration(const QString& text);
    QString timecode(std::int64_t frame) const;
    bool dropFrame() const { return drop_; }

    // The source track buttons (p.147): V and the tape's audio channels.
    bool videoSelected() const;
    QList<int> audioSelected() const;
    void selectTracks(bool video, const QList<int>& audio);

    QString clipName() const;
    QString comment() const;
    void setClipName(const QString& name);
    void setComment(const QString& text);

    // Deck transport: play, stop, step and wind.
    void play();
    void stop();
    bool playing() const;
    bool playingBackward() const { return playing() && reverse_; }

    // While MainWindow captures: the Record button bright red, the message bar's message; stopRequested() turns true
    // when Record is clicked again or Escape pressed (capturing on the fly, p.172).
    void setCapturing(bool on);
    bool capturing() const { return capturing_; }
    bool stopRequested() const { return stopRequested_; }
    // Shows a frame read while capturing, so the picture follows the tape.
    void showFrame(std::int64_t frame);
    void setMessage(const QString& text);
    QString message() const;

    // The Record button (F4, p.171): a capture or a logged clip by the mode, or the stop of a capture running.
    void record();
    // The Client monitor shows the tape through the Video Input tool's levels (16.5c).
    void setPictureAdjust(std::function<QImage(const QImage&)> adjust);
    // The tape's picture where the deck is, as read (before the levels); null without a deck.
    QImage currentFrame() const;

signals:
    void captureRequested();
    void logRequested();
    void checkDecksRequested();
    void videoInputToolRequested();
    // The Select Tape dialog's choice (p.147).
    void tapeChosen(const QString& name);

protected:
    void keyPressEvent(QKeyEvent* event) override;

private:
    void openDeck();
    void refreshTape();
    void refreshMarks();
    void chooseTape();
    void advance();

    std::vector<std::shared_ptr<ext::CaptureDeckProvider>> providers_;
    std::vector<std::pair<std::shared_ptr<ext::CaptureDeckProvider>, ext::DeckInfo>> decks_;
    std::unique_ptr<ext::DeckPlayback> deck_;
    ext::DeckTape tape_;
    QString tapeOverride_;
    QStringList knownTapes_;
    bool logMode_ = false;
    bool capturing_ = false;
    bool stopRequested_ = false;
    bool reverse_ = false; // J: playing backward
    bool drop_ = false;
    std::int64_t position_ = 0;
    std::optional<std::int64_t> in_;
    std::optional<std::int64_t> out_;

    QPushButton* modeButton_ = nullptr;
    QPushButton* recordButton_ = nullptr;
    QList<QPushButton*> trackButtons_;
    QLabel* picture_ = nullptr;
    QLabel* messageBar_ = nullptr;
    QLineEdit* name_ = nullptr;
    QLineEdit* comment_ = nullptr;
    QComboBox* resolution_ = nullptr;
    QPushButton* driveMode_ = nullptr;
    QComboBox* videoDrive_ = nullptr;
    QComboBox* audioDrive_ = nullptr;
    QLabel* remaining_ = nullptr;
    QComboBox* deckMenu_ = nullptr;
    QPushButton* tapeButton_ = nullptr;
    QLabel* position_label_ = nullptr;
    QLineEdit* inBox_ = nullptr;
    QLineEdit* outBox_ = nullptr;
    QLineEdit* durationBox_ = nullptr;
    QTimer* playTimer_ = nullptr;
    std::function<QImage(const QImage&)> adjust_;
};

} // namespace lumenis::ui
