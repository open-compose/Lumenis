// Pop-up monitors (lumenis/ui/popup_monitor.h; Editing Guide p.379, p.381, p.393-395, p.400, p.495).
#include "lumenis/ui/popup_monitor.h"

#include "lumenis/core/timecode.h"
#include "lumenis/ui/button_mapping.h"

#include <QApplication>
#include <QCloseEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace lumenis::ui {

namespace {

// Pressing L or J again plays faster: 1, 2, 3, 5, 8 times (p.400), as the Composer does.
constexpr int kSpeeds[] = {1, 2, 3, 5, 8};

// The row of buttons below the picture (ours: the guide's pictures of pop-up monitors are not described; these are the
// Source monitor's first row's commands that a pop-up monitor carries out, and Gang).
const QStringList& defaultButtons() {
    static const QStringList ids{QStringLiteral("move.step_backward_one_frame"), QStringLiteral("play.play"),
                                 QStringLiteral("move.step_forward_one_frame"),  QStringLiteral("edit.mark_in"),
                                 QStringLiteral("edit.mark_out"),                QStringLiteral("edit.clear_both_marks"),
                                 QStringLiteral("other.gang")};
    return ids;
}

double rateOf(const model::LoadedClip* clip) {
    const double r = clip ? clip->item.editRate.toDouble() : 0.0;
    return r > 0 ? r : 25.0;
}

} // namespace

// --- PopUpPicture -------------------------------------------------------------------------------------------------

PopUpPicture::PopUpPicture(PopUpMonitor& monitor, QWidget* parent) : QWidget(parent), monitor_(monitor) {
    setObjectName(QStringLiteral("popUpPicture"));
    setMinimumSize(96, 54);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

QRect PopUpPicture::pictureRect() const {
    const double aspect = monitor_.aspect();
    int w = width();
    int h = static_cast<int>(std::lround(w / aspect));
    if (h > height()) {
        h = height();
        w = static_cast<int>(std::lround(h * aspect));
    }
    return {(width() - w) / 2, (height() - h) / 2, w, h};
}

void PopUpPicture::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), Qt::black);
    const QRect pic = pictureRect();
    const QImage image = monitor_.frameImage(pic.size() * devicePixelRatioF());
    if (!image.isNull()) p.drawImage(pic, image);
    // The IN and OUT marks at the frame's left and right edges, as the Composer draws them (p.405).
    const model::MonitorState& s = monitor_.state();
    if (s.isEmpty()) return;
    const QColor mark = palette().color(QPalette::BrightText);
    p.setPen(QPen(mark, 2));
    const int tooth = std::max(4, pic.height() / 24);
    auto saw = [&](int x, int dir) {
        QPolygon line;
        for (int y = pic.top(), k = 0; y <= pic.bottom(); y += tooth, ++k) line << QPoint(x + (k % 2 ? dir * tooth : 0), y);
        p.drawPolyline(line);
    };
    if (s.in() && *s.in() == s.position()) saw(pic.left() + 1, 1);
    if (s.out() && *s.out() == s.position()) saw(pic.right() - 1, -1);
}

void PopUpPicture::mousePressEvent(QMouseEvent* event) {
    emit monitor_.activated();
    QWidget::mousePressEvent(event);
}

// --- PopUpBar -----------------------------------------------------------------------------------------------------

PopUpBar::PopUpBar(PopUpMonitor& monitor, QWidget* parent) : QWidget(parent), monitor_(monitor) {
    setObjectName(QStringLiteral("popUpBar"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize PopUpBar::sizeHint() const {
    return {200, 14};
}

std::int64_t PopUpBar::frameAt(int x) const {
    const std::int64_t last = monitor_.state().lastPosition();
    if (last <= 0 || width() <= 1) return 0;
    const double f = std::clamp(static_cast<double>(x) / (width() - 1), 0.0, 1.0);
    return static_cast<std::int64_t>(std::llround(f * static_cast<double>(last)));
}

int PopUpBar::xFor(std::int64_t frame) const {
    const std::int64_t last = monitor_.state().lastPosition();
    if (last <= 0) return 0;
    return static_cast<int>(std::lround(static_cast<double>(frame) / static_cast<double>(last) * (width() - 1)));
}

void PopUpBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    // "Popup monitor timelines will also be green" with Show Source/Record colors in Composer (p.383).
    p.fillRect(rect(), monitor_.sourceColors() ? QColor(0x2f, 0x6b, 0x3a) : palette().color(QPalette::Base));
    const model::MonitorState& s = monitor_.state();
    if (s.isEmpty()) return;
    if (s.in() || s.out()) {
        const int a = xFor(s.markedStart());
        const int b = xFor(s.markedEnd());
        p.fillRect(QRect(a, 2, std::max(1, b - a + 1), height() - 4), palette().color(QPalette::Mid));
    }
    const int x = xFor(s.position());
    p.fillRect(QRect(x - 1, 0, 3, height()), palette().color(QPalette::Highlight));
}

void PopUpBar::mousePressEvent(QMouseEvent* event) {
    emit monitor_.activated();
    monitor_.stop();
    monitor_.setPosition(frameAt(static_cast<int>(event->position().x())));
}

void PopUpBar::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons() & Qt::LeftButton) monitor_.setPosition(frameAt(static_cast<int>(event->position().x())));
}

// --- PopUpMonitor -------------------------------------------------------------------------------------------------

PopUpMonitor::PopUpMonitor(Hooks hooks, QWidget* parent) : QWidget(parent, Qt::Tool), hooks_(std::move(hooks)) {
    setObjectName(QStringLiteral("popUpMonitor"));
    setAttribute(Qt::WA_DeleteOnClose);
    setFocusPolicy(Qt::StrongFocus);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 2, 2, 2);
    layout->setSpacing(2);
    // Above the picture: the Clip Name menu (p.394) and a tracking display of the clip's timecode (p.385).
    auto* top = new QHBoxLayout;
    clipName_ = new QToolButton(this);
    clipName_->setObjectName(QStringLiteral("popUpClipName"));
    clipName_->setAutoRaise(true);
    clipName_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    connect(clipName_, &QToolButton::clicked, this, [this] {
        QMenu* menu = clipNameMenu();
        menu->exec(clipName_->mapToGlobal(QPoint(0, clipName_->height())));
    });
    tracking_ = new QLabel(this);
    tracking_->setObjectName(QStringLiteral("popUpTracking"));
    gang_ = new QLabel(tr("Ganged"), this);
    gang_->setObjectName(QStringLiteral("popUpGanged"));
    gang_->setVisible(false);
    top->addWidget(clipName_, 1);
    top->addWidget(gang_);
    top->addWidget(tracking_);
    layout->addLayout(top);
    picture_ = new PopUpPicture(*this, this);
    layout->addWidget(picture_, 1);
    controls_ = new QWidget(this);
    auto* controls = new QVBoxLayout(controls_);
    controls->setContentsMargins(0, 0, 0, 0);
    controls->setSpacing(2);
    bar_ = new PopUpBar(*this, controls_);
    controls->addWidget(bar_);
    auto* row = new QHBoxLayout;
    row->setSpacing(1);
    for (const QString& id : defaultButtons()) {
        auto* b = new MappableButton(controls_);
        b->setCommand(id);
        connect(b, &MappableButton::commandClicked, this, [this](const QString& command) {
            emit activated();
            if (!perform(command)) emit commandRequested(command);
        });
        buttons_ << b;
        row->addWidget(b);
    }
    row->addStretch(1);
    controls->addLayout(row);
    layout->addWidget(controls_);
    timer_ = new QTimer(this);
    timer_->setTimerType(Qt::PreciseTimer);
    timer_->setInterval(10);
    connect(timer_, &QTimer::timeout, this, &PopUpMonitor::tick);
    resize(400, 300);
    refresh();
}

PopUpMonitor::~PopUpMonitor() {
    if (speed_ != 0 && sound_ && hooks_.stopSound) hooks_.stopSound();
}

void PopUpMonitor::load(const QString& binId, const model::BinItem& item) {
    stop();
    state_.load(binId, item);
    refresh();
}

bool PopUpMonitor::replaceItem(const model::BinItem& item) {
    if (!state_.replaceItem(item)) return false;
    refresh();
    return true;
}

MappableButton* PopUpMonitor::button(const QString& commandId) const {
    for (MappableButton* b : buttons_) {
        if (b->command() == commandId) return b;
    }
    return nullptr;
}

QImage PopUpMonitor::frameImage(QSize size) {
    const model::LoadedClip* clip = state_.current();
    if (!clip || !hooks_.picture || size.isEmpty()) {
        lastImage_ = {};
        return {};
    }
    lastImage_ = hooks_.picture(*clip, state_.position(), size);
    return lastImage_;
}

bool PopUpMonitor::handles(const QString& commandId) {
    static const QStringList ids{
        QStringLiteral("play.play"),          QStringLiteral("play.play_forward"),
        QStringLiteral("play.play_reverse"),  QStringLiteral("play.pause"),
        QStringLiteral("play.play_in_to_out"), QStringLiteral("move.step_backward_one_frame"),
        QStringLiteral("move.step_forward_one_frame"), QStringLiteral("move.step_backward_10_frames"),
        QStringLiteral("move.step_forward_10_frames"), QStringLiteral("move.go_to_start"),
        QStringLiteral("move.go_to_end"),     QStringLiteral("edit.mark_in"),
        QStringLiteral("edit.mark_out"),      QStringLiteral("edit.mark_clip"),
        QStringLiteral("edit.clear_in_mark"), QStringLiteral("edit.clear_out_mark"),
        QStringLiteral("edit.clear_both_marks"), QStringLiteral("other.gang")};
    return ids.contains(commandId);
}

bool PopUpMonitor::perform(const QString& id) {
    if (!handles(id)) return false;
    const model::LoadedClip* clip = state_.current();
    auto nextSpeed = [this](int sign) {
        if (speed_ == 0 || (speed_ > 0) != (sign > 0)) return sign;
        for (int sp : kSpeeds) {
            if (sp > std::abs(speed_)) return sign * sp;
        }
        return sign * kSpeeds[std::size(kSpeeds) - 1];
    };
    // 10 frames, or 8 in 24-frame formats (p.398).
    const bool progressive = clip && TimecodeFormat::forRate(clip->item.editRate, false).nominalFps == 24;
    const std::int64_t big = progressive ? 8 : 10;
    if (id == QLatin1String("other.gang")) {
        setGanged(!ganged_);
    } else if (id == QLatin1String("play.play")) {
        if (isPlaying()) stop();
        else play(1);
    } else if (id == QLatin1String("play.play_forward")) {
        play(nextSpeed(1));
    } else if (id == QLatin1String("play.play_reverse")) {
        play(nextSpeed(-1));
    } else if (id == QLatin1String("play.pause")) {
        stop();
    } else if (id == QLatin1String("play.play_in_to_out")) {
        if (!clip) return true;
        stop();
        setPosition(state_.markedStart());
        playTo_ = state_.markedEnd();
        play(1);
    } else if (id.startsWith(QLatin1String("move."))) {
        stop();
        std::int64_t to = state_.position();
        if (id == QLatin1String("move.step_backward_one_frame")) to -= 1;
        else if (id == QLatin1String("move.step_forward_one_frame")) to += 1;
        else if (id == QLatin1String("move.step_backward_10_frames")) to -= big;
        else if (id == QLatin1String("move.step_forward_10_frames")) to += big;
        else if (id == QLatin1String("move.go_to_start")) to = 0;
        else if (id == QLatin1String("move.go_to_end")) to = state_.lastPosition();
        setPosition(to);
    } else {
        // The marks (p.405-407).
        if (id == QLatin1String("edit.mark_in")) state_.markIn();
        else if (id == QLatin1String("edit.mark_out")) state_.markOut();
        else if (id == QLatin1String("edit.clear_in_mark")) state_.clearIn();
        else if (id == QLatin1String("edit.clear_out_mark")) state_.clearOut();
        else if (id == QLatin1String("edit.clear_both_marks")) state_.clearBoth();
        else if (id == QLatin1String("edit.mark_clip") && clip) {
            const std::int64_t at = state_.position();
            state_.setPosition(0);
            state_.markIn();
            state_.setPosition(state_.lastPosition());
            state_.markOut();
            state_.setPosition(at);
        }
        refresh();
    }
    return true;
}

void PopUpMonitor::play(int speed) {
    const model::LoadedClip* clip = state_.current();
    if (!clip || speed == 0) {
        stop();
        return;
    }
    if (speed_ == 0) playOrigin_ = state_.position();
    // At the end playing forward (or the start in reverse) play starts over from the other end, as a monitor does.
    if (speed > 0 && state_.position() >= state_.lastPosition()) state_.setPosition(0);
    if (speed < 0 && state_.position() <= 0) state_.setPosition(state_.lastPosition());
    if (sound_ && hooks_.stopSound) hooks_.stopSound();
    speed_ = speed;
    playFrom_ = state_.position();
    sound_ = hooks_.startSound && hooks_.startSound(*clip, playFrom_, speed);
    elapsed_.start();
    timer_->start();
    emit playStarted(speed);
    refresh();
}

void PopUpMonitor::stop() {
    playTo_.reset();
    if (speed_ == 0) return;
    speed_ = 0;
    timer_->stop();
    if (sound_ && hooks_.stopSound) hooks_.stopSound();
    sound_ = false;
    emit playStopped();
    // Ganged monitors are updated when the play stops (p.495).
    if (const std::int64_t moved = state_.position() - playOrigin_; moved != 0) emit this->moved(moved);
    refresh();
}

void PopUpMonitor::tick() {
    const model::LoadedClip* clip = state_.current();
    if (!clip || speed_ == 0) {
        stop();
        return;
    }
    double seconds = static_cast<double>(elapsed_.nsecsElapsed()) / 1e9;
    // At normal speed forward the sound paces the picture (A/V sync), as in the Composer.
    if (sound_ && speed_ == 1 && hooks_.soundClock) {
        if (const auto played = hooks_.soundClock()) seconds = *played;
    }
    const std::int64_t frames = static_cast<std::int64_t>(std::floor(seconds * rateOf(clip) * std::abs(speed_)));
    std::int64_t to = playFrom_ + (speed_ > 0 ? frames : -frames);
    bool end = false;
    if (playTo_ && to >= *playTo_) {
        to = *playTo_;
        end = true;
    }
    if (to >= state_.lastPosition() || to <= 0) end = true;
    state_.setPosition(to);
    refresh();
    if (end) stop();
}

void PopUpMonitor::setPosition(std::int64_t frame) {
    const std::int64_t before = state_.position();
    state_.setPosition(frame);
    refresh();
    if (speed_ == 0 && state_.position() != before) emit moved(state_.position() - before);
}

void PopUpMonitor::setGanged(bool ganged) {
    ganged_ = ganged;
    gang_->setVisible(ganged);
}

void PopUpMonitor::followGang(std::int64_t frames) {
    if (speed_ != 0) return;
    state_.step(frames);
    refresh();
}

void PopUpMonitor::setAspect(double aspect) {
    if (aspect <= 0 || std::abs(aspect - aspect_) < 1e-6) return;
    aspect_ = aspect;
    fitToImage();
    picture_->update();
}

void PopUpMonitor::setSourceColors(bool on) {
    colors_ = on;
    bar_->update();
}

void PopUpMonitor::refresh() {
    const model::LoadedClip* clip = state_.current();
    const QString name = clip ? clip->item.name : tr("(empty)");
    clipName_->setText(name);
    setWindowTitle(name);
    tracking_->setText(clip ? state_.tracking(model::TrackingFormat::Master) : QString());
    picture_->update();
    bar_->update();
}

QMenu* PopUpMonitor::clipNameMenu() {
    // The Clip Name menu (p.394-395): the loaded clips (in load order with Alt), Clear Monitor and Clear Menu.
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const bool loadOrder = QApplication::keyboardModifiers() & Qt::AltModifier;
    const QStringList names = state_.menuNames(loadOrder);
    for (int i = 0; i < names.size(); ++i) {
        connect(menu->addAction(names.at(i)), &QAction::triggered, this, [this, i, loadOrder] {
            stop();
            state_.select(i, loadOrder);
            refresh();
        });
    }
    if (!names.isEmpty()) menu->addSeparator();
    QAction* clearMonitor = menu->addAction(tr("Clear Monitor"));
    QAction* clearMenu = menu->addAction(tr("Clear Menu"));
    clearMonitor->setEnabled(!state_.isEmpty());
    clearMenu->setEnabled(state_.loadedCount() > 0);
    connect(clearMonitor, &QAction::triggered, this, [this] {
        stop();
        state_.clearMonitor();
        refresh();
    });
    connect(clearMenu, &QAction::triggered, this, [this] {
        state_.clearMenu();
        refresh();
    });
    return menu;
}

void PopUpMonitor::keyPressEvent(QKeyEvent* event) {
    // The Keyboard setting's keys (J-K-L, I, O, the arrows ...; p.400), as for the other monitors.
    const QString id = hooks_.commandForKey ? hooks_.commandForKey(QKeySequence(event->keyCombination())) : QString();
    if (!id.isEmpty()) {
        if (!perform(id)) emit commandRequested(id);
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

int PopUpMonitor::chromeHeight() const {
    return height() - picture_->height();
}

// "Popup monitors always resize to the image size" (p.381): after the user resizes the window its height follows its
// width, so the picture fills it with no letterbox or pillarbox.
void PopUpMonitor::fitToImage() {
    if (fitting_ || picture_->width() <= 0) return;
    const int want = chromeHeight() + static_cast<int>(std::lround(picture_->width() / aspect_));
    if (std::abs(height() - want) <= 1) return;
    fitting_ = true;
    resize(width(), want);
    fitting_ = false;
}

void PopUpMonitor::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    // The layout sets the picture's size after this event; fit once it has.
    QTimer::singleShot(0, this, &PopUpMonitor::fitToImage);
}

void PopUpMonitor::closeEvent(QCloseEvent* event) {
    stop();
    QWidget::closeEvent(event);
}

void PopUpMonitor::focusInEvent(QFocusEvent* event) {
    emit activated();
    QWidget::focusInEvent(event);
}

bool PopUpMonitor::event(QEvent* event) {
    if (event->type() == QEvent::WindowActivate) emit activated();
    return QWidget::event(event);
}

} // namespace lumenis::ui
