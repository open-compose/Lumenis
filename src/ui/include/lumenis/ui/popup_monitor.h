#pragma once

#include "lumenis/model/monitor.h"

#include <QImage>
#include <QPointer>
#include <QWidget>

#include <QElapsedTimer>

#include <cstdint>
#include <functional>
#include <optional>

class QLabel;
class QMenu;
class QTimer;
class QToolButton;

// Pop-up monitors (Editing Guide p.379, p.393-394, p.381, p.495): "You can load several clips into pop-up monitors to
// view and mark clips in smaller, movable windows". Each is a floating window of its own with a Clip Name menu, the
// picture, a position bar and a row of buttons (p.96-97: their buttons are user-selectable, as the Composer's are). It
// plays with sound, J-K-L shuttles (p.400) and marks IN and OUT; its Gang button keeps it in step with the Record monitor
// (p.495). "Popup monitors always resize to the image size" (p.381).
//
// The widget holds its own model::MonitorState; what it shows and plays comes through Hooks, which MainWindow fills
// (main_window_popup.cpp): the picture of a loaded clip at a frame, and the sound.
namespace lumenis::ui {

class MappableButton;
class PopUpMonitor;

// The picture: black, the frame in the project's aspect ratio, and the IN and OUT marks at the frame's edges.
class PopUpPicture : public QWidget {
    Q_OBJECT

public:
    explicit PopUpPicture(PopUpMonitor& monitor, QWidget* parent = nullptr);
    // The area the picture fills: the largest rectangle of the aspect ratio, centred.
    QRect pictureRect() const;

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    PopUpMonitor& monitor_;
};

// The position bar: the clip's length, the marked part, the position indicator; clicked or dragged to move.
class PopUpBar : public QWidget {
    Q_OBJECT

public:
    explicit PopUpBar(PopUpMonitor& monitor, QWidget* parent = nullptr);
    QSize sizeHint() const override;
    std::int64_t frameAt(int x) const;
    int xFor(std::int64_t frame) const;

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;

private:
    PopUpMonitor& monitor_;
};

class PopUpMonitor : public QWidget {
    Q_OBJECT

public:
    struct Hooks {
        // The loaded clip's picture at `frame`, `size` pixels; null when offline or past the media.
        std::function<QImage(const model::LoadedClip& clip, std::int64_t frame, QSize size)> picture;
        // Starts the clip's sound at `frame` at `speed` (1 normal, negative reverse); true when it plays, and then
        // soundClock() gives the seconds played since. stopSound() stops it.
        std::function<bool(const model::LoadedClip& clip, std::int64_t frame, int speed)> startSound;
        std::function<void()> stopSound;
        std::function<std::optional<double>()> soundClock;
        // The command a key is mapped to on the Keyboard setting ("" when none).
        std::function<QString(const QKeySequence& key)> commandForKey;
    };

    // A floating window (a tool window of `parent`).
    explicit PopUpMonitor(Hooks hooks, QWidget* parent = nullptr);
    ~PopUpMonitor() override;

    // Loads the item and shows it (p.393); the window title is its name.
    void load(const QString& binId, const model::BinItem& item);
    // A bin changed a loaded item: it is updated, marks kept. False when it is not loaded here.
    bool replaceItem(const model::BinItem& item);
    const model::MonitorState& state() const { return state_; }
    model::MonitorState& state() { return state_; }

    // The commands a pop-up monitor carries out itself: play (Play, J-K-L, Play IN to OUT), steps, Go to Start/End,
    // the marks, and Gang. False for any other command.
    bool perform(const QString& commandId);
    static bool handles(const QString& commandId);

    // Playback at `speed` (1 normal; negative reverse; J-K-L's 2, 3, 5, 8 times, p.400) until the clip's end or start,
    // or stop(). With sound at normal speed forward the sound's clock paces the picture.
    void play(int speed);
    void stop();
    bool isPlaying() const { return speed_ != 0; }
    int speed() const { return speed_; }
    // Moves the position (clamped), without play; emits moved() with the frames moved when the user moved it.
    void setPosition(std::int64_t frame);

    // Gang (p.495): a ganged pop-up monitor moves with the Record monitor, and moving it moves the Record monitor.
    void setGanged(bool ganged);
    bool isGanged() const { return ganged_; }
    // Moves the position by `frames` for a ganged monitor that moved (no moved() signal).
    void followGang(std::int64_t frames);

    // The project's picture shape (width / height), which the window keeps (p.381); 16:9 until set.
    void setAspect(double aspect);
    double aspect() const { return aspect_; }
    // Show Source/Record colors in Composer: "Popup monitor timelines will also be green" (p.383).
    void setSourceColors(bool on);
    bool sourceColors() const { return colors_; }

    // The widgets, for MainWindow and tests.
    PopUpPicture* picture() const { return picture_; }
    PopUpBar* bar() const { return bar_; }
    QToolButton* clipNameButton() const { return clipName_; }
    MappableButton* button(const QString& commandId) const;
    // The picture shown last (tests).
    QImage lastImage() const { return lastImage_; }

    // The picture's frame, through Hooks::picture.
    QImage frameImage(QSize size);

signals:
    // The user moved the position by `frames` (not while playing; once when play stops, by the frames it played).
    void moved(std::int64_t frames);
    // Play started or stopped here.
    void playStarted(int speed);
    void playStopped();
    // The window was clicked or got the keyboard: it is the active monitor.
    void activated();
    // A command it does not carry out (a mapped Splice-in ...): MainWindow decides.
    void commandRequested(const QString& commandId);

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    bool event(QEvent* event) override;

private:
    void tick();
    void refresh();
    void fitToImage();
    QMenu* clipNameMenu();
    int chromeHeight() const;

    Hooks hooks_;
    model::MonitorState state_;
    PopUpPicture* picture_ = nullptr;
    PopUpBar* bar_ = nullptr;
    QToolButton* clipName_ = nullptr;
    QLabel* tracking_ = nullptr;
    QLabel* gang_ = nullptr;
    QWidget* controls_ = nullptr;
    QList<MappableButton*> buttons_;
    QTimer* timer_ = nullptr;
    QElapsedTimer elapsed_;
    int speed_ = 0;
    bool sound_ = false;           // the sound plays and paces the picture
    std::int64_t playFrom_ = 0;    // where play (at this speed) started
    std::int64_t playOrigin_ = 0;  // where play started, for moved() at the stop
    std::optional<std::int64_t> playTo_; // Play IN to OUT's end
    bool ganged_ = false;
    bool colors_ = false;
    double aspect_ = 16.0 / 9.0;
    bool fitting_ = false;
    QImage lastImage_;
};

} // namespace lumenis::ui
