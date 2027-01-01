#include "lumenis/ui/composer.h"
#include "lumenis/ui/translation.h"

#include "lumenis/ui/correction_monitors.h"

#include "lumenis/core/timecode.h"
#include "lumenis/media/display_color.h"
#include "lumenis/media/fields.h"
#include "lumenis/media/target_mask.h"
#include "lumenis/model/group_clip.h"
#include "lumenis/model/motion_adapter.h"
#include "lumenis/model/titler.h"
#include "lumenis/ui/bin_dock.h"
#include "lumenis/ui/button_mapping.h"
#include "lumenis/ui/theme.h"

#include <QActionGroup>
#include <QApplication>
#include <QContextMenuEvent>
#include <QHash>
#include <QDragEnterEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QCursor>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QResizeEvent>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

// The Composer window (Phase 1.4a, guide ch.13): the Source and Record monitors side by side, each a
// "column" of information row (Clip Name menu, tracking display), picture (MonitorPicture), position
// bar (PositionBar), Trim mode counter and two rows of mappable buttons; plus the center duration
// display and the Trim buttons used by Trim mode.
//
// What a monitor holds (the loaded clips, position, marks) lives in model::MonitorState
// (src/model/monitor.*); this file only draws it and runs the transport and marking commands on it
// (Composer::perform). Everything the Composer cannot know by itself comes in through resolvers set
// by MainWindow::createPanels (main_window.cpp): bin items (ItemResolver), pictures (PictureResolver,
// backed by MediaFrames), keys (KeyResolver, the KeyboardMap), the Source Browser's commit
// (Committer) and the audio play clock (PlayClock). The Timeline (timeline.cpp) sets the edit points
// (the event and stop resolvers) and the Trim display. A MarkResolver (Mark Clip on selected
// segments) is declared, but nothing sets one yet. Commands that are not the Composer's own
// (Splice-in, Overwrite, Trim) leave through commandRequested(), which MainWindow routes to the
// Timeline or the menus. Buttons are MappableButtons (button_mapping.*), so the Command Palette can
// map other commands onto them.
namespace lumenis::ui {

namespace {

constexpr int kInfoHeight = 20;      // the information row above a monitor
constexpr int kBarHeight = 14;       // position bar
constexpr int kButtonWidth = 24;
// Ms between playback steps. Short and precise: the picture moves to where
// the sound is at each step, so a late step is a picture behind the sound
// (macOS coalesces coarse timers; ROADMAP Phase 2 gate 4).
constexpr int kTickInterval = 5;
constexpr QRgb kInfoText = 0xff4cd98c;   // tracking and clip names, green as in the pictures (p.380)
constexpr QRgb kIndicator = 0xff33c3ff;  // the blue position indicator (p.396)
constexpr QRgb kSourceBar = 0xff2f8a6c;  // Source/Record colours (p.383)
constexpr QRgb kRecordBar = 0xff2b5576;
constexpr QRgb kPlainBar = 0xff4a4a4a;
constexpr QRgb kMarkedSpan = 0x60ffffff;
constexpr QRgb kPhantomMark = 0xff3a7bd2; // phantom marks, blue (p.501)
constexpr QRgb kAudioMark = 0xff3fc55a;   // audio marks, green (the picture on p.411)
constexpr QRgb kColorFrameGreen = 0xff38d860; // Color Framing's bars and boxes, "green" (p.643)
constexpr QRgb kSplice = 0xffe6c619;     // Splice-in (yellow) and Overwrite (red)
constexpr QRgb kOverwrite = 0xffd23a32;
constexpr QRgb kMarker = 0xffd23a32;     // red Add Marker
constexpr QRgb kTrimActive = 0xffb070f0; // active trim counter, purple (p.651)
// Shuttle speeds when L or J is pressed again (p.400).
constexpr int kSpeeds[] = {1, 2, 3, 5, 8};

// The buttons below the monitors, drawn in code (our own drawings; the
// guide's pictures only fix where each one sits, p.380).
enum class Glyph {
    Blank,
    StepBack,
    StepForward,
    PrevEvent,
    NextEvent,
    Play,
    MarkIn,
    MarkOut,
    MarkClip,
    ClearBoth,
    GoToIn,
    GoToOut,
    PlayInToOut,
    AddMarker,
    SpliceIn,
    Overwrite,
    Gang,
};

struct ButtonSpec {
    const char* command; // empty: a Blank button (Command palette, p.98)
    Glyph glyph;
};

// The two rows under each monitor, slot by slot as in the picture on p.380.
// Functions are those the guide names for these shapes; unidentified slots
// are Blank (docs/spec/ui-inventory.md, section 10).
const QList<QList<ButtonSpec>>& buttonRows(MonitorId monitor) {
    static const QList<QList<ButtonSpec>> source{
        {{"", Glyph::Blank},
         {"move.step_backward_one_frame", Glyph::StepBack},
         {"move.step_forward_one_frame", Glyph::StepForward},
         {"edit.mark_in", Glyph::MarkIn},
         {"play.play", Glyph::Play},
         {"edit.mark_out", Glyph::MarkOut},
         {"edit.mark_clip", Glyph::MarkClip},
         {"more.add_marker", Glyph::AddMarker},
         {"edit.splice_in", Glyph::SpliceIn},
         {"edit.overwrite", Glyph::Overwrite}},
        {{"other.gang", Glyph::Gang},
         {"move.go_to_previous_event", Glyph::PrevEvent},
         {"move.go_to_next_event", Glyph::NextEvent},
         {"edit.go_to_in_point", Glyph::GoToIn},
         {"play.play_in_to_out", Glyph::PlayInToOut},
         {"edit.go_to_out_point", Glyph::GoToOut},
         {"edit.clear_both_marks", Glyph::ClearBoth},
         {"", Glyph::Blank},
         {"", Glyph::Blank},
         {"", Glyph::Blank}},
    };
    static const QList<QList<ButtonSpec>> record{
        {{"", Glyph::Blank},
         {"", Glyph::Blank},
         {"move.step_backward_one_frame", Glyph::StepBack},
         {"move.step_forward_one_frame", Glyph::StepForward},
         {"edit.mark_in", Glyph::MarkIn},
         {"play.play", Glyph::Play},
         {"edit.mark_out", Glyph::MarkOut},
         {"", Glyph::Blank},
         {"more.add_marker", Glyph::AddMarker},
         {"", Glyph::Blank},
         {"", Glyph::Blank}},
        {{"other.gang", Glyph::Gang},
         {"", Glyph::Blank},
         {"move.go_to_previous_event", Glyph::PrevEvent},
         {"move.go_to_next_event", Glyph::NextEvent},
         {"edit.go_to_in_point", Glyph::GoToIn},
         {"play.play_in_to_out", Glyph::PlayInToOut},
         {"edit.go_to_out_point", Glyph::GoToOut},
         {"", Glyph::Blank},
         {"", Glyph::Blank},
         {"", Glyph::Blank},
         {"", Glyph::Blank}},
    };
    return monitor == MonitorId::Source ? source : record;
}

// Commands shown but not working yet.
bool later(const QString&) {
    return false;
}

// Trim buttons: one or two arrowheads pointing back or forward.
// Our Effect Preview toolbar pictures: a magnifier with minus (Reduce, -1) or plus (Enlarge, 1), a
// keyframe triangle with a plus (Add Keyframe, 0), and a split frame (Dual Split, 2).
QIcon previewIcon(int which, const QColor& color) {
    QPixmap pm(32, 32);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(color, 2.5));
    if (which == 1 || which == -1) {
        p.drawEllipse(QPointF(13, 13), 8, 8);
        p.drawLine(QPointF(19, 19), QPointF(27, 27));
        p.drawLine(QPointF(9, 13), QPointF(17, 13));
        if (which == 1) p.drawLine(QPointF(13, 9), QPointF(13, 17));
    } else if (which == 0) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0xff, 0x8c, 0xc8));
        p.drawPolygon(QPolygonF{QPointF(4, 8), QPointF(18, 8), QPointF(11, 22)});
        p.setPen(QPen(color, 2.5));
        p.drawLine(QPointF(24, 10), QPointF(24, 24));
        p.drawLine(QPointF(17, 17), QPointF(31, 17));
    } else {
        p.drawRect(QRectF(4, 7, 24, 18));
        p.drawLine(QPointF(16, 7), QPointF(16, 25));
    }
    return QIcon(pm);
}

QIcon trimGlyph(const QString& label) {
    QPixmap pm(48, 32);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0xc8, 0xc8, 0xc8));
    const bool back = label.startsWith(QLatin1Char('<'));
    const int count = static_cast<int>(label.size());
    for (int i = 0; i < count; ++i) {
        const double x = 24 + (i - (count - 1) / 2.0) * 12;
        const double dir = back ? -1 : 1;
        p.drawPolygon(QPolygonF{QPointF(x - 6 * dir, 8), QPointF(x + 6 * dir, 16), QPointF(x - 6 * dir, 24)});
    }
    p.setPen(QPen(QColor(0xc8, 0xc8, 0xc8), 2));
    p.drawLine(QPointF(4, 28), QPointF(44, 28));
    return QIcon(pm);
}

// Draws a button glyph on a 32 x 32 pixmap shown at 16 x 16 logical pixels (device pixel ratio 2),
// so it stays sharp on high-density screens. The coordinates below are in the 32-pixel space.
QIcon glyph(Glyph g, const QColor& color) {
    constexpr int size = 32;
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    const QPen line(color, 2.6, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin);
    auto triangle = [&](qreal x, qreal y, qreal w, qreal h, bool right) {
        QPainterPath path;
        if (right) {
            path.moveTo(x, y);
            path.lineTo(x + w, y + h / 2);
            path.lineTo(x, y + h);
        } else {
            path.moveTo(x + w, y);
            path.lineTo(x, y + h / 2);
            path.lineTo(x + w, y + h);
        }
        path.closeSubpath();
        p.drawPath(path);
    };
    auto bracket = [&](qreal x, bool open) {
        p.setPen(line);
        p.setBrush(Qt::NoBrush);
        const qreal d = open ? 4 : -4;
        p.drawPolyline(QPolygonF{{x + d, 9}, {x, 9}, {x, 23}, {x + d, 23}});
        p.setPen(Qt::NoPen);
        p.setBrush(color);
    };
    auto arrow = [&](qreal x1, qreal x2) {
        p.setPen(line);
        p.drawLine(QPointF(x1, 16), QPointF(x2, 16));
        p.setPen(Qt::NoPen);
        triangle(x2 > x1 ? x2 - 1 : x2 - 4, 12, 5, 8, x2 > x1);
    };
    switch (g) {
    case Glyph::Blank: break;
    case Glyph::StepBack:
        triangle(8, 9, 10, 14, false);
        p.drawRect(QRectF(20, 9, 3, 14));
        break;
    case Glyph::StepForward:
        p.drawRect(QRectF(9, 9, 3, 14));
        triangle(14, 9, 10, 14, true);
        break;
    case Glyph::PrevEvent:
        triangle(5, 9, 10, 14, false);
        p.drawRect(QRectF(17, 9, 3, 14));
        p.drawRect(QRectF(22, 9, 3, 14));
        break;
    case Glyph::NextEvent:
        p.drawRect(QRectF(7, 9, 3, 14));
        p.drawRect(QRectF(12, 9, 3, 14));
        triangle(17, 9, 10, 14, true);
        break;
    case Glyph::Play: triangle(10, 8, 13, 16, true); break;
    // Mark IN is "]" and Mark OUT "[", Go to IN "]" with an arrow pointing at it and Go to OUT
    // the arrow then "[" (the labelled Capture tool buttons, p.117).
    case Glyph::MarkIn: bracket(19, false); break;
    case Glyph::MarkOut: bracket(13, true); break;
    case Glyph::MarkClip:
        p.setPen(QPen(color, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(7, 8, 18, 16), 2, 2);
        bracket(12, true);
        bracket(20, false);
        break;
    case Glyph::ClearBoth:
        bracket(14, false);
        bracket(18, true);
        break;
    case Glyph::GoToIn:
        bracket(12, false);
        arrow(27, 17);
        break;
    case Glyph::GoToOut:
        arrow(5, 13);
        bracket(18, true);
        break;
    case Glyph::PlayInToOut:
        p.drawRect(QRectF(6, 9, 3, 14));
        triangle(11, 9, 10, 14, true);
        p.drawRect(QRectF(23, 9, 3, 14));
        break;
    case Glyph::AddMarker: p.drawRoundedRect(QRectF(13, 9, 6, 14), 3, 3); break;
    case Glyph::SpliceIn:
    case Glyph::Overwrite:
        p.drawRect(QRectF(6, 21, 9, 3));
        p.drawRect(QRectF(17, 21, 9, 3));
        p.setPen(QPen(color, 3));
        p.drawLine(QPointF(8, 13), QPointF(20, 13));
        p.setPen(Qt::NoPen);
        triangle(19, 8, 8, 10, true);
        break;
    case Glyph::Gang:
        p.setPen(QPen(color, 2.2));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QRectF(5, 11, 11, 10));
        p.drawEllipse(QRectF(16, 11, 11, 10));
        break;
    }
    p.end();
    pm.setDevicePixelRatio(2.0);
    return QIcon(pm);
}

// The short labels before tracking values (p.386).
QString trackingPrefix(model::TrackingFormat f) {
    switch (f) {
    case model::TrackingFormat::Master: return QCoreApplication::translate("tracking", "Mas");
    case model::TrackingFormat::Duration: return QCoreApplication::translate("tracking", "Dur");
    case model::TrackingFormat::InOut: return QCoreApplication::translate("tracking", "I/O");
    case model::TrackingFormat::Absolute: return QCoreApplication::translate("tracking", "Abs");
    case model::TrackingFormat::Remain: return QCoreApplication::translate("tracking", "Rem");
    case model::TrackingFormat::ClipName:
    case model::TrackingFormat::None: return {};
    }
    return {};
}

// The edit rate of the monitor's current clip in frames per second; 25 when nothing is loaded.
double framesPerSecond(const model::MonitorState& s) {
    const model::LoadedClip* c = s.current();
    if (!c) return 25.0;
    return static_cast<double>(c->item.editRate.num()) / static_cast<double>(c->item.editRate.den());
}

// A button of the information row (Clip Name menu, tracking display): green text on near-black, a
// popup menu on click, and a width set by the layout, not by its text.
// The middle Composer button panel's built-in commands (ours, p.1159).
const QList<QStringList>& middleDefaults() {
    static const QList<QStringList> rows{
        {QStringLiteral("edit.lift"), QStringLiteral("edit.extract"), QStringLiteral("trim.trim_mode")},
        {QStringLiteral("edit.replace_edit"), QStringLiteral("edit.fit_to_fill"), QStringLiteral("edit.copy_to_clipboard")}};
    return rows;
}
QToolButton* infoBox(QWidget* parent, const QString& name) {
    auto* b = new QToolButton(parent);
    b->setObjectName(name);
    b->setPopupMode(QToolButton::InstantPopup);
    b->setToolButtonStyle(Qt::ToolButtonTextOnly);
    b->setFixedHeight(kInfoHeight);
    b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    QPalette p = b->palette();
    p.setColor(QPalette::ButtonText, QColor(kInfoText));
    p.setColor(QPalette::Button, QColor(10, 10, 10));
    b->setPalette(p);
    b->setAutoFillBackground(true);
    return b;
}

// A marker on the shown frame (p.413): "it appears as an oval ... at the bottom of the frame in the
// monitor", with its text under it (the picture on p.413). The oval stands upright, sized to the
// picture, above a band one line of text high at the picture's bottom edge.
int markerTextBand(const QFontMetrics& metrics) {
    return metrics.height() + 4;
}

QRectF markerOval(const QRect& picture, const QFontMetrics& metrics) {
    const double h = std::clamp(picture.height() / 12.0, 10.0, 28.0);
    const double w = h * 0.55;
    const double bottom = picture.bottom() - markerTextBand(metrics) - 2;
    return {picture.center().x() - w / 2, bottom - h, w, h};
}

} // namespace

// ---------------------------------------------------------------- Column

// The widgets of one monitor's column, built by buildColumn() and owned by the Composer (the widgets
// by Qt parenting, the Column itself deleted in ~Composer). `buttons` maps a command id to the first
// button that carries it, for Composer::button().
// ---------------------------------------------------------------- PlayState

// The playing monitor's Play button while it plays (Composer::PlayDisplay): a green arrow over the
// button at normal speed, else the rate in a box laid over the button row, the number centred where
// the arrow is and the direction arrow beside it. It takes no clicks.
class PlayState : public QWidget {
public:
    explicit PlayState(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("playState"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        hide();
    }

    // Covers `button` (in the parent's coordinates) for `shown`, wide enough for the box.
    void place(const QRect& button, const Composer::PlayDisplay& shown) {
        shown_ = shown;
        if (shown.kind == Composer::PlayDisplay::Kind::Stopped) {
            hide();
            return;
        }
        QFont f = font();
        f.setBold(true);
        const QFontMetrics fm(f);
        const int number = fm.horizontalAdvance(QString::number(shown.fps));
        const int arrow = fm.horizontalAdvance(QStringLiteral(" >"));
        // Symmetric about the button's centre, so the number sits where the arrow is.
        const int half = shown.kind == Composer::PlayDisplay::Kind::Normal ? button.width() / 2
                                                                            : std::max(button.width() / 2, number / 2 + arrow + 4);
        setGeometry(button.left() + button.width() / 2 - half, button.top(), 2 * half, button.height());
        centre_ = half;
        show();
        raise();
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        using Kind = Composer::PlayDisplay::Kind;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (shown_.kind == Kind::Normal) {
            // The play arrow, green, where the button draws it (glyph(): 16 x 16 in the middle).
            const QPointF o(width() / 2.0 - 8, height() / 2.0 - 8);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(kPlayGreen));
            p.drawPolygon(QPolygonF{o + QPointF(5, 4), o + QPointF(11.5, 8), o + QPointF(5, 12)});
            return;
        }
        const bool forward = shown_.kind == Kind::Forward;
        const QColor box(forward ? kForwardBox : kReverseBox);
        const QColor ink(forward ? kForwardText : kReverseText);
        p.setPen(QPen(box.darker(115), 1));
        p.setBrush(box);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 1.5, -0.5, -1.5), 3, 3);
        QFont f = font();
        f.setBold(true);
        p.setFont(f);
        p.setPen(ink);
        const QFontMetrics fm(f);
        const QString number = QString::number(shown_.fps);
        const int w = fm.horizontalAdvance(number);
        const QRect numberBox(centre_ - w / 2, 0, w, height());
        p.drawText(numberBox, Qt::AlignCenter, number);
        if (forward) {
            p.drawText(QRect(numberBox.right() + 1, 0, width() - numberBox.right() - 1, height()), Qt::AlignVCenter | Qt::AlignLeft,
                       QStringLiteral(" >"));
        } else {
            p.drawText(QRect(0, 0, numberBox.left(), height()), Qt::AlignVCenter | Qt::AlignRight, QStringLiteral("< "));
        }
    }

private:
    // The owner's colours: a dark green box with light green text forward, dark amber with light
    // amber backward.
    static constexpr QRgb kPlayGreen = 0xff4fd46a;
    static constexpr QRgb kForwardBox = 0xff1e4a2a;
    static constexpr QRgb kForwardText = 0xff8ff0a4;
    static constexpr QRgb kReverseBox = 0xff5a4008;
    static constexpr QRgb kReverseText = 0xffffc94d;

    Composer::PlayDisplay shown_;
    int centre_ = 0;
};

struct Composer::Column {
    QWidget* widget = nullptr;
    QWidget* controls = nullptr;
    QToolButton* trimCounter = nullptr;
    QToolButton* clipName = nullptr;
    QToolButton* tracking = nullptr;
    // The second row of data (p.385, p.1158): the Fast Menu, the second tracking display and, over the
    // Source monitor, the gang icon.
    QWidget* info2 = nullptr;
    QToolButton* tracking2 = nullptr;
    QMenu* trackingMenu2 = nullptr;
    QToolButton* fastMenu = nullptr;
    QLabel* gangIcon = nullptr;
    QToolButton* groupIcon = nullptr; // the Group Menu icon, over the Source monitor (p.1133)
    MonitorPicture* picture = nullptr;
    PositionBar* bar = nullptr;
    QMenu* clipMenu = nullptr;
    QMenu* trackingMenu = nullptr;
    QHash<QString, QToolButton*> buttons;
    QList<QWidget*> rows; // the button rows
    PlayState* playState = nullptr;
};

// ---------------------------------------------------------------- PositionBar

PositionBar::PositionBar(Composer& composer, MonitorId monitor, QWidget* parent)
    : QWidget(parent), composer_(composer), monitor_(monitor) {
    setObjectName(monitor == MonitorId::Source ? QStringLiteral("sourcePositionBar")
                                               : QStringLiteral("recordPositionBar"));
    setFixedHeight(kBarHeight);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize PositionBar::sizeHint() const {
    return {200, kBarHeight};
}

// The clip's frames, or in the Effect Preview monitor the effect's: "The position bar below the
// Effect Preview monitor represents the length of the selected effect, not of the entire sequence"
// (FX Guide p.49).
std::pair<std::int64_t, std::int64_t> PositionBar::span() const {
    const Composer::EffectPreview& e = composer_.effectPreview();
    if (monitor_ == MonitorId::Record && e.on) return {e.start, e.start + std::max<std::int64_t>(e.length - 1, 0)};
    return {0, composer_.state(monitor_).duration() - 1};
}

// The bar spans the whole clip (or effect, span()): x = 0 is its first frame and the right edge its
// last. x outside the bar is clamped; frameAt and xFor are each other's inverse up to rounding.
std::int64_t PositionBar::frameAt(int x) const {
    const auto [first, last] = span();
    if (last <= first || width() <= 1) return first;
    const double t = std::clamp(static_cast<double>(x) / static_cast<double>(width() - 1), 0.0, 1.0);
    return first + std::llround(t * static_cast<double>(last - first));
}

int PositionBar::xFor(std::int64_t frame) const {
    const auto [first, last] = span();
    if (last <= first) return 0;
    return static_cast<int>(std::lround(static_cast<double>(frame - first) / static_cast<double>(last - first) * (width() - 1)));
}

// Background (Source/Record colour or plain grey) with 24 tick marks, then the marked span, the
// markers and the blue position indicator on top.
void PositionBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const model::MonitorState& s = composer_.state(monitor_);
    QColor base(kPlainBar);
    if (composer_.sourceRecordColors()) base = QColor(monitor_ == MonitorId::Source ? kSourceBar : kRecordBar);
    p.fillRect(rect(), base);
    if (s.isEmpty()) return;
    // The Effect Preview monitor's bar: the effect, its keyframes as triangles (pink when selected,
    // p.76) and the position indicator.
    if (const Composer::EffectPreview& e = composer_.effectPreview(); monitor_ == MonitorId::Record && e.on) {
        const auto [first, last] = span();
        p.setRenderHint(QPainter::Antialiasing);
        for (const Composer::EffectPreview::Keyframe& k : e.keyframes) {
            const double x = last > first ? k.frame / static_cast<double>(last - first) * (width() - 1) : 0.0;
            p.setPen(Qt::NoPen);
            p.setBrush(k.selected ? QColor(0xff, 0x8c, 0xc8) : QColor(0xc4, 0xc4, 0xc4));
            p.drawPolygon(QPolygonF{QPointF(x - 4, 1), QPointF(x + 4, 1), QPointF(x, height() - 2)});
        }
        p.fillRect(QRect(xFor(s.position()) - 1, 0, 2, height()), QColor(kIndicator));
        return;
    }
    // Tick Marks in Position Bars (p.1159): "duration indicators that appear incrementally along the
    // position bars". Ours: one every 1, 2, 5, 10 or 30 seconds, or 1, 5, 10 or 30 minutes, the first
    // interval that leaves at least 6 pixels between them.
    if (composer_.display().tickMarks && s.duration() > 1) {
        const std::int64_t fps = std::max(TimecodeFormat::forRate(s.current()->item.editRate, false).nominalFps, 1);
        static constexpr int kSeconds[] = {1, 2, 5, 10, 30, 60, 300, 600, 1800, 3600};
        std::int64_t step = 0;
        for (int sec : kSeconds) {
            step = sec * fps;
            if (static_cast<double>(step) * width() / static_cast<double>(s.duration()) >= 6.0) break;
        }
        p.setPen(base.darker(150));
        for (std::int64_t f = step; f < s.duration(); f += step) {
            const int x = xFor(f);
            p.drawLine(x, height() - 4, x, height() - 1);
        }
    }
    // Marked material, then the indicator.
    if (s.in() || s.out()) p.fillRect(QRect(QPoint(xFor(s.markedStart()), 2), QPoint(xFor(s.markedEnd()), height() - 3)), QColor::fromRgba(kMarkedSpan));
    // Markers: ovals in their colours (p.413); spanned ones as bars.
    p.setRenderHint(QPainter::Antialiasing);
    for (const model::Marker& m : composer_.shownMarkers(monitor_)) {
        const QColor c = QColor::fromRgb(model::markerColor(m.color));
        p.setPen(QPen(c.darker(150), 1));
        p.setBrush(c);
        if (m.isSpanned()) {
            p.drawRoundedRect(QRectF(xFor(m.frame), 2, std::max(xFor(m.end() - 1) - xFor(m.frame), 4), 5), 2, 2);
        } else {
            p.drawEllipse(QRectF(xFor(m.frame) - 4, 1, 8, 6));
        }
    }
    // Audio marks (p.411): green brackets, as the guide's picture of the position bar shows them.
    if (const auto audioIn = s.audioIn()) {
        const int x = xFor(*audioIn);
        p.setPen(QPen(QColor(kAudioMark), 2));
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(QPolygon{QPoint(x + 4, 1), QPoint(x, 1), QPoint(x, height() - 2), QPoint(x + 4, height() - 2)});
    }
    if (const auto audioOut = s.audioOut()) {
        const int x = xFor(*audioOut);
        p.setPen(QPen(QColor(kAudioMark), 2));
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(QPolygon{QPoint(x - 4, 1), QPoint(x, 1), QPoint(x, height() - 2), QPoint(x - 4, height() - 2)});
    }
    // Phantom marks (p.501): "blue mark In or Out icons in the position bars", as brackets.
    const auto [phantomIn, phantomOut] = composer_.phantomMarks(monitor_);
    p.setPen(QPen(QColor(kPhantomMark), 2));
    p.setBrush(Qt::NoBrush);
    if (phantomIn) {
        const int x = xFor(*phantomIn);
        p.drawPolyline(QPolygon{QPoint(x + 4, 1), QPoint(x, 1), QPoint(x, height() - 2), QPoint(x + 4, height() - 2)});
    }
    if (phantomOut) {
        const int x = xFor(*phantomOut);
        p.drawPolyline(QPolygon{QPoint(x - 4, 1), QPoint(x, 1), QPoint(x, height() - 2), QPoint(x - 4, height() - 2)});
    }
    // Color Framing (p.643, p.1159): the Record bar's edits out of phase as green ticks that blink, and at the right
    // end a light, steady green while the frame at the position is in phase (Composer::ColorFramingDisplay).
    if (const Composer::ColorFramingDisplay& cf = composer_.colorFramingDisplay(); cf.length > 0) {
        if (monitor_ == MonitorId::Record && composer_.colorFrameBlinkShown()) {
            for (std::int64_t f : cf.breaks) p.fillRect(QRect(xFor(f) - 1, 0, 3, 3), QColor(kColorFrameGreen));
        }
        const std::optional<bool>& phase = monitor_ == MonitorId::Source ? cf.sourceInPhase : cf.recordInPhase;
        if (phase && *phase) p.fillRect(QRect(width() - 7, 1, 6, 3), QColor(kColorFrameGreen));
    }
    p.fillRect(QRect(xFor(s.position()) - 1, 0, 2, height()), QColor(kIndicator));
}

// The first shown marker whose start is within 4 pixels of x.
std::optional<model::Marker> PositionBar::markerAt(int x) const {
    const model::MonitorState& s = composer_.state(monitor_);
    if (s.isEmpty()) return std::nullopt;
    for (const model::Marker& m : composer_.shownMarkers(monitor_)) {
        if (std::abs(xFor(m.frame) - x) <= 4) return m;
    }
    return std::nullopt;
}

void PositionBar::mouseDoubleClickEvent(QMouseEvent* event) {
    // Double-clicking a marker opens Edit Marker (p.416).
    if (const auto m = markerAt(event->position().toPoint().x())) emit composer_.markerEditRequested(monitor_, m->id);
}

// Clicking the bar activates its monitor, stops playback and jumps there; dragging with the left
// button held keeps moving (mouseMoveEvent).
void PositionBar::mousePressEvent(QMouseEvent* event) {
    // A keyframe indicator in the Effect Preview monitor's bar selects as the effect track does (p.103).
    if (const Composer::EffectPreview& e = composer_.effectPreview(); monitor_ == MonitorId::Record && e.on) {
        const auto [first, last] = span();
        for (const Composer::EffectPreview::Keyframe& k : e.keyframes) {
            const double x = last > first ? k.frame / static_cast<double>(last - first) * (width() - 1) : 0.0;
            if (std::abs(x - event->position().x()) > 5.0) continue;
            emit composer_.effectKeyframePressed(k.frame, event->modifiers() & Qt::ControlModifier);
            return;
        }
    }
    composer_.setActiveMonitor(monitor_);
    composer_.stop();
    composer_.moveTo(monitor_, frameAt(event->position().toPoint().x()));
}

void PositionBar::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons() & Qt::LeftButton) composer_.moveTo(monitor_, frameAt(event->position().toPoint().x()));
}

// ---------------------------------------------------------------- MonitorPicture

MonitorPicture::MonitorPicture(Composer& composer, MonitorId monitor, QWidget* parent)
    : QWidget(parent), composer_(composer), monitor_(monitor) {
    setObjectName(monitor == MonitorId::Source ? QStringLiteral("sourceMonitor") : QStringLiteral("recordMonitor"));
    setAcceptDrops(true);
    setMinimumSize(120, 68);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

QRect MonitorPicture::pictureRect() const {
    // The project's aspect ratio, letterboxed or pillarboxed (p.379-381).
    const Rational a = composer_.aspectRatio();
    const double ratio = static_cast<double>(a.num()) / static_cast<double>(a.den());
    int w = width();
    int h = static_cast<int>(std::lround(w / ratio));
    if (h > height()) {
        h = height();
        w = static_cast<int>(std::lround(h * ratio));
    }
    QRect r((width() - w) / 2, (height() - h) / 2, w, h);
    // The Effect Preview's Reduce and Enlarge (FX Guide p.76-77, p.81-82): scaled about the middle and
    // moved as dragged.
    if (monitor_ == MonitorId::Record && composer_.effectPreview().on && composer_.previewZoom() != 0) {
        const double scale = std::pow(2.0, composer_.previewZoom());
        const QSizeF size(w * scale, h * scale);
        const QPointF centre = QPointF(width() / 2.0, height() / 2.0) + composer_.previewPan();
        r = QRectF(centre - QPointF(size.width() / 2.0, size.height() / 2.0), size).toRect();
    }
    return r;
}

// Draws, in order: the dark surround and the black picture area, the frame from the PictureResolver
// (or "Media Offline"), the IN/OUT sawtooth when the position is on a mark, a marker oval, and the
// highlight frame of the active monitor (dual-monitor mode only).
std::optional<model::TrimSide> MonitorPicture::shownTrimSide() const {
    const Composer::TrimDisplay& t = composer_.trimDisplay();
    if (!t.on) return std::nullopt;
    if (trimSide_) return trimSide_;
    if (t.small) return std::nullopt; // the Source monitor stays
    return monitor_ == MonitorId::Source ? model::TrimSide::A : model::TrimSide::B;
}

void MonitorPicture::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), composer_.viewerBackground());
    const QRect pic = pictureRect();
    p.fillRect(pic, Qt::black);
    const Composer::DragDisplay& drag = composer_.dragDisplay();
    if (drag.on && !trimSide_ && (drag.fourFrame || monitor_ == MonitorId::Record)) {
        // Display During Segment Drag (p.617-618): two frames side by side, or the Position Bar frame.
        const double q = composer_.qualityScale();
        auto paintFrame = [&](const QRect& area, std::int64_t frame) {
            const QSize decode(std::max(1, static_cast<int>(area.width() * q)), std::max(1, static_cast<int>(area.height() * q)));
            const QImage image = composer_.displayed(MonitorId::Record, composer_.pictureAt(MonitorId::Record, frame, decode));
            if (image.isNull()) return;
            const QSize fit = image.size().scaled(area.size(), Qt::KeepAspectRatio);
            p.drawImage(QRect(area.left() + (area.width() - fit.width()) / 2, area.top() + (area.height() - fit.height()) / 2,
                              fit.width(), fit.height()),
                        image);
        };
        if (!drag.fourFrame) {
            paintFrame(pic, drag.frames[0]);
            return;
        }
        const bool single = composer_.isSingleMonitor();
        const std::int64_t left = monitor_ == MonitorId::Source ? drag.frames[0] : single ? drag.frames[0] : drag.frames[2];
        const std::int64_t right = monitor_ == MonitorId::Source ? drag.frames[1] : drag.frames[3];
        const int half = pic.width() / 2;
        const QRect a(pic.left(), pic.top(), half - 1, pic.height());
        const QRect b(pic.left() + half + 1, pic.top(), pic.width() - half - 1, pic.height());
        p.fillRect(QRect(pic.left() + half - 1, pic.top(), 2, pic.height()), QColor(18, 18, 18));
        paintFrame(a, left);
        paintFrame(b, right);
        return;
    }
    if (const std::optional<model::TrimSide> side = shownTrimSide()) {
        // A trim picture: the sequence's frame on that side of the transition, without marks.
        const double q = composer_.qualityScale();
        const QSize decode(std::max(1, static_cast<int>(pic.width() * q)), std::max(1, static_cast<int>(pic.height() * q)));
        bool offline = false;
        const QImage image =
            composer_.displayed(MonitorId::Record, composer_.pictureAt(MonitorId::Record, composer_.trimFrame(*side), decode, &offline));
        if (!image.isNull()) {
            const QSize fit = image.size().scaled(pic.size(), Qt::KeepAspectRatio);
            p.setRenderHint(QPainter::SmoothPixmapTransform, composer_.smoothScaling());
            p.drawImage(QRect(pic.left() + (pic.width() - fit.width()) / 2, pic.top() + (pic.height() - fit.height()) / 2,
                              fit.width(), fit.height()),
                        image);
        }
        if (composer_.trimPlaySide() == *side && !composer_.trimDisplay().dualImage) {
            p.setPen(QPen(palette().color(QPalette::Highlight), 1));
            p.drawRect(rect().adjusted(0, 0, -1, -1));
        }
        // Color Framing in Trim mode (p.643): a green box at the top corner of each frame beside the cut, the outgoing
        // frame's on its right and the incoming frame's on its left; "When the color sync signals are in phase, the
        // boxes align horizontally", else the incoming one sits lower.
        if (const Composer::ColorFramingDisplay& cf = composer_.colorFramingDisplay(); cf.length > 0 && cf.trimInPhase) {
            const bool incoming = *side == model::TrimSide::B;
            const int size = std::max(6, pic.height() / 18);
            const int y = pic.top() + 4 + (incoming && !*cf.trimInPhase ? size + 4 : 0);
            const int x = incoming ? pic.left() + 4 : pic.right() - 4 - size;
            p.fillRect(QRect(x, y, size, size), QColor(kColorFrameGreen));
        }
        return;
    }
    const model::MonitorState& s = composer_.state(monitor_);
    if (s.isEmpty()) {
        // An empty monitor can still show the override's picture (the Safe Color Limiter's analysis display).
        const QImage shown = composer_.overridePicture(monitor_, pic.size());
        if (!shown.isNull()) {
            const QSize fit = shown.size().scaled(pic.size(), Qt::KeepAspectRatio);
            p.drawImage(QRect(pic.left() + (pic.width() - fit.width()) / 2, pic.top() + (pic.height() - fit.height()) / 2, fit.width(), fit.height()), shown);
        }
    }
    if (!s.isEmpty()) {
        bool offline = false;
        // Draft Quality and Best Performance decode fewer pixels (p.403).
        const double q = composer_.qualityScale();
        const QSize decode(std::max(1, static_cast<int>(pic.width() * q)), std::max(1, static_cast<int>(pic.height() * q)));
        // Converted for the monitor's Display Color Space (p.544).
        const QImage image = composer_.displayed(monitor_, composer_.picture(monitor_, decode, &offline));
        if (!image.isNull()) {
            // Scaled to fit, centred: other shapes than the project's are
            // letterboxed or pillarboxed.
            const QSize fit = image.size().scaled(pic.size(), Qt::KeepAspectRatio);
            const QRect at(pic.left() + (pic.width() - fit.width()) / 2, pic.top() + (pic.height() - fit.height()) / 2,
                           fit.width(), fit.height());
            p.setRenderHint(QPainter::SmoothPixmapTransform, composer_.smoothScaling());
            p.drawImage(at, image);
            // The monitor's Target Mask over the project's mask margins (p.552).
            media::paintTargetMask(p, QRectF(at), composer_.maskMargins(), composer_.targetMask(monitor_));
        } else if (offline) {
            // "A black screen appears with the words Media Offline" (p.347).
            QFont f = font();
            f.setPointSizeF(std::max(9.0, pic.height() / 14.0));
            f.setBold(true);
            p.setFont(f);
            p.setPen(palette().color(QPalette::BrightText));
            p.drawText(pic, Qt::AlignCenter, tr("Media Offline"));
        }
        // Closed captions over the picture (p.983).
        if (const auto caption = composer_.shownCaption(monitor_)) paintCaption(p, pic, *caption);
        // "A number 2 displays in the upper right corner of the monitor to indicate you are parked on field 2" (p.399).
        if (composer_.parkedField(monitor_) == 1) {
            p.save();
            QFont f = font();
            f.setBold(true);
            p.setFont(f);
            p.setPen(palette().color(QPalette::BrightText));
            p.drawText(pic.adjusted(0, 6, -8, 0), Qt::AlignRight | Qt::AlignTop, QStringLiteral("2"));
            p.restore();
        }
        // The sawtooth marks on the IN and OUT frames (p.405-406).
        p.setPen(QPen(QColor(230, 230, 230), 2));
        auto saw = [&](int x, int dir) {
            QPolygon teeth;
            for (int i = 0; i <= 8; ++i) teeth << QPoint(x + ((i % 2) ? dir * 6 : 0), pic.top() + 8 + i * 8);
            p.drawPolyline(teeth);
        };
        if (s.in() && *s.in() == s.position()) saw(pic.left() + 6, 1);
        if (s.out() && *s.out() == s.position()) saw(pic.right() - 6, -1);
        // A marker on this frame: an upright oval in its colour at the bottom of the picture and its
        // comment under it on a dark band (p.413). Only the oval takes the colour; the picture stays.
        for (const model::Marker& m : composer_.shownMarkers(monitor_)) {
            if (s.position() < m.frame || s.position() >= m.end()) continue;
            p.save();
            p.setRenderHint(QPainter::Antialiasing);
            const QColor c = QColor::fromRgb(model::markerColor(m.color));
            p.setPen(QPen(c.darker(150), 1));
            p.setBrush(c);
            p.drawEllipse(markerOval(pic, p.fontMetrics()));
            const QString text = m.comment.simplified();
            if (!text.isEmpty()) {
                const int band = markerTextBand(p.fontMetrics());
                const QRect strip(pic.left(), pic.bottom() - band + 1, pic.width(), band);
                p.fillRect(strip, QColor(0, 0, 0, 150));
                // Drawn with the palette's text colour, as custom-painted text is (the screenshots hide it).
                p.setPen(palette().color(QPalette::BrightText));
                p.drawText(strip.adjusted(6, 0, -6, 0), Qt::AlignCenter,
                           p.fontMetrics().elidedText(text, Qt::ElideRight, strip.width() - 12));
            }
            p.restore();
            break;
        }
    }
    if (monitor_ == MonitorId::Record && composer_.effectPreview().on) paintOverlay(p);
    if (composer_.activeMonitor() == monitor_ && !composer_.isSingleMonitor()) {
        p.setPen(QPen(palette().color(QPalette::Highlight), 1));
        p.setBrush(Qt::NoBrush); // an outline only, whatever was drawn before
        p.drawRect(rect().adjusted(0, 0, -1, -1));
    }
}

void MonitorPicture::paintCaption(QPainter& p, const QRect& pic, const model::CaptionScreen& caption) const {
    const QRectF grid(pic.left() + pic.width() * 0.1, pic.top() + pic.height() * 0.1, pic.width() * 0.8, pic.height() * 0.8);
    const double cell = grid.width() / 32.0;
    const double rowHeight = grid.height() / 15.0;
    p.save();
    QFont f(QStringLiteral("monospace"));
    f.setStyleHint(QFont::TypeWriter);
    f.setPixelSize(std::max(6, static_cast<int>(rowHeight * 0.8)));
    p.setFont(f);
    for (const model::CaptionRow& r : caption.rows) {
        const QRectF box(grid.left() + r.column * cell, grid.top() + (r.row - 1) * rowHeight,
                         static_cast<double>(r.text.size()) * cell, rowHeight);
        p.fillRect(box, Qt::black);
        // White in the captions; the palette's bright text, as custom-painted text is.
        p.setPen(palette().color(QPalette::BrightText));
        for (qsizetype i = 0; i < r.text.size(); ++i) {
            p.drawText(QRectF(box.left() + static_cast<double>(i) * cell, box.top(), cell, rowHeight), Qt::AlignCenter, QString(r.text.at(i)));
        }
    }
    p.restore();
}

QPointF MonitorPicture::overlayPoint(const QPointF& fraction) const {
    const QRectF pic = pictureRect();
    return {pic.left() + fraction.x() * pic.width(), pic.top() + fraction.y() * pic.height()};
}

QPointF MonitorPicture::overlayFraction(const QPointF& point) const {
    const QRectF pic = pictureRect();
    if (pic.width() <= 0.0 || pic.height() <= 0.0) return {};
    return {(point.x() - pic.left()) / pic.width(), (point.y() - pic.top()) / pic.height()};
}

// The nearest handle within 6 pixels; else "move" inside the outline when that handle is shown ("Drag the
// wire frame to reposition the effect", FX Guide p.92).
QString MonitorPicture::overlayHandleAt(const QPointF& point) const {
    const Composer::EffectPreview& e = composer_.effectPreview();
    QString best;
    double nearest = 6.0;
    bool moves = false;
    for (const Composer::EffectPreview::Handle& h : e.handles) {
        moves = moves || h.id == QLatin1String("move");
        const QPointF at = overlayPoint(h.at);
        const double d = std::hypot(at.x() - point.x(), at.y() - point.y());
        if (d <= nearest) {
            nearest = d;
            best = h.id;
        }
    }
    // Tracking data points (p.271).
    if (best.isEmpty()) {
        double nearestPoint = 5.0;
        for (qsizetype i = 0; i < e.trackers.size(); ++i) {
            const Composer::EffectPreview::TrackerShow& t = e.trackers.at(i);
            for (qsizetype k = 0; k < t.points.size() && k < t.frames.size(); ++k) {
                const QPointF at = overlayPoint(t.points.at(k));
                const double d = std::hypot(at.x() - point.x(), at.y() - point.y());
                if (d <= nearestPoint) {
                    nearestPoint = d;
                    best = QStringLiteral("trackpoint:%1:%2").arg(i).arg(t.frames.at(k));
                }
            }
        }
    }
    // Tracking boxes: their corner handles, then inside them (p.261: "Click anywhere within the boxes except
    // the adjustment handles, and drag the boxes").
    if (best.isEmpty()) {
        for (qsizetype i = 0; i < e.trackers.size(); ++i) {
            const Composer::EffectPreview::TrackerShow& t = e.trackers.at(i);
            if (!t.boxes) continue;
            for (const auto& [box, which] : {std::pair{t.target, "target"}, std::pair{t.search, "search"}}) {
                const QPointF corner = overlayPoint(box.bottomRight());
                if (std::hypot(corner.x() - point.x(), corner.y() - point.y()) <= 6.0) {
                    return QStringLiteral("track:%1:%2").arg(i).arg(QLatin1String(which));
                }
            }
            if (QRectF(overlayPoint(t.search.topLeft()), overlayPoint(t.search.bottomRight())).contains(point)) {
                return QStringLiteral("track:%1:move").arg(i);
            }
        }
    }
    if (best.isEmpty() && moves && e.outline.size() == 4) {
        QPolygonF quad;
        for (const QPointF& c : e.outline) quad << overlayPoint(c);
        if (quad.containsPoint(point, Qt::OddEvenFill)) best = QStringLiteral("move");
    }
    return best;
}

// The wire frame, the motion path with its keyframe dots, and the handles (p.92-93, p.293): light lines on
// a dark edge so that they show on any picture.
void MonitorPicture::paintOverlay(QPainter& p) const {
    const Composer::EffectPreview& e = composer_.effectPreview();
    if (lassoFrom_) {
        p.save();
        p.setPen(QPen(QColor(235, 235, 235), 1, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(*lassoFrom_, lassoTo_).normalized());
        p.restore();
    }
    if (e.outline.isEmpty() && e.handles.isEmpty() && e.path.isEmpty() && e.pathDots.isEmpty() && e.guides.isEmpty() &&
        e.trackers.isEmpty() && e.boxes.isEmpty() && e.lines.isEmpty() && e.highlights.isEmpty() && !e.caret && e.anchors.isEmpty()) {
        return;
    }
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(Qt::NoBrush);
    auto twice = [&](const std::function<void()>& draw, const QColor& colour) {
        p.setPen(QPen(QColor(0, 0, 0, 160), 3));
        draw();
        p.setPen(QPen(colour, 1));
        draw();
    };
    const QColor wire(235, 235, 235);
    const QColor path(255, 210, 0);
    if (e.outline.size() == 4) {
        QPolygonF quad;
        for (const QPointF& c : e.outline) quad << overlayPoint(c);
        twice([&] { p.drawPolygon(quad); }, wire);
    }
    // Titler+: highlighted text, the selection's boxes, the anchor points and the text cursor (ours: drawn as the
    // wire frame is).
    for (const QList<QPointF>& h : e.highlights) {
        QPolygonF area;
        for (const QPointF& c : h) area << overlayPoint(c);
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(80, 140, 255, 110));
        p.drawPolygon(area);
        p.restore();
    }
    for (const QList<QPointF>& box : e.boxes) {
        QPolygonF quad;
        for (const QPointF& c : box) quad << overlayPoint(c);
        twice([&] { p.drawPolygon(quad); }, wire);
    }
    for (const QList<QPointF>& open : e.lines) {
        QPolygonF line;
        for (const QPointF& c : open) line << overlayPoint(c);
        twice([&] { p.drawPolyline(line); }, wire);
    }
    for (const QPointF& a : e.anchors) {
        const QPointF at = overlayPoint(a);
        twice([&] {
            p.drawLine(at - QPointF(6, 0), at + QPointF(6, 0));
            p.drawLine(at - QPointF(0, 6), at + QPointF(0, 6));
        }, wire);
    }
    // An OFX plug-in's overlay, in the colours and widths it drew with (6.11c2).
    for (const media::OfxOverlayShape& s : e.pluginShapes) {
        p.save();
        QPen pen(s.colour, s.width <= 0.0 ? 1.0 : s.width);
        pen.setCosmetic(true);
        if (s.dashed) pen.setStyle(Qt::DashLine);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        QPolygonF points;
        for (const QPointF& c : s.points) points << overlayPoint(c);
        using Kind = media::OfxOverlayShape::Kind;
        switch (s.kind) {
        case Kind::Lines:
            for (qsizetype i = 0; i + 1 < points.size(); i += 2) p.drawLine(points.at(i), points.at(i + 1));
            break;
        case Kind::LineStrip: p.drawPolyline(points); break;
        case Kind::LineLoop: p.drawPolygon(points); break;
        case Kind::Rectangle:
            if (points.size() == 2) p.fillRect(QRectF(points.at(0), points.at(1)).normalized(), s.colour);
            break;
        case Kind::Polygon:
            p.setBrush(s.colour);
            p.drawPolygon(points);
            break;
        case Kind::Ellipse:
            if (points.size() == 2) p.drawEllipse(QRectF(points.at(0), points.at(1)).normalized());
            break;
        case Kind::Text: {
            if (points.isEmpty()) break;
            // kOfxDrawTextAlignment: left 1, right 2, top 4, bottom 8, baseline 16, centre 32 (ofxDrawSuite.h).
            const QSizeF size = p.fontMetrics().size(0, s.text);
            QPointF at = points.first();
            if (s.alignment & 2) at.rx() -= size.width();
            else if (s.alignment & 32) at.rx() -= size.width() / 2;
            if (s.alignment & 4) at.ry() += p.fontMetrics().ascent();
            else if (s.alignment & 8) at.ry() -= p.fontMetrics().descent();
            p.drawText(at, s.text);
            break;
        }
        }
        p.restore();
    }
    if (e.caret) {
        const QPointF a = overlayPoint(e.caret->first), b = overlayPoint(e.caret->second);
        twice([&] { p.drawLine(a, b); }, wire);
    }
    for (const QList<QPointF>& guide : e.guides) {
        QPolygonF line;
        for (const QPointF& c : guide) line << overlayPoint(c);
        p.setPen(QPen(wire, 1, Qt::DashLine));
        p.drawPolygon(line);
    }
    if (e.path.size() > 1) {
        QPolygonF line;
        for (const QPointF& c : e.path) line << overlayPoint(c);
        twice([&] { p.drawPolyline(line); }, path);
    }
    p.setPen(QPen(QColor(0, 0, 0, 160), 1));
    p.setBrush(path);
    for (const QPointF& d : e.pathDots) p.drawEllipse(overlayPoint(d), 3.0, 3.0);
    // Trackers: dots for the data points, a cross for the position's (p.267), the boxes with corner handles.
    for (const Composer::EffectPreview::TrackerShow& t : e.trackers) {
        p.setPen(Qt::NoPen);
        p.setBrush(t.color);
        for (const QPointF& d : t.points) p.drawEllipse(overlayPoint(d), 2.0, 2.0);
        p.setBrush(Qt::NoBrush);
        for (qsizetype k = 0; k < t.points.size() && k < t.selected.size(); ++k) {
            if (t.selected.at(k)) twice([&] { p.drawEllipse(overlayPoint(t.points.at(k)), 5.0, 5.0); }, QColor(255, 255, 255));
        }
        if (t.current) {
            const QPointF at = overlayPoint(*t.current);
            twice([&] {
                p.drawLine(at - QPointF(6, 0), at + QPointF(6, 0));
                p.drawLine(at - QPointF(0, 6), at + QPointF(0, 6));
            }, t.color);
        }
        if (!t.boxes) continue;
        p.setBrush(Qt::NoBrush);
        for (const QRectF& box : {t.target, t.search}) {
            const QRectF r(overlayPoint(box.topLeft()), overlayPoint(box.bottomRight()));
            twice([&] { p.drawRect(r); }, t.color);
            p.setPen(QPen(Qt::black, 1));
            p.setBrush(t.color);
            p.drawRect(QRectF(r.bottomRight() - QPointF(3, 3), QSizeF(6, 6)));
            p.setBrush(Qt::NoBrush);
        }
        const QPointF centre = overlayPoint(t.target.center());
        twice([&] {
            p.drawLine(centre - QPointF(3, 0), centre + QPointF(3, 0));
            p.drawLine(centre - QPointF(0, 3), centre + QPointF(0, 3));
        }, t.color);
    }
    for (const Composer::EffectPreview::Handle& h : e.handles) {
        const QPointF at = overlayPoint(h.at);
        if (h.from) twice([&] { p.drawLine(overlayPoint(*h.from), at); }, wire);
        if (h.id == QLatin1String("axis") || h.id == QLatin1String("crosshair")) {
            // The Axis handle (p.293) and Avid Pan & Zoom's crosshair (p.241): a cross.
            twice([&] {
                p.drawLine(at - QPointF(10, 0), at + QPointF(10, 0));
                p.drawLine(at - QPointF(0, 10), at + QPointF(0, 10));
            }, wire);
        }
        p.setPen(QPen(Qt::black, 1));
        p.setBrush(wire);
        p.drawEllipse(at, 3.5, 3.5);
    }
    p.restore();
}

void MonitorPicture::mousePressEvent(QMouseEvent* event) {
    // MainWindow's split displays (p.1131-1132) come first.
    if (const QPointF f = overlayFraction(event->position());
        f.x() >= 0.0 && f.x() <= 1.0 && f.y() >= 0.0 && f.y() <= 1.0 && composer_.pictureClicked(monitor_, f, event->button())) {
        return;
    }
    if (monitor_ == MonitorId::Record && composer_.effectPreview().on && (event->modifiers() & Qt::ControlModifier)) {
        // Ctrl+Alt: "The pointer changes to a hand. Drag the hand ... to reposition the image" (p.82);
        // Ctrl alone: "Ctrl+click ... in the Effect Preview monitor to enlarge the image" (p.77).
        if (event->modifiers() & Qt::AltModifier) {
            panFrom_ = event->position();
            setCursor(Qt::ClosedHandCursor);
        } else {
            composer_.setPreviewZoom(composer_.previewZoom() + 1);
        }
        return;
    }
    if (Composer::OverlayInput* input = monitor_ == MonitorId::Record ? composer_.overlayInput() : nullptr;
        input && event->button() == Qt::LeftButton) {
        composer_.setActiveMonitor(monitor_);
        composer_.setFocus();
        if (input->overlayPress(overlayFraction(event->position()), event->modifiers(), false)) {
            overlayDrag_ = true;
            return;
        }
    }
    if (monitor_ == MonitorId::Record && composer_.effectPreview().on && event->button() == Qt::LeftButton) {
        // A handle of the overlay (FX Guide p.92, p.292).
        const QString id = overlayHandleAt(event->position());
        if (!id.isEmpty()) {
            handleDrag_ = id;
            handleFrom_ = overlayFraction(event->position());
            composer_.setActiveMonitor(monitor_);
            return;
        }
        // "Drag the pointer across the range of data points that you want to select to lasso them" (p.271).
        const auto& shown = composer_.effectPreview().trackers;
        if (std::any_of(shown.begin(), shown.end(), [](const Composer::EffectPreview::TrackerShow& t) { return !t.points.isEmpty(); })) {
            lassoFrom_ = event->position();
            lassoTo_ = event->position();
            composer_.setActiveMonitor(monitor_);
            return;
        }
    }
    if (const std::optional<model::TrimSide> side = shownTrimSide()) {
        // "Click either the outgoing (A-side) or incoming (B-side) monitor to play in real time during
        // the trim" (p.659): the Record monitor plays the sequence; the clicked side follows it.
        composer_.setTrimPlaySide(*side);
        composer_.setActiveMonitor(MonitorId::Record);
        composer_.setFocus();
        composer_.refreshDisplay();
        return;
    }
    composer_.setActiveMonitor(monitor_);
    composer_.setFocus();
    emit composer_.monitorClicked(monitor_);
    // Clicking the oval of a marker opens Edit Marker (p.416).
    const model::MonitorState& s = composer_.state(monitor_);
    const QRect pic = pictureRect();
    // The oval, with a few pixels around it to aim at.
    const QRectF oval = markerOval(pic, fontMetrics()).adjusted(-4, -4, 4, 4);
    if (s.isEmpty() || !oval.contains(event->position())) return;
    for (const model::Marker& m : composer_.shownMarkers(monitor_)) {
        if (s.position() >= m.frame && s.position() < m.end()) {
            emit composer_.markerEditRequested(monitor_, m.id);
            return;
        }
    }
}

void MonitorPicture::mouseMoveEvent(QMouseEvent* event) {
    if (overlayDrag_) {
        if (Composer::OverlayInput* input = composer_.overlayInput()) input->overlayMove(overlayFraction(event->position()), event->modifiers());
        return;
    }
    if (lassoFrom_) {
        lassoTo_ = event->position();
        update();
        return;
    }
    if (!handleDrag_.isEmpty()) {
        if (event->buttons() & Qt::LeftButton) {
            emit composer_.effectHandleDragged(handleDrag_, handleFrom_, overlayFraction(event->position()), false,
                                               event->modifiers() & Qt::ShiftModifier);
        }
        return;
    }
    // "This feature applies only to an enlarged image" (p.82).
    const bool panning = monitor_ == MonitorId::Record && composer_.effectPreview().on && composer_.previewZoom() > 0 &&
                         (event->buttons() & Qt::LeftButton) && (event->modifiers() & Qt::ControlModifier) &&
                         (event->modifiers() & Qt::AltModifier);
    if (!panning) {
        unsetCursor();
        return;
    }
    composer_.panPreview(event->position() - panFrom_);
    panFrom_ = event->position();
}

void MonitorPicture::mouseReleaseEvent(QMouseEvent* event) {
    if (overlayDrag_) {
        overlayDrag_ = false;
        if (Composer::OverlayInput* input = composer_.overlayInput()) input->overlayRelease(overlayFraction(event->position()), event->modifiers());
        return;
    }
    if (lassoFrom_) {
        const QRectF area = QRectF(overlayFraction(*lassoFrom_), overlayFraction(event->position())).normalized();
        lassoFrom_.reset();
        update();
        emit composer_.effectLasso(area, event->modifiers() & Qt::ShiftModifier);
        return;
    }
    if (handleDrag_.isEmpty()) return;
    const QString id = handleDrag_;
    handleDrag_.clear();
    emit composer_.effectHandleDragged(id, handleFrom_, overlayFraction(event->position()), true, event->modifiers() & Qt::ShiftModifier);
}

void MonitorPicture::mouseDoubleClickEvent(QMouseEvent* event) {
    if (monitor_ != MonitorId::Record || !composer_.effectPreview().on) return;
    if (Composer::OverlayInput* input = composer_.overlayInput(); input && event->button() == Qt::LeftButton) {
        if (input->overlayPress(overlayFraction(event->position()), event->modifiers(), true)) {
            overlayDrag_ = true;
            return;
        }
    }
    const QString id = overlayHandleAt(event->position());
    if (id.startsWith(QLatin1String("trackpoint:"))) emit composer_.effectPointDoubleClicked(id);
}

void MonitorPicture::contextMenuEvent(QContextMenuEvent* event) {
    // In MultiCamera mode the right button on the Source monitor swaps camera banks instead (p.1132).
    if (monitor_ == MonitorId::Source && composer_.multiCameraMode()) return;
    composer_.setActiveMonitor(monitor_);
    composer_.contextMenu(monitor_)->exec(event->globalPos());
}

void MonitorPicture::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasFormat(binItemsMime()) || event->mimeData()->hasFormat(mediaFilesMime())) {
        event->acceptProposedAction();
    }
}

void MonitorPicture::dropEvent(QDropEvent* event) {
    if (event->mimeData()->hasFormat(mediaFilesMime())) {
        // Files from the Source Browser, to review without putting them in
        // a bin (p.316).
        const QStringList paths =
            QString::fromUtf8(event->mimeData()->data(mediaFilesMime())).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        event->setDropAction(Qt::CopyAction);
        event->accept();
        emit composer_.filesDropped(monitor_, paths);
        return;
    }
    // Clips dragged from a bin (p.394): the bin first, then the items.
    QStringList lines = QString::fromUtf8(event->mimeData()->data(binItemsMime())).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (lines.size() < 2) return;
    const QString bin = lines.takeFirst();
    event->setDropAction(Qt::CopyAction);
    event->accept();
    composer_.loadFromBin(monitor_, bin, lines);
}

// ---------------------------------------------------------------- Composer

// Builds both columns from the default button rows, the center duration label and the hidden Trim
// bar, and the playback timer. The saved button layout and display settings arrive later through
// setButtonLayout() and setDisplay() (MainWindow::applySettings).
Composer::Composer(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("composer"));
    setAccessibleName(tr("Composer")); // screen readers (10.3)
    setFocusPolicy(Qt::StrongFocus);

    // The buttons' default commands; their pictures serve every palette
    // that shows these commands.
    for (MonitorId m : {MonitorId::Source, MonitorId::Record}) {
        for (const QList<ButtonSpec>& row : buttonRows(m)) {
            QStringList ids;
            for (const ButtonSpec& spec : row) {
                const QString id = QString::fromLatin1(spec.command);
                ids << id;
                if (!id.isEmpty()) {
                    registerCommandIcon(id, glyph(spec.glyph, spec.glyph == Glyph::SpliceIn    ? QColor(kSplice)
                                                              : spec.glyph == Glyph::Overwrite ? QColor(kOverwrite)
                                                              : spec.glyph == Glyph::AddMarker ? QColor(kMarker)
                                                                                               : QColor(0xc8, 0xc8, 0xc8)));
                }
            }
            layout_[m == MonitorId::Source ? 0 : 1] << ids;
        }
    }

    center_ = new QLabel(this);
    center_->setObjectName(QStringLiteral("centerDuration"));
    center_->setAlignment(Qt::AlignCenter);
    center_->setFixedSize(64, kInfoHeight);
    QPalette cp = center_->palette();
    cp.setColor(QPalette::WindowText, QColor(kInfoText));
    cp.setColor(QPalette::Window, QColor(10, 10, 10));
    center_->setPalette(cp);
    center_->setAutoFillBackground(true);

    QWidget* sourceColumn = buildColumn(MonitorId::Source);
    QWidget* recordColumn = buildColumn(MonitorId::Record);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(4, 4, 4, 4);
    outer->setSpacing(3);
    monitorArea_ = new QWidget(this);
    monitorArea_->setObjectName(QStringLiteral("monitorArea"));
    auto* layout = new QHBoxLayout(monitorArea_);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(sourceColumn, 1);
    // The middle Composer button panel (p.1159): one row of three per button row, level with them.
    middle_ = new QWidget(this);
    middle_->setObjectName(QStringLiteral("middlePanel"));
    auto* middleRows = new QVBoxLayout(middle_);
    middleRows->setContentsMargins(0, 0, 0, 0);
    middleRows->setSpacing(1);
    if (middleLayout_.isEmpty()) middleLayout_ = middleDefaults();
    for (int r = 0; r < middleLayout_.size(); ++r) {
        auto* rowWidget = new QWidget(middle_);
        auto* h = new QHBoxLayout(rowWidget);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(0);
        for (int i = 0; i < middleLayout_.at(r).size(); ++i) {
            auto* b = new MappableButton(rowWidget);
            b->setFixedSize(kButtonWidth, kToolButtonHeight);
            b->setIconSize(QSize(16, 16));
            b->setProperty("slot", QPoint(r, i));
            const QString id = middleLayout_.at(r).at(i);
            b->setCommand(id);
            b->setObjectName(id.isEmpty() ? QStringLiteral("blankButton") : id);
            connect(b, &MappableButton::commandClicked, this, [this](const QString& command) {
                if (!perform(command)) emit commandRequested(command);
            });
            connect(b, &MappableButton::commandMapped, this, [this, b, r, i](const QString& command) {
                middleLayout_[r][i] = command;
                b->setCommand(command);
                b->setObjectName(command.isEmpty() ? QStringLiteral("blankButton") : command);
                emit buttonsChanged();
            });
            h->addWidget(b);
        }
        middleRows->addWidget(rowWidget);
        middleRows_ << rowWidget;
    }
    middle_->hide();
    layout->addWidget(middle_, 0, Qt::AlignBottom);
    layout->addWidget(recordColumn, 1);
    outer->addWidget(monitorArea_, 1);
    // Color Correction mode's three monitors, in their place while the mode is on (FX Guide p.589).
    correctionMonitors_ = new CorrectionMonitors(*this, this);
    correctionMonitors_->hide();
    connect(correctionMonitors_, &CorrectionMonitors::commandRequested, this, &Composer::commandRequested);
    outer->addWidget(correctionMonitors_, 1);

    // The Trim buttons under the trim display (p.656).
    trimBar_ = new QWidget(this);
    trimBar_->setObjectName(QStringLiteral("trimBar"));
    auto* trims = new QHBoxLayout(trimBar_);
    trims->setContentsMargins(0, 0, 0, 0);
    trims->setSpacing(2);
    trims->addStretch(1);
    const std::pair<const char*, const char*> trimButtons[] = {
        {"trim.trim_backward_10_frames", "<<"}, {"trim.trim_backward_1_frame", "<"},
        {"trim.trim_forward_1_frame", ">"}, {"trim.trim_forward_10_frames", ">>"}};
    for (const auto& [id, label] : trimButtons) {
        auto* b = new QToolButton(trimBar_);
        b->setObjectName(QString::fromLatin1(id));
        b->setAutoRaise(true);
        b->setFixedSize(2 * kButtonWidth, kToolButtonHeight);
        b->setIcon(trimGlyph(QString::fromLatin1(label)));
        b->setIconSize(QSize(24, 16));
        const QString command = QString::fromLatin1(id);
        connect(b, &QToolButton::clicked, this, [this, command] { emit commandRequested(command); });
        trims->addWidget(b);
    }
    // The Play Loop button (p.657), lit while a loop plays; its picture is ours.
    auto* loop = new QToolButton(trimBar_);
    loop->setObjectName(QStringLiteral("trim.play_loop"));
    loop->setToolTip(tr("Play Loop"));
    loop->setAutoRaise(true);
    loop->setCheckable(true);
    loop->setFixedSize(2 * kButtonWidth, kToolButtonHeight);
    loop->setIcon(glyph(Glyph::PlayInToOut, QColor(0xc8, 0xc8, 0xc8)));
    connect(loop, &QToolButton::clicked, this, [this, loop] {
        loop->setChecked(isLooping());
        emit commandRequested(QStringLiteral("trim.play_loop"));
    });
    connect(this, &Composer::loopChanged, loop, &QToolButton::setChecked);
    trims->addSpacing(kButtonWidth);
    trims->addWidget(loop);
    trims->addStretch(1);
    trimBar_->hide();
    outer->addWidget(trimBar_);

    // The Effect Preview monitor's toolbar (FX Guide p.76-77), under the monitors in Effect mode.
    effectBar_ = new QWidget(this);
    effectBar_->setObjectName(QStringLiteral("effectBar"));
    auto* fx = new QHBoxLayout(effectBar_);
    fx->setContentsMargins(0, 0, 0, 0);
    fx->setSpacing(2);
    fx->addStretch(1);
    const QColor ink(0xc8, 0xc8, 0xc8);
    struct EffectButton {
        const char* id;
        const char* tip;
        QIcon icon;
        bool enabled;
    };
    const EffectButton effectButtons[] = {
        {"effect.reduce", QT_TR_NOOP("Reduce"), previewIcon(-1, ink), true},
        {"effect.enlarge", QT_TR_NOOP("Enlarge"), previewIcon(1, ink), true},
        {"effect.add_keyframe", QT_TR_NOOP("Add Keyframe"), previewIcon(0, ink), true},
        {"effect.step_backward", QT_TR_NOOP("Step Backward One Frame"), glyph(Glyph::StepBack, ink), true},
        {"effect.step_forward", QT_TR_NOOP("Step Forward One Frame"), glyph(Glyph::StepForward, ink), true},
        {"effect.play", QT_TR_NOOP("Play"), glyph(Glyph::Play, ink), true},
        // Play Preview needs wire frames and Dual Split the frame without its effect; both come later.
        {"effect.play_preview", QT_TR_NOOP("Play Preview"), glyph(Glyph::Play, ink.darker(180)), false},
        {"effect.play_loop", QT_TR_NOOP("Play Loop"), glyph(Glyph::PlayInToOut, ink), true},
        {"effect.dual_split", QT_TR_NOOP("Dual Split"), previewIcon(2, ink), false},
        {"effect.previous_event", QT_TR_NOOP("Go to Previous Event"), glyph(Glyph::PrevEvent, ink), true},
        {"effect.next_event", QT_TR_NOOP("Go to Next Event"), glyph(Glyph::NextEvent, ink), true},
    };
    for (const EffectButton& e : effectButtons) {
        auto* b = new QToolButton(effectBar_);
        b->setObjectName(QString::fromLatin1(e.id));
        b->setToolTip(tr(e.tip));
        b->setAutoRaise(true);
        b->setFixedSize(kButtonWidth + 4, kToolButtonHeight);
        b->setIcon(e.icon);
        b->setEnabled(e.enabled);
        const QString id = QString::fromLatin1(e.id);
        connect(b, &QToolButton::clicked, this, [this, id] { effectButton(id); });
        fx->addWidget(b);
    }
    fx->addStretch(1);
    effectBar_->hide();
    outer->addWidget(effectBar_);
    // The four-frame display's offset counter, centred below the monitors (p.617).
    dragCounter_ = new QLabel(this);
    dragCounter_->setObjectName(QStringLiteral("dragCounter"));
    dragCounter_->setAlignment(Qt::AlignCenter);
    dragCounter_->setFixedHeight(kInfoHeight);
    QPalette dp = dragCounter_->palette();
    dp.setColor(QPalette::WindowText, QColor(kTrimActive));
    dragCounter_->setPalette(dp);
    dragCounter_->hide();
    outer->addWidget(dragCounter_);

    // Playback steps: tick() runs every kTickInterval ms while playing (started by play(), stopped by
    // stop()).
    timer_ = new QTimer(this);
    timer_->setInterval(kTickInterval);
    timer_->setTimerType(Qt::PreciseTimer);
    connect(timer_, &QTimer::timeout, this, &Composer::tick);
    refresh();
}

// The Columns are plain structs, not QObjects; their widgets go with the Composer's children.
Composer::~Composer() {
    delete columns_[0];
    delete columns_[1];
}

Composer::Column& Composer::column(MonitorId monitor) const {
    return *columns_[monitor == MonitorId::Source ? 0 : 1];
}

// Builds one monitor's column, top to bottom: information row, picture, position bar, Trim counter
// (hidden outside Trim mode) and the button rows. The Source column also carries the center duration
// display at the end of its information row.
QWidget* Composer::buildColumn(MonitorId monitor) {
    auto* c = new Column;
    columns_[monitor == MonitorId::Source ? 0 : 1] = c;
    const bool source = monitor == MonitorId::Source;
    c->widget = new QWidget(this);
    c->widget->setObjectName(source ? QStringLiteral("sourceColumn") : QStringLiteral("recordColumn"));

    // Information row: Clip Name menu and tracking display; on the Source
    // side the center duration display follows (p.380, p.384).
    c->clipName = infoBox(c->widget, source ? QStringLiteral("sourceClipName") : QStringLiteral("recordClipName"));
    c->tracking = infoBox(c->widget, source ? QStringLiteral("sourceTracking") : QStringLiteral("recordTracking"));
    // Screen readers (10.3; ours): what the boxes are, as their text is only the clip's name and a timecode.
    c->clipName->setAccessibleName(source ? tr("Source monitor clip name menu") : tr("Record monitor clip name menu"));
    c->tracking->setAccessibleName(source ? tr("Source monitor tracking display") : tr("Record monitor tracking display"));
    c->clipMenu = new QMenu(c->clipName);
    connect(c->clipMenu, &QMenu::aboutToShow, this, [this, monitor] { clipNameMenu(monitor); });
    c->clipName->setMenu(c->clipMenu);
    c->trackingMenu = new QMenu(c->tracking);
    for (model::TrackingFormat f : model::trackingFormats()) {
        QAction* a = c->trackingMenu->addAction(translatedResource("tracking", model::trackingLabel(f)));
        a->setCheckable(true);
        connect(a, &QAction::triggered, this, [this, monitor, f] { setTracking(monitor, f); });
    }
    connect(c->trackingMenu, &QMenu::aboutToShow, this, [this, c, monitor] {
        for (QAction* a : c->trackingMenu->actions()) a->setChecked(a->text() == translatedResource("tracking", model::trackingLabel(tracking(monitor))));
    });
    c->tracking->setMenu(c->trackingMenu);
    auto* info = new QHBoxLayout;
    info->setSpacing(4);
    if (source) {
        info->addWidget(c->clipName, 3);
        info->addWidget(c->tracking, 3);
        info->addWidget(center_);
    } else {
        info->addWidget(c->tracking, 3);
        info->addWidget(c->clipName, 3);
        // In the Effect Preview: "The two boxes above the Effect Preview monitor display the length of
        // the effect in seconds and frames and the current position in the effect's position bar ...
        // These boxes replace the name of the sequence" (FX Guide p.77-78).
        effectLength_ = infoBox(c->widget, QStringLiteral("effectLength"));
        effectPosition_ = infoBox(c->widget, QStringLiteral("effectPosition"));
        effectLength_->setToolTip(tr("Length of effect"));
        effectPosition_->setToolTip(tr("Current position in effect"));
        effectLength_->hide();
        effectPosition_->hide();
        info->addWidget(effectLength_, 1);
        info->addWidget(effectPosition_, 1);
    }

    // The second row of data, above the first (the picture on p.384).
    c->info2 = new QWidget(c->widget);
    c->info2->setObjectName(source ? QStringLiteral("sourceInfo2") : QStringLiteral("recordInfo2"));
    auto* info2 = new QHBoxLayout(c->info2);
    info2->setContentsMargins(0, 0, 0, 0);
    info2->setSpacing(4);
    c->tracking2 = infoBox(c->info2, source ? QStringLiteral("sourceTracking2") : QStringLiteral("recordTracking2"));
    c->trackingMenu2 = new QMenu(c->tracking2);
    for (model::TrackingFormat f : model::trackingFormats()) {
        QAction* a = c->trackingMenu2->addAction(translatedResource("tracking", model::trackingLabel(f)));
        a->setCheckable(true);
        connect(a, &QAction::triggered, this, [this, monitor, f] { setSecondTracking(monitor, f); });
    }
    connect(c->trackingMenu2, &QMenu::aboutToShow, this, [this, c, monitor] {
        for (QAction* a : c->trackingMenu2->actions()) a->setChecked(a->text() == translatedResource("tracking", model::trackingLabel(secondTracking(monitor))));
    });
    c->tracking2->setMenu(c->trackingMenu2);
    // The Fast Menu: the monitor's right-click menu (ours: the guide names "Fast Menu icons" only).
    c->fastMenu = new QToolButton(c->info2);
    c->fastMenu->setObjectName(source ? QStringLiteral("sourceFastMenu") : QStringLiteral("recordFastMenu"));
    c->fastMenu->setAutoRaise(true);
    c->fastMenu->setFixedSize(kInfoHeight + 4, kInfoHeight);
    c->fastMenu->setIcon(glyphIcon(GlyphIcon::FastMenu, QColor(kInfoText)));
    connect(c->fastMenu, &QToolButton::clicked, this, [this, monitor, c] {
        setActiveMonitor(monitor);
        contextMenu()->exec(c->fastMenu->mapToGlobal(QPoint(0, c->fastMenu->height())));
    });
    if (source) {
        c->gangIcon = new QLabel(c->info2);
        c->gangIcon->setObjectName(QStringLiteral("gangIcon"));
        c->gangIcon->setPixmap(glyph(Glyph::Gang, QColor(kInfoText)).pixmap(QSize(16, 16)));
        c->gangIcon->setToolTip(tr("Ganged"));
        c->groupIcon = new QToolButton(c->info2);
        c->groupIcon->setObjectName(QStringLiteral("groupMenuIcon"));
        c->groupIcon->setAutoRaise(true);
        c->groupIcon->setFixedSize(kInfoHeight + 4, kInfoHeight);
        c->groupIcon->setToolTip(tr("Group Menu"));
        c->groupIcon->hide();
        connect(c->groupIcon, &QToolButton::clicked, this, [this, c] {
            QMenu* menu = groupMenu();
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->popup(c->groupIcon->mapToGlobal(QPoint(0, c->groupIcon->height())));
        });
        info2->addWidget(c->fastMenu);
        info2->addWidget(c->groupIcon);
        info2->addWidget(c->gangIcon);
        info2->addStretch(3);
        info2->addWidget(c->tracking2, 3);
        info2->addSpacing(64 + 4); // under the center duration display
    } else {
        info2->addWidget(c->tracking2, 3);
        info2->addStretch(3);
        info2->addWidget(c->fastMenu);
    }
    c->info2->hide();

    c->picture = new MonitorPicture(*this, monitor, c->widget);
    c->bar = new PositionBar(*this, monitor, c->widget);

    // The button rows sit in one widget, which Trim mode hides.
    c->controls = new QWidget(c->widget);
    c->controls->setObjectName(source ? QStringLiteral("sourceControls") : QStringLiteral("recordControls"));
    auto* rows = new QVBoxLayout(c->controls);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(1);
    for (const QList<ButtonSpec>& row : buttonRows(monitor)) {
        auto* rowWidget = new QWidget(c->controls);
        auto* h = new QHBoxLayout(rowWidget);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(0);
        const int r = static_cast<int>(c->rows.size());
        for (int i = 0; i < row.size(); ++i) {
            // A user-selectable button (p.96): the Command Palette maps
            // other commands, or Blank, onto it.
            auto* b = new MappableButton(rowWidget);
            b->setFixedSize(kButtonWidth, kToolButtonHeight);
            b->setIconSize(QSize(16, 16));
            b->setProperty("slot", QPoint(r, i));
            setupButton(monitor, b, layout_[source ? 0 : 1].value(r).value(i));
            connect(b, &MappableButton::commandClicked, this, [this, monitor](const QString& id) {
                setActiveMonitor(monitor);
                if (!perform(id)) emit commandRequested(id);
            });
            connect(b, &MappableButton::commandMapped, this, [this, monitor, b, r, i](const QString& id) {
                layout_[monitor == MonitorId::Source ? 0 : 1][r][i] = id;
                setupButton(monitor, b, id);
                refresh();
                emit buttonsChanged();
            });
            if (i > 0) h->addStretch(1);
            h->addWidget(b);
        }
        rows->addWidget(rowWidget);
        c->rows << rowWidget;
    }
    c->playState = new PlayState(c->controls);

    auto* v = new QVBoxLayout(c->widget);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(3);
    v->addWidget(c->info2);
    v->addLayout(info);
    v->addWidget(c->picture, 1);
    v->addWidget(c->bar);
    // Trim mode: the frame counter of this side of the transition (p.651):
    // the outgoing (A-side) frames on the left, the incoming on the right.
    c->trimCounter = new QToolButton(c->widget);
    c->trimCounter->setObjectName(source ? QStringLiteral("trimCounterA") : QStringLiteral("trimCounterB"));
    c->trimCounter->setFixedHeight(kInfoHeight);
    c->trimCounter->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    c->trimCounter->setAutoRaise(true);
    c->trimCounter->hide();
    connect(c->trimCounter, &QToolButton::clicked, this, [this, source] {
        // Shift-click: both sides, a dual-roller trim.
        const bool both = QApplication::keyboardModifiers() & Qt::ShiftModifier;
        emit trimSideRequested(both ? model::TrimSide::Both : source ? model::TrimSide::A : model::TrimSide::B);
    });
    v->addWidget(c->trimCounter);
    v->addWidget(c->controls);
    if (!source) {
        // Small Trim display (p.648): in place of the Record monitor, the outgoing and incoming frames
        // side by side, each with its frame counter beneath.
        smallTrim_ = new QWidget(c->widget);
        smallTrim_->setObjectName(QStringLiteral("smallTrim"));
        auto* grid = new QGridLayout(smallTrim_);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setSpacing(3);
        for (int i = 0; i < 2; ++i) {
            const bool a = i == 0;
            auto* pic = new MonitorPicture(*this, MonitorId::Record, smallTrim_);
            pic->setObjectName(a ? QStringLiteral("smallTrimA") : QStringLiteral("smallTrimB"));
            pic->setMinimumSize(60, 34);
            pic->setTrimSide(a ? model::TrimSide::A : model::TrimSide::B);
            pic->setAcceptDrops(false);
            grid->addWidget(pic, 0, i);
            auto* counter = new QToolButton(smallTrim_);
            counter->setObjectName(a ? QStringLiteral("smallTrimCounterA") : QStringLiteral("smallTrimCounterB"));
            counter->setFixedHeight(kInfoHeight);
            counter->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            counter->setAutoRaise(true);
            connect(counter, &QToolButton::clicked, this, [this, a] {
                const bool both = QApplication::keyboardModifiers() & Qt::ShiftModifier;
                emit trimSideRequested(both ? model::TrimSide::Both : a ? model::TrimSide::A : model::TrimSide::B);
            });
            grid->addWidget(counter, 1, i);
            smallCounters_ << counter;
        }
        grid->setRowStretch(0, 1);
        smallTrim_->hide();
        v->insertWidget(v->indexOf(c->picture) + 1, smallTrim_, 1);
    }
    return c->widget;
}

// Gives a button slot its command (empty: Blank). Called when the column is built, when a command is
// mapped onto the button and when a saved layout is applied.
void Composer::setupButton(MonitorId monitor, MappableButton* b, const QString& id) {
    Column& c = column(monitor);
    // Forget whatever command this button carried before.
    for (auto it = c.buttons.begin(); it != c.buttons.end();) {
        it = it.value() == b ? c.buttons.erase(it) : std::next(it);
    }
    b->setCommand(id); // Gang shows its state through ButtonMapper (showButtonStates)
    if (id.isEmpty()) {
        // Blank (p.97): does nothing, but takes mapped commands.
        b->setObjectName(QStringLiteral("blankButton"));
        b->setEnabled(true);
        return;
    }
    b->setObjectName(id);
    if (!c.buttons.contains(id)) c.buttons.insert(id, b);
    // A button that was the Play button loses its orange.
    if (id != QLatin1String("play.play") && b->property("proxyMode").toBool()) {
        b->setProperty("proxyMode", false);
        b->setStyleSheet(QString());
    }
    // The Play button's right-click proxy menu (p.509); other commands keep the button's own right-click.
    if (id == QLatin1String("play.play") && !b->property("proxyMenu").toBool()) {
        b->setProperty("proxyMenu", true);
        b->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(b, &QWidget::customContextMenuRequested, this, [this, b](const QPoint& pos) {
            if (b->command() != QLatin1String("play.play")) return;
            std::unique_ptr<QMenu> menu(proxyPlaybackMenu(b));
            menu->exec(b->mapToGlobal(pos));
        });
    }
    if (id == QLatin1String("play.play")) {
        const bool proxy = proxyPlayback_ != model::ProxyPlayback::HighResolutionOnly;
        b->setProperty("proxyMode", proxy);
        b->setStyleSheet(proxy ? QStringLiteral("QToolButton { background: #e0861a; }") : QString());
    }
    // The Record monitor is always ganged (p.495).
    b->setEnabled(!later(id) && !(id == QLatin1String("other.gang") && monitor == MonitorId::Record));
}

// The current command of every slot, in the format described in composer.h.
QJsonObject Composer::buttonLayout() const {
    QJsonObject out;
    for (MonitorId m : {MonitorId::Source, MonitorId::Record}) {
        QJsonArray rows;
        for (const QStringList& row : layout_[m == MonitorId::Source ? 0 : 1]) rows.append(QJsonArray::fromStringList(row));
        out.insert(m == MonitorId::Source ? QStringLiteral("source") : QStringLiteral("record"), rows);
    }
    QJsonArray middle;
    for (const QStringList& row : middleLayout_) middle.append(QJsonArray::fromStringList(row));
    out.insert(QStringLiteral("middle"), middle);
    return out;
}

// The slots as built in, from buttonRows().
QJsonObject Composer::defaultButtonLayout() {
    QJsonObject out;
    for (MonitorId m : {MonitorId::Source, MonitorId::Record}) {
        QJsonArray rows;
        for (const QList<ButtonSpec>& row : buttonRows(m)) {
            QJsonArray ids;
            for (const ButtonSpec& spec : row) ids.append(QString::fromLatin1(spec.command));
            rows.append(ids);
        }
        out.insert(m == MonitorId::Source ? QStringLiteral("source") : QStringLiteral("record"), rows);
    }
    QJsonArray middle;
    for (const QStringList& row : middleDefaults()) middle.append(QJsonArray::fromStringList(row));
    out.insert(QStringLiteral("middle"), middle);
    return out;
}

void Composer::setButtonLayout(const QJsonObject& layout) {
    // Every slot keeps its place; slots the layout does not name have their
    // default command.
    const QJsonObject defaults = defaultButtonLayout();
    for (MonitorId m : {MonitorId::Source, MonitorId::Record}) {
        const QString key = m == MonitorId::Source ? QStringLiteral("source") : QStringLiteral("record");
        const QJsonArray given = layout.value(key).toArray();
        const QJsonArray fallback = defaults.value(key).toArray();
        QList<QStringList>& rows = layout_[m == MonitorId::Source ? 0 : 1];
        rows.clear();
        for (int r = 0; r < fallback.size(); ++r) {
            QStringList row;
            const QJsonArray g = given.at(r).toArray();
            const QJsonArray f = fallback.at(r).toArray();
            for (int i = 0; i < f.size(); ++i) row << (g.at(i).isString() ? g.at(i).toString() : f.at(i).toString());
            rows << row;
        }
        if (!columns_[m == MonitorId::Source ? 0 : 1]) continue;
        for (MappableButton* b : column(m).controls->findChildren<MappableButton*>()) {
            const QPoint slot = b->property("slot").toPoint();
            const QString id = rows.value(slot.x()).value(slot.y());
            if (id != b->command()) setupButton(m, b, id);
        }
    }
    const QJsonArray middle = layout.value(QStringLiteral("middle")).toArray();
    middleLayout_.clear();
    for (int r = 0; r < middleDefaults().size(); ++r) {
        QStringList row;
        for (int i = 0; i < middleDefaults().at(r).size(); ++i) {
            const QJsonValue v = middle.at(r).toArray().at(i);
            row << (v.isString() ? v.toString() : middleDefaults().at(r).at(i));
        }
        middleLayout_ << row;
    }
    if (middle_) {
        for (MappableButton* b : middle_->findChildren<MappableButton*>()) {
            const QPoint slot = b->property("slot").toPoint();
            const QString id = middleLayout_.value(slot.x()).value(slot.y());
            b->setCommand(id);
            b->setObjectName(id.isEmpty() ? QStringLiteral("blankButton") : id);
        }
    }
    refresh();
}

// Shows or hides the information row, the button rows and the center duration display. The button
// rows stay hidden in Trim mode whatever the setting.
void Composer::setDisplay(const Display& display) {
    display_ = display;
    for (MonitorId m : {MonitorId::Source, MonitorId::Record}) {
        Column& c = column(m);
        c.clipName->setVisible(display.infoRow);
        c.tracking->setVisible(display.infoRow);
        for (int i = 0; i < c.rows.size(); ++i) c.rows.at(i)->setVisible(i < display.buttonRows);
        const bool trimHere = trim_.on && (!trim_.small || m == MonitorId::Record);
        c.controls->setVisible(!trimHere && display.buttonRows > 0);
    }
    center_->setVisible(display.infoRow && display.centerDuration);
    applyRows();
    applyEffectPreview();
    refresh();
}

bool Composer::showsSecondRow() const {
    if (!display_.infoRow) return false;
    return display_.twoRows || (display_.flowData && height() >= kFlowHeight);
}

// Shows or hides the second row of data and the middle panel's rows after a setting or a resize.
void Composer::applyRows() {
    const bool second = showsSecondRow();
    for (MonitorId m : {MonitorId::Source, MonitorId::Record}) {
        if (!columns_[m == MonitorId::Source ? 0 : 1]) continue;
        column(m).info2->setVisible(second);
    }
    if (middle_) {
        for (int i = 0; i < middleRows_.size(); ++i) middleRows_.at(i)->setVisible(i < display_.buttonRows);
        middle_->setVisible(display_.middlePanel && display_.buttonRows > 0 && !trim_.on);
    }
}

void Composer::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (display_.flowData) applyRows();
    // The layout gives the pictures their sizes after this event.
    if (resizeToImage_) QTimer::singleShot(0, this, &Composer::fitWindowToImage);
}

void Composer::setResizeToImage(bool on) {
    if (resizeToImage_ == on) return;
    resizeToImage_ = on;
    if (on) QTimer::singleShot(0, this, &Composer::fitWindowToImage);
}

QSize Composer::sizeForImage(QSize current) const {
    // The pictures shown side by side: what is left of each beside or above its picture comes off the window.
    QList<MonitorPicture*> shown;
    for (MonitorId m : {MonitorId::Source, MonitorId::Record}) {
        if (MonitorPicture* p = picture(m); p && p->isVisible() && p->width() > 0 && p->height() > 0) shown << p;
    }
    if (shown.isEmpty()) return current;
    const MonitorPicture* p = shown.first();
    const QRect pic = p->pictureRect();
    const int spareW = p->width() - pic.width();
    const int spareH = p->height() - pic.height();
    if (spareW > 1) return {current.width() - spareW * static_cast<int>(shown.size()), current.height()};
    if (spareH > 1) return {current.width(), current.height() - spareH};
    return current;
}

void Composer::fitWindowToImage() {
    if (!resizeToImage_ || fittingImage_) return;
    QWidget* w = window();
    // A docked Composer: its panel decides its size.
    if (!w || w == this || w->inherits("lumenis::ui::MainWindow")) return;
    const QSize want = sizeForImage(w->size());
    if (want == w->size()) return;
    fittingImage_ = true;
    w->resize(want);
    fittingImage_ = false;
}

void Composer::setSecondTracking(MonitorId monitor, model::TrackingFormat format) {
    (monitor == MonitorId::Source ? sourceTracking2_ : recordTracking2_) = format;
    refresh();
}

model::TrackingFormat Composer::secondTracking(MonitorId monitor) const {
    return monitor == MonitorId::Source ? sourceTracking2_ : recordTracking2_;
}

QString Composer::secondTrackingText(MonitorId monitor) const {
    const model::TrackingFormat f = secondTracking(monitor);
    const QString value = state(monitor).tracking(f);
    if (value.isEmpty()) return {};
    const QString prefix = trackingPrefix(f);
    return prefix.isEmpty() ? value : prefix + QStringLiteral("  ") + value;
}

// The current clip's markers, filtered by the Show Composer Markers and spanned-marker settings.
QList<model::Marker> Composer::shownMarkers(MonitorId monitor) const {
    const model::MonitorState& s = state(monitor);
    if (s.isEmpty() || !display_.markers) return {};
    QList<model::Marker> out = model::markersOf(s.current()->item);
    if (!display_.spannedMarkers) out.removeIf([](const model::Marker& m) { return m.isSpanned(); });
    return out;
}

model::MonitorState& Composer::state(MonitorId monitor) {
    return monitor == MonitorId::Source ? source_ : record_;
}

const model::MonitorState& Composer::state(MonitorId monitor) const {
    return monitor == MonitorId::Source ? source_ : record_;
}

void Composer::setAspectRatio(const Rational& aspect) {
    aspect_ = aspect;
    refresh();
}

// Returns true when there was nothing to commit, false only when the Committer could not place it.
bool Composer::commitSource() {
    const model::LoadedClip* c = source_.current();
    // Only clips from the Source Browser: they are linked and in no bin
    // (Clipboard Contents is in no bin either, and stays so, p.480).
    if (!c || !c->binId.isEmpty() || c->item.link.isEmpty()) return true;
    const QString bin = committer_ ? committer_(c->item) : QString();
    if (bin.isEmpty()) return false;
    source_.setCurrentBin(bin);
    emit changed();
    return true;
}

void Composer::clearUncommitted() {
    const int removed = source_.removeUncommitted() + record_.removeUncommitted();
    if (removed > 0) refresh();
}

QImage Composer::picture(MonitorId monitor, QSize size, bool* offline) const {
    QImage image = pictureAt(monitor, shownFrame(monitor, state(monitor).position()), size, offline);
    // Parked on field 2: that field's lines, each shown twice (p.399).
    if (parkedField(monitor) == 1 && !image.isNull()) image = media::fieldPicture(image, 1, true, media::FieldFill::Duplicate);
    return image;
}

std::int64_t Composer::shownFrame(MonitorId monitor, std::int64_t position) const {
    const model::MonitorState& s = state(monitor);
    if (!isPlaying() || quality_ != VideoQuality::Draft || s.isEmpty()) return position;
    // "Draft Quality plays back at 30 fps" (p.1295): 60 fps clips show every second frame.
    if (s.current()->item.editRate.toDouble() < 49.0) return position;
    return position - position % 2;
}

void Composer::setInterlacedProject(bool interlaced) {
    interlacedProject_ = interlaced;
    if (!interlaced && !fields_.isEmpty()) {
        fields_.clear();
        refresh();
    }
}

QImage Composer::pictureAt(MonitorId monitor, std::int64_t frame, QSize size, bool* offline) const {
    if (offline) *offline = false;
    if (override_) {
        QImage shown = override_(monitor, size);
        if (!shown.isNull()) return shown;
    }
    if (!pictures_ || state(monitor).isEmpty()) return {};
    return pictures_(monitor, frame, size, offline);
}

std::int64_t Composer::trimFrame(model::TrimSide side) const {
    const bool a = side == model::TrimSide::A;
    if (isPlaying() && active_ == MonitorId::Record) {
        const std::int64_t pos = record_.position();
        // The side that plays follows the position; with Dual Image Play both do, the outgoing frame
        // just before the incoming one.
        if (trim_.dualImage || trimPlaySide_ == side) return a ? std::max<std::int64_t>(pos - 1, 0) : pos;
    }
    return a ? trim_.aFrame : trim_.bFrame;
}

void Composer::setTrimPlaySide(model::TrimSide side) {
    trimPlaySide_ = side == model::TrimSide::A ? model::TrimSide::A : model::TrimSide::B;
}

// Loading stops playback and makes the monitor active.
std::optional<model::BinItem> Composer::resolveForSegment(const model::Segment& segment) const {
    auto clip = resolve(segment.binId, segment.clipId);
    if (clip) clip = model::clipForSegment(*clip, segment);
    return clip;
}

void Composer::setAdapterOptions(const Rational& projectRate, bool interlaced, bool blending) {
    projectRate_ = projectRate;
    interlacedProject_ = interlaced;
    adapterBlending_ = blending;
}

model::BinItem Composer::monitorItem(const model::BinItem& item) const {
    // An adapted copy (an edit to the monitor's own) stays as it is.
    if (projectRate_.num() <= 0 || model::isAdapted(item)) return item;
    const auto adapter = model::adapterFor(item, projectRate_, interlacedProject_, adapterBlending_);
    return adapter ? model::adaptedClip(item, *adapter) : item;
}

void Composer::load(MonitorId monitor, const QString& binId, const model::BinItem& item) {
    stop();
    state(monitor).load(binId, monitorItem(loadFilter_ ? loadFilter_(binId, item) : item));
    setActiveMonitor(monitor);
    refresh();
}

void Composer::loadDefault(const QString& binId, const model::BinItem& item) {
    // Sequences to the Record monitor, everything else to the Source monitor.
    load(item.kind == model::BinItemKind::Sequence ? MonitorId::Record : MonitorId::Source, binId, item);
}

void Composer::loadFromBin(MonitorId monitor, const QString& binId, const QStringList& itemIds) {
    if (!resolver_) return;
    for (const QString& id : itemIds) {
        const auto item = resolver_(binId, id);
        if (!item) continue;
        // "Drag the template to the Record monitor" opens it there to be edited (FX Guide p.320).
        if (model::isTitleTemplate(*item)) {
            if (monitor == MonitorId::Record) emit titleTemplateDropped(binId, id);
            continue;
        }
        load(monitor, binId, *item);
    }
}

void Composer::updateItem(const model::BinItem& item) {
    const model::BinItem shown = monitorItem(item);
    const bool source = source_.replaceItem(shown);
    const bool record = record_.replaceItem(shown);
    if (source || record) refresh();
}

void Composer::clear() {
    stop();
    source_ = {};
    record_ = {};
    refresh();
}

void Composer::setActiveMonitor(MonitorId monitor) {
    // A single monitor is always the Record monitor (p.381); so it is in MultiCamera mode, whose "Source monitor
    // controls are disabled" (p.1129).
    if (single_ || multiCamera_) monitor = MonitorId::Record;
    if (active_ == monitor) return;
    active_ = monitor;
    refresh();
}

void Composer::setSingleMonitor(bool single) {
    if (single_ == single) return;
    single_ = single;
    column(MonitorId::Source).widget->setVisible(!single);
    if (single) active_ = MonitorId::Record;
    refresh();
    emit singleMonitorChanged(single);
}

void Composer::setColorFramingDisplay(const ColorFramingDisplay& display) {
    if (display == colorFraming_) return;
    colorFraming_ = display;
    const bool blinking = display.length > 0 && !display.breaks.isEmpty();
    if (blinking && !colorFrameBlinkTimer_) {
        colorFrameBlinkTimer_ = new QTimer(this);
        colorFrameBlinkTimer_->setInterval(500);
        connect(colorFrameBlinkTimer_, &QTimer::timeout, this, [this] {
            colorFrameBlink_ = !colorFrameBlink_;
            if (PositionBar* bar = positionBar(MonitorId::Record)) bar->update();
        });
    }
    if (colorFrameBlinkTimer_) {
        if (blinking && !colorFrameBlinkTimer_->isActive()) colorFrameBlinkTimer_->start();
        if (!blinking) colorFrameBlinkTimer_->stop();
    }
    if (!blinking) colorFrameBlink_ = true;
    for (MonitorId m : {MonitorId::Source, MonitorId::Record}) {
        if (PositionBar* bar = positionBar(m)) bar->update();
    }
    if (trim_.on) {
        for (MonitorPicture* p : findChildren<MonitorPicture*>()) p->update();
    }
}

void Composer::setTrimDisplay(const TrimDisplay& display) {
    // Big Trim display (p.648): both monitors show the transition, the
    // outgoing frames on the left and the incoming on the right, with their
    // frame counters and the Trim buttons; the position bars and button rows
    // give way.
    // Small Trim display keeps the Source monitor with its controls and puts the two trim pictures in
    // place of the Record monitor (p.648); single-monitor view has no Source monitor to keep, so it
    // stays with Big Trim (ours).
    if (!display.on) trimPlaySide_ = model::TrimSide::B;
    trim_ = display;
    const bool small = display.on && display.small && !single_;
    trim_.small = small;
    // "The counter is purple when the side is active" (p.651).
    auto paintCounter = [&](QToolButton* counter, bool a) {
        counter->setText(display.on ? QString::number(a ? display.aFrames : display.bFrames) : QString());
        QPalette pal = counter->palette();
        pal.setColor(QPalette::ButtonText, (a ? display.aActive : display.bActive) ? QColor(kTrimActive) : QColor(kInfoText));
        counter->setPalette(pal);
        counter->setAutoFillBackground(true);
    };
    for (MonitorId m : {MonitorId::Source, MonitorId::Record}) {
        Column& c = column(m);
        const bool trimHere = display.on && (!small || m == MonitorId::Record);
        c.bar->setVisible(!trimHere);
        c.controls->setVisible(!trimHere && display_.buttonRows > 0);
        c.trimCounter->setVisible(trimHere && !small);
        c.picture->setVisible(!(small && m == MonitorId::Record));
        paintCounter(c.trimCounter, m == MonitorId::Source);
    }
    smallTrim_->setVisible(small);
    applyRows();
    for (int i = 0; i < smallCounters_.size(); ++i) paintCounter(smallCounters_.at(i), i == 0);
    column(MonitorId::Source).widget->setVisible(display.on || !single_);
    trimBar_->setVisible(display.on);
    applyEffectPreview();
    refresh();
}

void Composer::setEffectPreview(const EffectPreview& preview) {
    if (preview == effect_) return;
    effect_ = preview;
    if (!effect_.on) {
        zoom_ = 0;
        pan_ = {};
    }
    applyEffectPreview();
    refresh();
}

// The Record column in the Effect Preview: its boxes instead of the sequence's name, the toolbar
// instead of its buttons; otherwise as the display and Trim mode have them.
void Composer::applyEffectPreview() {
    if (!effectBar_) return;
    Column& c = column(MonitorId::Record);
    const bool on = effect_.on;
    c.clipName->setVisible(display_.infoRow && !on);
    effectLength_->setVisible(display_.infoRow && on);
    effectPosition_->setVisible(display_.infoRow && on);
    const bool trimHere = trim_.on;
    c.controls->setVisible(!on && !trimHere && display_.buttonRows > 0);
    effectBar_->setVisible(on && !trimHere);
}

void Composer::setPreviewZoom(int steps) {
    // Ours: from a quarter of the monitor's size to eight times it.
    zoom_ = std::clamp(steps, -2, 3);
    if (zoom_ <= 0) pan_ = {};
    picture(MonitorId::Record)->update();
}

void Composer::panPreview(const QPointF& by) {
    if (zoom_ <= 0) return;
    pan_ += by;
    picture(MonitorId::Record)->update();
}

void Composer::effectButton(const QString& id) {
    const std::int64_t first = effect_.start;
    const std::int64_t last = effect_.start + std::max<std::int64_t>(effect_.length - 1, 0);
    model::MonitorState& rec = state(MonitorId::Record);
    if (id == QLatin1String("effect.reduce") || id == QLatin1String("effect.enlarge")) {
        setPreviewZoom(zoom_ + (id == QLatin1String("effect.enlarge") ? 1 : -1));
    } else if (id == QLatin1String("effect.step_backward") || id == QLatin1String("effect.step_forward")) {
        stop();
        moveTo(MonitorId::Record, std::clamp(rec.position() + (id == QLatin1String("effect.step_forward") ? 1 : -1), first, last));
    } else if (id == QLatin1String("effect.play")) {
        // "Plays the effect from the current position in the effect's position bar. Click again or press
        // the space bar to stop play" (p.77); "Play continues until the end of the effect" (p.55).
        if (isPlaying()) {
            stop();
            return;
        }
        setActiveMonitor(MonitorId::Record);
        if (rec.position() >= last) moveTo(MonitorId::Record, first);
        stopAt_ = last;
        play(1);
    } else if (id == QLatin1String("effect.play_loop")) {
        // "Plays back the current effect repeatedly in a loop" (p.77), from its start (p.55).
        if (isPlaying()) {
            stop();
            return;
        }
        setActiveMonitor(MonitorId::Record);
        playLoop(MonitorId::Record, first, last);
    } else {
        emit effectCommandRequested(id, QApplication::keyboardModifiers() & Qt::AltModifier);
    }
}

void Composer::setViewerBackground(const QColor& color) {
    if (viewerBackground_ == color) return;
    viewerBackground_ = color;
    refresh();
}

QColor Composer::viewerBackground() const {
    return viewerBackground_.isValid() ? viewerBackground_ : QColor(18, 18, 18);
}

void Composer::setDragDisplay(const DragDisplay& display) {
    drag_ = display;
    const bool four = display.on && display.fourFrame;
    dragCounter_->setVisible(four);
    dragCounter_->setText(four ? QString::number(display.offset) : QString());
    refresh();
}

QWidget* Composer::dragCounter() const {
    return dragCounter_;
}

void Composer::setNameFont(const QString& family, int pointSize) {
    for (MonitorId m : {MonitorId::Source, MonitorId::Record}) {
        QToolButton* b = column(m).clipName;
        QFont f = column(m).tracking->font(); // the information row's own font
        if (!family.isEmpty()) f.setFamily(family);
        if (pointSize > 0) f.setPointSize(pointSize);
        b->setFont(f);
    }
}

QFont Composer::nameFont() const {
    return column(MonitorId::Source).clipName->font();
}

QToolButton* Composer::trimCounter(MonitorId monitor) const {
    return column(monitor).trimCounter;
}

void Composer::setTracking(MonitorId monitor, model::TrackingFormat format) {
    (monitor == MonitorId::Source ? sourceTracking_ : recordTracking_) = format;
    refresh();
}

model::TrackingFormat Composer::tracking(MonitorId monitor) const {
    return monitor == MonitorId::Source ? sourceTracking_ : recordTracking_;
}

QString Composer::trackingText(MonitorId monitor) const {
    const model::TrackingFormat f = tracking(monitor);
    const QString value = state(monitor).tracking(f);
    if (value.isEmpty()) return {};
    const QString prefix = trackingPrefix(f);
    return prefix.isEmpty() ? value : prefix + QStringLiteral("  ") + value;
}

QString Composer::centerDuration() const {
    // The IN to OUT duration of the active monitor.
    const model::MonitorState& s = state(active_);
    return s.isEmpty() ? QString() : s.durationText(s.inOutDuration());
}

void Composer::setSourceRecordColors(bool on) {
    colors_ = on;
    refresh();
}

void Composer::setGanged(bool ganged) {
    ganged_ = ganged;
    refresh();
}

// The position is clamped by MonitorState::setPosition. A ganged monitor moves by the same number of
// frames the first one actually moved, not to the same frame.
void Composer::moveTo(MonitorId monitor, std::int64_t frame) {
    model::MonitorState& s = state(monitor);
    const std::int64_t before = s.position();
    // A stopped monitor stays on editing frames (a lower edit timebase, 16.2); playback passes every project frame.
    s.setPosition(speed_ == 0 || monitor != active_ ? s.editFrame(frame) : frame);
    // Ganged monitors move together (p.495).
    if (ganged_) {
        model::MonitorState& other = state(monitor == MonitorId::Source ? MonitorId::Record : MonitorId::Source);
        other.step(s.position() - before);
    }
    refresh();
}

// Starts or changes playback of the active monitor at `speed` times normal (negative: reverse).
// Speed 0, or an empty monitor, stops instead. The stats are reset only when play starts from a stop;
// playStart_ and clock_ restart at every speed change, which is what the play clock counts from.
void Composer::play(int speed) {
    const model::MonitorState& s = state(active_);
    if (s.isEmpty() || speed == 0) {
        stop();
        return;
    }
    // Playing shows whole frames again (field 1, p.399).
    fields_.remove(static_cast<int>(active_));
    if (speed_ == 0) {
        stats_ = {};
        playRanges_.clear();
    }
    if (loop_ && speed != 1) {
        stopAt_.reset();
        endLoop();
    }
    speed_ = speed;
    slow_ = false;
    fraction_ = 0;
    dynamicDirection_ = 0;
    carry_ = 0;
    playStart_ = s.position();
    clock_.restart();
    timer_->start();
    refresh();
    emit playStarted(active_, speed);
}

void Composer::setDynamicPlay(int acceleration, int slowStartPresses) {
    dynamicAcceleration_ = std::clamp(acceleration, 1, 12);
    dynamicSlowStart_ = std::clamp(slowStartPresses, 0, 12);
}

void Composer::playDynamic(int direction, bool slowStart) {
    const model::MonitorState& s = state(active_);
    if (s.isEmpty() || direction == 0) return;
    const int dir = direction > 0 ? 1 : -1;
    int steps = 0;
    if (dynamicDirection_ == dir && isPlaying()) {
        // "A total of 12 steps will double the play speed" (p.402); ours: no faster than 8x (36 steps).
        steps = std::min(dynamicSteps_ + dynamicAcceleration_, 36);
    } else if (slowStart) {
        steps = -dynamicSlowStart_ * dynamicAcceleration_;
    }
    const double multiple = std::pow(2.0, steps / 12.0);
    const double whole = std::round(multiple);
    if (std::abs(multiple - whole) < 1e-9) {
        play(dir * static_cast<int>(whole)); // with sound, as J and L
    } else {
        if (speed_ == 0) {
            stats_ = {};
            playRanges_.clear();
        }
        if (loop_) {
            stopAt_.reset();
            endLoop();
        }
        speed_ = dir;
        slow_ = false;
        fraction_ = multiple;
        carry_ = 0;
        playStart_ = s.position();
        clock_.restart();
        timer_->start();
        refresh();
        emit playStarted(active_, 0); // no sound between whole speeds
    }
    dynamicDirection_ = dir;
    dynamicSteps_ = steps;
}

// ---- Mouse Jog and Mouse Shuttle (8.7d2; p.402-403, p.675)

namespace {

// Feeds the mouse and the keys that end or speed up mouse control to the Composer while it is on.
class MouseControlFilter : public QObject {
public:
    MouseControlFilter(Composer* composer) : QObject(composer), composer_(composer), last_(QCursor::pos()) {}

    bool eventFilter(QObject* watched, QEvent* event) override {
        switch (event->type()) {
        case QEvent::MouseMove: {
            const QPoint at = static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
            const int dx = at.x() - last_.x();
            last_ = at;
            if (dx != 0) composer_->mouseControlMoved(dx);
            return false;
        }
        case QEvent::MouseButtonPress:
            // "To pause shuttling with the mouse: Click the mouse button."
            if (composer_->mouseControl() == Composer::MouseControl::Shuttle) composer_->pauseMouseShuttle();
            return true;
        case QEvent::MouseButtonRelease:
            return true;
        case QEvent::MouseButtonDblClick:
            // "To quit jogging or shuttling with the mouse: Double-click the mouse button or press the space bar."
            composer_->stopMouseControl();
            return true;
        case QEvent::KeyPress: {
            const int key = static_cast<QKeyEvent*>(event)->key();
            if (key == Qt::Key_Space || key == Qt::Key_Escape) {
                composer_->stopMouseControl();
                return true;
            }
            if (key == Qt::Key_L && composer_->mouseControl() == Composer::MouseControl::Shuttle) {
                composer_->shuttleFaster();
                return true;
            }
            return false;
        }
        default:
            return QObject::eventFilter(watched, event);
        }
    }

private:
    Composer* composer_;
    QPoint last_;
};

} // namespace

void Composer::startMouseControl(MouseControl mode) {
    if (mode == MouseControl::None) {
        stopMouseControl();
        return;
    }
    if (state(active_).isEmpty()) return;
    stop();
    mouseControl_ = mode;
    mouseOffset_ = 0;
    showButtonStates();
    if (!mouseFilter_) {
        mouseFilter_ = new MouseControlFilter(this);
        qApp->installEventFilter(mouseFilter_);
    }
}

void Composer::stopMouseControl() {
    if (mouseControl_ == MouseControl::None) return;
    const bool shuttling = mouseControl_ == MouseControl::Shuttle;
    mouseControl_ = MouseControl::None;
    mouseOffset_ = 0;
    showButtonStates();
    if (mouseFilter_) {
        qApp->removeEventFilter(mouseFilter_);
        mouseFilter_->deleteLater();
        mouseFilter_ = nullptr;
    }
    if (shuttling) stop();
}

void Composer::mouseControlMoved(double dx) {
    model::MonitorState& s = state(active_);
    if (mouseControl_ == MouseControl::None || s.isEmpty()) return;
    mouseOffset_ += dx;
    if (mouseControl_ == MouseControl::Jog) {
        // A frame for every kJogPixels; what is left over waits for the next movement.
        const auto frames = static_cast<std::int64_t>(mouseOffset_ / kJogPixels);
        if (frames == 0) return;
        mouseOffset_ -= static_cast<double>(frames) * kJogPixels;
        moveTo(active_, s.position() + frames);
        return;
    }
    // Shuttle: "playback rates using the mouse do not occur at fixed increments. They can vary all the way from 1 to
    // 300 fps" (p.675).
    const int nominal = std::max(1, TimecodeFormat::forRate(s.current()->item.editRate, false).nominalFps);
    const double fps = std::clamp(mouseOffset_ * kShuttleFpsPerPixel, -300.0, 300.0);
    mouseOffset_ = fps / kShuttleFpsPerPixel;
    if (std::abs(fps) < 1.0) {
        stop();
        return;
    }
    playAtMultiple(fps / nominal);
}

void Composer::pauseMouseShuttle() {
    stop();
    mouseOffset_ = 0;
}

void Composer::shuttleFaster() {
    const model::MonitorState& s = state(active_);
    if (mouseControl_ != MouseControl::Shuttle || s.isEmpty()) return;
    // "the playback speeds up to the next normal play rate (30, 60, 90, 150, or 240 fps for NTSC ...)" (p.403).
    const double now = rate();
    int next = kSpeeds[std::size(kSpeeds) - 1];
    for (int sp : kSpeeds) {
        if (sp > now + 1e-9) {
            next = sp;
            break;
        }
    }
    const int nominal = std::max(1, TimecodeFormat::forRate(s.current()->item.editRate, false).nominalFps);
    mouseOffset_ = next * nominal / kShuttleFpsPerPixel;
    play(next);
}

void Composer::playAtMultiple(double multiple) {
    const model::MonitorState& s = state(active_);
    if (s.isEmpty() || multiple == 0) {
        stop();
        return;
    }
    const int dir = multiple > 0 ? 1 : -1;
    const double size = std::abs(multiple);
    const double whole = std::round(size);
    if (std::abs(size - whole) < 1e-9 && whole >= 1) {
        if (speed_ != dir * static_cast<int>(whole) || fraction_ > 0) play(dir * static_cast<int>(whole)); // with sound
        return;
    }
    if (speed_ == 0) {
        stats_ = {};
        playRanges_.clear();
    }
    if (loop_) {
        stopAt_.reset();
        endLoop();
    }
    const bool restart = speed_ != dir || fraction_ == 0;
    speed_ = dir;
    slow_ = false;
    fraction_ = size;
    if (restart) {
        carry_ = 0;
        playStart_ = s.position();
        clock_.restart();
        timer_->start();
        refresh();
        emit playStarted(active_, 0); // no sound between whole speeds
    }
}

double Composer::rate() const {
    if (speed_ == 0) return 0;
    if (fraction_ > 0) return speed_ * fraction_;
    if (slow_) {
        const model::MonitorState& s = state(active_);
        const int nominal = s.isEmpty() ? 25 : TimecodeFormat::forRate(s.current()->item.editRate, false).nominalFps;
        return speed_ * static_cast<double>(slowFps(nominal)) / std::max(nominal, 1);
    }
    return speed_;
}

// Slow play runs on the wall clock, without sound: playStarted() says speed 0 so none is started.
void Composer::playSlow(int direction) {
    const model::MonitorState& s = state(active_);
    if (s.isEmpty() || direction == 0) {
        stop();
        return;
    }
    if (speed_ == 0) {
        stats_ = {};
        playRanges_.clear();
    }
    if (loop_) {
        stopAt_.reset();
        endLoop();
    }
    speed_ = direction > 0 ? 1 : -1;
    slow_ = true;
    fraction_ = 0;
    dynamicDirection_ = 0;
    carry_ = 0;
    playStart_ = s.position();
    clock_.restart();
    timer_->start();
    refresh();
    emit playStarted(active_, 0);
}

int Composer::slowFps(int nominalFps) {
    if (nominalFps <= 0) return 6;
    if (nominalFps % 30 == 0) return 8 * nominalFps / 30;
    if (nominalFps % 25 == 0) return 6 * nominalFps / 25;
    if (nominalFps % 24 == 0) return 6 * nominalFps / 24;
    return std::max(1, (nominalFps + 2) / 4);
}

Composer::PlayDisplay Composer::playDisplay() const {
    PlayDisplay d;
    if (speed_ == 0) return d;
    const model::MonitorState& s = state(active_);
    const int nominal = s.isEmpty() ? 25 : TimecodeFormat::forRate(s.current()->item.editRate, false).nominalFps;
    d.fps = slow_          ? slowFps(nominal)
            : fraction_ > 0 ? static_cast<int>(std::lround(nominal * fraction_))
                            : nominal * std::abs(speed_);
    d.kind = speed_ < 0                               ? PlayDisplay::Kind::Reverse
             : speed_ == 1 && !slow_ && fraction_ == 0 ? PlayDisplay::Kind::Normal
                                      : PlayDisplay::Kind::Forward;
    return d;
}

// Stops playback and forgets a Play In to Out end point; emits playStopped() only if it was playing.
void Composer::notePlayback(std::int64_t start, std::int64_t length, bool dropped) {
    for (auto it = playRanges_.rbegin(); it != playRanges_.rend(); ++it) {
        if (it->dropped != dropped) continue;
        if (start <= it->start + it->length && start + length >= it->start) {
            const std::int64_t end = std::max(it->start + it->length, start + length);
            it->start = std::min(it->start, start);
            it->length = end - it->start;
            return;
        }
        break;
    }
    playRanges_.append({start, length, dropped});
}

void Composer::setEditTimebase(const Rational& projectRate, int step) {
    for (MonitorId m : {MonitorId::Source, MonitorId::Record}) {
        model::MonitorState& s = state(m);
        s.setEditTimebase(projectRate, step);
        s.setPosition(s.editFrame(s.position()));
    }
    refresh();
}

void Composer::stop() {
    endLoop();
    if (!startingLoopClip_) endClipLoop();
    if (speed_ == 0 && !timer_->isActive()) return;
    emit playbackDifficulties(active_, playRanges_);
    stopAt_.reset();
    returnTo_.reset();
    speed_ = 0;
    slow_ = false;
    fraction_ = 0;
    dynamicDirection_ = 0;
    timer_->stop();
    // Play stops on an editing frame (16.2).
    model::MonitorState& stopped = state(active_);
    stopped.setPosition(stopped.editFrame(stopped.position()));
    refresh();
    emit playStopped();
}

void Composer::playOnce(MonitorId monitor, std::int64_t start, std::int64_t end, std::optional<std::int64_t> returnTo) {
    const model::MonitorState& s = state(monitor);
    if (s.isEmpty() || end < start) return;
    stop();
    setActiveMonitor(monitor);
    moveTo(monitor, start);
    stopAt_ = end;
    play(1);
    returnTo_ = returnTo;
}

void Composer::setCorrectionMode(bool on) {
    if (on == correctionMode_) return;
    correctionMode_ = on;
    monitorArea_->setVisible(!on);
    correctionMonitors_->setVisible(on);
    if (on) setActiveMonitor(MonitorId::Record);
    refresh();
}

void Composer::playLoop(MonitorId monitor, std::int64_t start, std::int64_t end) {
    const model::MonitorState& s = state(monitor);
    if (s.isEmpty() || end < start) return;
    stop();
    setActiveMonitor(monitor);
    moveTo(monitor, start);
    stopAt_ = end;
    play(1);
    loop_ = start;
    emit loopChanged(true);
}

void Composer::playLoop(MonitorId monitor, LoopResolver range, int pauseMs) {
    const std::optional<LoopRange> first = range ? range() : std::nullopt;
    if (!first) return;
    playLoop(monitor, first->start, first->end);
    if (!loop_) return;
    loopRange_ = std::move(range);
    loopPauseMs_ = std::max(0, pauseMs);
}

bool Composer::isLoopPaused() const {
    return loopPause_ && loopPause_->isActive();
}

void Composer::endLoop() {
    if (!loop_) return;
    loop_.reset();
    loopRange_ = {};
    loopPauseMs_ = 0;
    if (loopPause_) loopPause_->stop();
    emit loopChanged(false);
}

void Composer::playClipLoop(const QList<LoopClip>& clips, bool whole) {
    stop();
    if (clips.isEmpty()) return;
    clipLoop_ = clips;
    clipLoopWhole_ = whole;
    qApp->installEventFilter(this);
    startLoopClip(0);
}

void Composer::stepClipLoop(int delta) {
    if (clipLoop_.isEmpty()) return;
    const auto n = static_cast<int>(clipLoop_.size());
    startLoopClip(((clipLoopIndex_ + delta) % n + n) % n);
}

// Loads the clip into the Source monitor and plays its IN to OUT (or all of it); reachedEnd() goes on
// to the next.
void Composer::startLoopClip(int index) {
    clipLoopIndex_ = index;
    const LoopClip& c = clipLoop_.at(index);
    startingLoopClip_ = true;
    load(MonitorId::Source, c.binId, c.item);
    model::MonitorState& s = state(MonitorId::Source);
    const std::int64_t last = std::max<std::int64_t>(s.duration() - 1, 0);
    const std::int64_t from = clipLoopWhole_ ? 0 : s.in().value_or(0);
    const std::int64_t to = clipLoopWhole_ ? last : s.out().value_or(last);
    moveTo(MonitorId::Source, from);
    stopAt_ = to;
    play(1);
    startingLoopClip_ = false;
}

void Composer::endClipLoop() {
    if (clipLoop_.isEmpty()) return;
    clipLoop_.clear();
    qApp->removeEventFilter(this);
}

bool Composer::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress && !clipLoop_.isEmpty()) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) {
            stepClipLoop(key->key() == Qt::Key_Backtab || (key->modifiers() & Qt::ShiftModifier) ? -1 : 1);
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

// The next pass starts like play(1) from the loop's start, so the sound restarts there. In a clip
// loop the next clip starts.
void Composer::reachedEnd() {
    if (!clipLoop_.isEmpty()) {
        startLoopClip((clipLoopIndex_ + 1) % static_cast<int>(clipLoop_.size()));
        return;
    }
    if (!loop_) {
        const std::optional<std::int64_t> back = returnTo_;
        stop();
        if (back) moveTo(active_, *back);
        return;
    }
    // Trim mode's Play Loop: the Intermission holds the last frame before the next pass (p.1223).
    if (loopPauseMs_ > 0) {
        if (!loopPause_) {
            loopPause_ = new QTimer(this);
            loopPause_->setSingleShot(true);
            connect(loopPause_, &QTimer::timeout, this, [this] {
                if (!loop_) return;
                timer_->start();
                nextLoopPass();
            });
        }
        timer_->stop();
        loopPause_->start(loopPauseMs_);
        return;
    }
    nextLoopPass();
}

// Starts the next pass of a loop from its (re-resolved) start.
void Composer::nextLoopPass() {
    if (loopRange_) {
        if (const std::optional<LoopRange> r = loopRange_()) {
            loop_ = r->start;
            stopAt_ = r->end;
        }
    }
    moveTo(active_, *loop_);
    carry_ = 0;
    playStart_ = *loop_;
    clock_.restart();
    emit playStarted(active_, speed_);
}

// One playback step, run by timer_. Moves the active monitor to where the sound (or the wall clock)
// says it should be, stops at the end (or the OUT of Play In to Out, or the start when playing
// backward) and counts shown and dropped frames.
void Composer::tick() {
    const qint64 ms = clock_.restart();
    const std::int64_t before = state(active_).position();
    const int speed = speed_;
    // Up to three times normal speed the sound sets the pace (A/V sync,
    // smooth audio scrub p.675); faster, or with no sound, the wall clock
    // does.
    std::optional<double> played;
    if (!slow_ && fraction_ == 0 && std::abs(speed_) <= 3 && playClock_) played = playClock_();
    // The play clock gives seconds of program played since playStart_ (negative going backward). The
    // picture only ever moves in the direction of play, so a clock that lags a tick holds the frame.
    if (played) {
        model::MonitorState& s = state(active_);
        const auto target = playStart_ + static_cast<std::int64_t>(*played * framesPerSecond(s));
        const std::int64_t end = stopAt_.value_or(s.lastPosition());
        if (speed_ > 0 && target >= end) {
            moveTo(active_, end);
            reachedEnd();
        } else if (speed_ < 0 && target <= 0) {
            moveTo(active_, 0);
            stop();
        } else if ((speed_ > 0 && target > s.position()) || (speed_ < 0 && target < s.position())) {
            moveTo(active_, target);
        }
    } else {
        advance(ms);
    }
    // Frames shown and skipped: a tick moves |speed| frames on time; more
    // means the picture fell behind (the real-time gate, ROADMAP 2.5).
    const std::int64_t after = state(active_).position();
    const std::int64_t moved = std::abs(after - before);
    if (moved > 0 && speed != 0) {
        ++stats_.shown;
        const std::int64_t skipped = std::max<std::int64_t>(0, moved - std::abs(speed));
        stats_.dropped += skipped;
        // The frames passed over without being shown, between the last shown and this one.
        if (skipped > 0) notePlayback(speed > 0 ? before + std::abs(speed) : after + 1, skipped, true);
        // A step well over a frame period late: shown, but with difficulty.
        const double period = 1000.0 / std::max(framesPerSecond(state(active_)), 1.0);
        if (skipped == 0 && !slow_ && fraction_ == 0 && static_cast<double>(ms) > period * 1.5) notePlayback(after, 1, false);
    }
}

void Composer::setVideoQuality(VideoQuality quality) {
    if (fullQualityOnly_) quality = VideoQuality::Full;
    if (quality_ == quality) return;
    quality_ = quality;
    refresh();
    emit videoQualityChanged(quality);
}

void Composer::setProxyPlayback(model::ProxyPlayback mode) {
    if (proxyPlayback_ == mode) return;
    proxyPlayback_ = mode;
    showProxyPlayback();
    refresh();
    emit proxyPlaybackChanged(mode);
}

QMenu* Composer::proxyPlaybackMenu(QWidget* parent) {
    auto* menu = new QMenu(parent);
    menu->setObjectName(QStringLiteral("proxyPlaybackMenu"));
    for (const auto mode : {model::ProxyPlayback::HighResolutionOnly, model::ProxyPlayback::ProxyPreferred,
                            model::ProxyPlayback::HighResolutionPreferred}) {
        QAction* a = menu->addAction(tr(qPrintable(model::proxyPlaybackText(mode))));
        a->setCheckable(true);
        a->setChecked(proxyPlayback_ == mode);
        connect(a, &QAction::triggered, this, [this, mode] { setProxyPlayback(mode); });
    }
    return menu;
}

void Composer::showProxyPlayback() {
    const bool proxy = proxyPlayback_ != model::ProxyPlayback::HighResolutionOnly;
    for (MonitorId m : {MonitorId::Source, MonitorId::Record}) {
        if (QToolButton* b = column(m).buttons.value(QStringLiteral("play.play"))) {
            b->setProperty("proxyMode", proxy);
            b->setStyleSheet(proxy ? QStringLiteral("QToolButton { background: #e0861a; }") : QString());
        }
    }
}

void Composer::setFullQualityOnly(bool on) {
    fullQualityOnly_ = on;
    if (on) setVideoQuality(VideoQuality::Full);
}

void Composer::setHighQualityScaling(bool on) {
    smoothScaling_ = on;
    refresh();
}

double Composer::qualityScale() const {
    switch (quality_) {
    case VideoQuality::Full: return 1.0;
    case VideoQuality::Draft: return 0.5;
    case VideoQuality::Best: return 0.25;
    }
    return 1.0;
}

// Wall-clock playback: `ms` milliseconds at the current speed, keeping the fraction of a frame in
// carry_ for the next call. Reaching the end (or the Play In to Out end) or the start stops play.
void Composer::advance(qint64 ms) {
    if (speed_ == 0) return;
    model::MonitorState& s = state(active_);
    const double rate = slow_            ? static_cast<double>(playDisplay().fps) * (speed_ > 0 ? 1.0 : -1.0)
                        : fraction_ > 0 ? framesPerSecond(s) * fraction_ * speed_
                                        : framesPerSecond(s) * speed_;
    carry_ += static_cast<double>(ms) * rate / 1000.0;
    const auto frames = static_cast<std::int64_t>(carry_);
    carry_ -= static_cast<double>(frames);
    if (frames == 0) return;
    const std::int64_t target = s.position() + frames;
    const std::int64_t end = stopAt_.value_or(s.lastPosition());
    if (target >= end || target <= 0) {
        moveTo(active_, std::clamp<std::int64_t>(target, 0, end));
        if (target >= end) {
            reachedEnd();
        } else {
            stop();
        }
        return;
    }
    moveTo(active_, target);
}

// The commands perform() carries out itself. MainWindow::installPanelHandlers routes each of them to
// perform(); every other button or key leaves as commandRequested().
bool Composer::handles(const QString& id) {
    static const QStringList ids{
        QStringLiteral("play.play"),
        QStringLiteral("play.play_reverse"),
        QStringLiteral("play.pause"),
        QStringLiteral("play.play_forward"),
        QStringLiteral("play.dynamic_play_forward"),
        QStringLiteral("play.dynamic_play_reverse"),
        QStringLiteral("play.mouse_jog"),
        QStringLiteral("play.mouse_shuttle"),
        QStringLiteral("play.play_in_to_out"),
        QStringLiteral("move.step_backward_10_frames"),
        QStringLiteral("move.step_forward_10_frames"),
        QStringLiteral("move.step_backward_one_frame"),
        QStringLiteral("move.step_forward_one_frame"),
        QStringLiteral("move.step_backward_one_field"),
        QStringLiteral("move.step_forward_one_field"),
        QStringLiteral("move.go_to_start"),
        QStringLiteral("move.go_to_end"),
        QStringLiteral("move.go_to_previous_event"),
        QStringLiteral("move.go_to_next_event"),
        QStringLiteral("edit.mark_in"),
        QStringLiteral("edit.mark_out"),
        QStringLiteral("edit.mark_clip"),
        QStringLiteral("edit.clear_in_mark"),
        QStringLiteral("edit.clear_out_mark"),
        QStringLiteral("edit.clear_both_marks"),
        QStringLiteral("edit.go_to_in_point"),
        QStringLiteral("edit.go_to_out_point"),
        QStringLiteral("edit.audio_mark_in"),
        QStringLiteral("edit.audio_mark_out"),
        QStringLiteral("move.go_to_audio_mark_in"),
        QStringLiteral("move.go_to_audio_mark_out"),
        QStringLiteral("other.gang"),
        QStringLiteral("composer.show_single_dual_monitor"),
        QStringLiteral("cc.dual_split"),
        QStringLiteral("cc.reference_current"),
    };
    return ids.contains(id);
}

// Runs one of the commands in handles() on the active monitor, then refreshes and emits performed().
// The play commands change speed; the move and mark commands stop playback first.
bool Composer::perform(const QString& id) {
    if (!handles(id)) return false;
    const MonitorId m = active_;
    model::MonitorState& s = state(m);
    // The marks before, so a command that changes them is an undo step (marksEdited).
    const model::ClipMarks marksBefore = s.marks();
    const QString markedItem = s.isEmpty() ? QString() : s.current()->item.id;
    const bool progressive = !s.isEmpty() && TimecodeFormat::forRate(s.current()->item.editRate, false).nominalFps == 24;
    // 10 frames, or 8 in 24-frame formats (p.398).
    const std::int64_t big = progressive ? 8 : 10;
    auto nextSpeed = [this](int sign) {
        // Pressing again plays faster: 1, 2, 3, 5, 8 times (p.400).
        if (speed_ == 0 || (speed_ > 0) != (sign > 0)) return sign;
        const int current = std::abs(speed_);
        for (int sp : kSpeeds) {
            if (sp > current) return sign * sp;
        }
        return sign * kSpeeds[std::size(kSpeeds) - 1];
    };
    if (id == QLatin1String("cc.dual_split") || id == QLatin1String("cc.reference_current")) {
        // Color Correction mode's monitor commands (p.591-592), on its active monitor.
        if (!correctionMode_) return true;
        const int active = correctionMonitors_->activeMonitor();
        if (id == QLatin1String("cc.dual_split")) correctionMonitors_->setDualSplit(active, !correctionMonitors_->dualSplit(active));
        else correctionMonitors_->referenceCurrent();
        return true;
    }
    if (id == QLatin1String("composer.show_single_dual_monitor")) {
        setSingleMonitor(!single_);
    } else if (id == QLatin1String("other.gang")) {
        if (m == MonitorId::Source || single_) setGanged(!ganged_);
    } else if (id == QLatin1String("play.play")) {
        // Start and stop playback (p.400).
        if (isPlaying()) {
            stop();
        } else {
            play(1);
        }
    } else if (id == QLatin1String("play.play_forward")) {
        play(nextSpeed(1));
    } else if (id == QLatin1String("play.play_reverse")) {
        play(nextSpeed(-1));
    } else if (id == QLatin1String("play.dynamic_play_forward") || id == QLatin1String("play.dynamic_play_reverse")) {
        // "If you press Alt ... while you tap the Dynamic Play keys, start play starts at a lower
        // speed" (p.402).
        playDynamic(id.endsWith(QLatin1String("forward")) ? 1 : -1, QApplication::keyboardModifiers() & Qt::AltModifier);
    } else if (id == QLatin1String("play.mouse_jog") || id == QLatin1String("play.mouse_shuttle")) {
        // The Mouse Jog and Mouse Shuttle buttons, N and ; (p.402).
        startMouseControl(id == QLatin1String("play.mouse_jog") ? MouseControl::Jog : MouseControl::Shuttle);
    } else if (id == QLatin1String("play.pause")) {
        stop();
    } else if (id == QLatin1String("play.play_in_to_out")) {
        if (s.isEmpty()) return true;
        moveTo(m, s.markedStart());
        stopAt_ = s.markedEnd();
        play(1);
    } else {
        stop();
        // Moves and marks; positions are clamped by MonitorState.
        if (id == QLatin1String("move.step_forward_one_field") || id == QLatin1String("move.step_backward_one_field")) {
            // "Click the Step Forward One Field button or the Step Backward One Field button ... to view each field of a
            // frame" (p.399); not in progressive projects, which beep (p.1295).
            if (!interlacedProject_ || s.isEmpty()) {
                QApplication::beep();
            } else {
                const bool forward = id.endsWith(QLatin1String("forward_one_field"));
                const int field = parkedField(m);
                if (forward && field == 0) {
                    fields_.insert(static_cast<int>(m), 1);
                } else if (forward) {
                    if (s.position() < s.lastPosition()) {
                        fields_.insert(static_cast<int>(m), 0);
                        moveTo(m, s.position() + 1);
                    }
                } else if (field == 1) {
                    fields_.insert(static_cast<int>(m), 0);
                } else if (s.position() > 0) {
                    fields_.insert(static_cast<int>(m), 1);
                    moveTo(m, s.position() - 1);
                }
            }
        } else if (id == QLatin1String("move.step_backward_one_frame")) {
            // One editing frame: two project frames with a lower edit timebase (16.2).
            moveTo(m, s.editFrame(s.position()) - s.editStep());
        } else if (id == QLatin1String("move.step_forward_one_frame")) {
            moveTo(m, s.editFrame(s.position()) + s.editStep());
        } else if (id == QLatin1String("move.step_backward_10_frames")) {
            moveTo(m, s.editFrame(s.position()) - big * s.editStep());
        } else if (id == QLatin1String("move.step_forward_10_frames")) {
            moveTo(m, s.editFrame(s.position()) + big * s.editStep());
        } else if (id == QLatin1String("move.go_to_start")) {
            moveTo(m, 0);
        } else if (id == QLatin1String("move.go_to_end")) {
            moveTo(m, s.lastPosition());
        } else if (id == QLatin1String("move.go_to_previous_event")) {
            // The previous edit on the selected tracks (p.398); a clip's
            // only events are its start and end.
            std::int64_t to = 0;
            for (std::int64_t e : stops(m)) {
                if (e < s.position()) to = e;
            }
            moveTo(m, to);
        } else if (id == QLatin1String("move.go_to_next_event")) {
            // The first stop after the position; the end when there is none.
            std::int64_t to = s.lastPosition();
            for (std::int64_t e : stops(m)) {
                if (e > s.position()) {
                    to = std::min(e, to);
                    break;
                }
            }
            moveTo(m, to);
        } else if (id == QLatin1String("edit.mark_in")) {
            s.markIn(); // "mark an IN point and stop playback" (p.405)
        } else if (id == QLatin1String("edit.mark_out")) {
            s.markOut();
        } else if (id == QLatin1String("edit.mark_clip")) {
            // The entire clip, or in a sequence the segment under the
            // position on the selected tracks (p.407).
            const std::int64_t at = s.position();
            std::int64_t from = 0;
            std::int64_t to = std::max<std::int64_t>(s.duration() - 1, 0);
            for (std::int64_t e : events(m)) {
                if (e <= at) {
                    from = e;
                } else {
                    to = std::min(to, e - 1);
                    break;
                }
            }
            // A MarkResolver's range, when it gives one, wins over the segment under the position.
            if (const auto range = marks_ ? marks_(m) : std::nullopt) {
                from = range->first;
                to = range->second;
            }
            // Mark IN and OUT through the position, then put the position back.
            if (!s.isEmpty() && from <= to) {
                s.setPosition(from);
                s.markIn();
                s.setPosition(to);
                s.markOut();
                s.setPosition(at);
            }
        } else if (id.startsWith(QLatin1String("edit.clear_")) && (QApplication::keyboardModifiers() & Qt::ShiftModifier)) {
            // "To remove audio IN and OUT points: Shift+click the Clear IN Mark, Clear OUT Mark, or Clear Both Marks
            // button" (p.411).
            if (id != QLatin1String("edit.clear_out_mark")) s.clearAudioIn();
            if (id != QLatin1String("edit.clear_in_mark")) s.clearAudioOut();
        } else if (id == QLatin1String("edit.clear_in_mark")) {
            s.clearIn();
        } else if (id == QLatin1String("edit.clear_out_mark")) {
            s.clearOut();
        } else if (id == QLatin1String("edit.clear_both_marks")) {
            s.clearBoth();
        } else if (id == QLatin1String("edit.audio_mark_in")) {
            // The Audio Mark buttons (p.411), from the Edit tab.
            s.markAudioIn();
        } else if (id == QLatin1String("edit.audio_mark_out")) {
            s.markAudioOut();
        } else if (id == QLatin1String("move.go_to_audio_mark_in")) {
            // Go to Audio Mark IN/OUT (the Move tab's picture, p.96), as Go to IN and Go to OUT.
            if (s.audioIn()) moveTo(m, *s.audioIn());
        } else if (id == QLatin1String("move.go_to_audio_mark_out")) {
            if (s.audioOut()) moveTo(m, *s.audioOut());
        } else if (id == QLatin1String("edit.go_to_in_point")) {
            if (s.in()) moveTo(m, *s.in());
        } else if (id == QLatin1String("edit.go_to_out_point")) {
            if (s.out()) moveTo(m, *s.out());
        }
    }
    if (!markedItem.isEmpty() && s.current() && s.current()->item.id == markedItem && !(s.marks() == marksBefore)) {
        // The Undo/Redo List names the step as the command is named (commands.json).
        static const QHash<QString, QString> names{
            {QStringLiteral("edit.mark_in"), QStringLiteral("Mark IN")},
            {QStringLiteral("edit.mark_out"), QStringLiteral("Mark OUT")},
            {QStringLiteral("edit.mark_clip"), QStringLiteral("Mark Clip")},
            {QStringLiteral("edit.clear_in_mark"), QStringLiteral("Clear IN Mark")},
            {QStringLiteral("edit.clear_out_mark"), QStringLiteral("Clear OUT Mark")},
            {QStringLiteral("edit.clear_both_marks"), QStringLiteral("Clear Both Marks")},
            {QStringLiteral("edit.audio_mark_in"), QStringLiteral("Audio Mark IN")},
            {QStringLiteral("edit.audio_mark_out"), QStringLiteral("Audio Mark OUT")},
        };
        const QString name = names.value(id);
        model::MarkChange change{m == MonitorId::Record, markedItem, marksBefore, s.marks()};
        emit marksEdited(change, name.isEmpty() ? QString() : translatedResource("commands", name));
    }
    refresh();
    emit performed(id);
    return true;
}

bool Composer::restoreMarks(const model::MarkChange& change, bool before) {
    model::MonitorState& s = state(change.record ? MonitorId::Record : MonitorId::Source);
    if (!s.setMarks(change.itemId, before ? change.before : change.after)) return false;
    refresh();
    emit changed();
    return true;
}

// Keys reach the Composer when it has focus: K is tracked for K+J / K+L, and every other key is
// looked up in the Keyboard settings (KeyResolver) and run as a command.
bool Composer::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride) {
        if (OverlayInput* input = overlayInput(); input && input->overlayWantsKey(static_cast<QKeyEvent*>(event))) {
            event->accept();
            return true;
        }
    }
    return QWidget::event(event);
}

void Composer::keyPressEvent(QKeyEvent* event) {
    if (OverlayInput* input = overlayInput(); input && input->overlayKey(event)) return;
    if ((event->modifiers() & Qt::KeypadModifier) && keypadPressed(event->key())) return;
    if (event->isAutoRepeat() && event->key() == Qt::Key_K) return;
    if (event->key() == Qt::Key_K) kHeld_ = true;
    // Holding K and tapping J or L steps one frame; holding both plays slowly (p.401): the key's
    // repeat, which starts once it has been held a moment, starts slow play.
    if (kHeld_ && (event->key() == Qt::Key_J || event->key() == Qt::Key_L)) {
        const int direction = event->key() == Qt::Key_J ? -1 : 1;
        if (!event->isAutoRepeat()) {
            if (kStep_ && kStep_(direction)) return;
            perform(direction < 0 ? QStringLiteral("move.step_backward_one_frame") : QStringLiteral("move.step_forward_one_frame"));
        } else if (!slow_ || speed_ != direction) {
            playSlow(direction);
        }
        return;
    }
    if (keys_) {
        const QString id = keys_(QKeySequence(event->keyCombination()));
        if (!id.isEmpty()) {
            // Commands that are not the Composer's (Splice-in, ...) go to
            // whoever handles them.
            if (!perform(id)) emit commandRequested(id);
            return;
        }
    }
    QWidget::keyPressEvent(event);
}

void Composer::keyReleaseEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_K && !event->isAutoRepeat()) kHeld_ = false;
    // Letting go of L or J (or K) ends slow play.
    if (slow_ && !event->isAutoRepeat() &&
        (event->key() == Qt::Key_K || event->key() == Qt::Key_J || event->key() == Qt::Key_L)) {
        stop();
    }
    QWidget::keyReleaseEvent(event);
}

// Rebuilt each time the Clip Name menu is about to show, so it reads the Alt key held at that moment.
QMenu* Composer::clipNameMenu(MonitorId monitor) {
    // Loaded clips, alphabetically (load order with Alt), then Clear Monitor
    // and Clear Menu (p.394-395).
    QMenu* menu = column(monitor).clipMenu;
    menu->clear();
    const bool loadOrder = QApplication::keyboardModifiers() & Qt::AltModifier;
    const QStringList names = state(monitor).menuNames(loadOrder);
    for (int i = 0; i < names.size(); ++i) {
        connect(menu->addAction(names.at(i)), &QAction::triggered, this, [this, monitor, i, loadOrder] {
            stop();
            state(monitor).select(i, loadOrder);
            setActiveMonitor(monitor);
            refresh();
        });
    }
    if (!names.isEmpty()) menu->addSeparator();
    // "Click above the Source monitor, and select Load Filler from the Clip Name menu" (p.462).
    if (monitor == MonitorId::Source) {
        connect(menu->addAction(tr("Load Filler")), &QAction::triggered, this,
                [this] { emit commandRequested(QStringLiteral("composer.load_filler")); });
    }
    QAction* clearMonitor = menu->addAction(tr("Clear Monitor"));
    QAction* clearMenu = menu->addAction(tr("Clear Menu"));
    clearMonitor->setEnabled(!state(monitor).isEmpty());
    clearMenu->setEnabled(state(monitor).loadedCount() > 0);
    connect(clearMonitor, &QAction::triggered, this, [this, monitor] {
        stop();
        state(monitor).clearMonitor();
        refresh();
    });
    connect(clearMenu, &QAction::triggered, this, [this, monitor] {
        state(monitor).clearMenu();
        refresh();
    });
    return menu;
}

// A new menu each time, deleted when it closes; the caller shows it with exec().
QMenu* Composer::contextMenu() {
    // Right-click in a monitor (p.381).
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    QAction* single = menu->addAction(tr("Show Single/Dual Monitor"));
    connect(single, &QAction::triggered, this, [this] { perform(QStringLiteral("composer.show_single_dual_monitor")); });
    // "Right click in the Composer monitor and select Resize Monitor to Image" (p.381).
    QAction* resize = menu->addAction(tr("Resize Monitor to Image"));
    resize->setObjectName(QStringLiteral("resizeMonitorToImage"));
    resize->setCheckable(true);
    resize->setChecked(resizeToImage_);
    connect(resize, &QAction::triggered, this, [this] { emit commandRequested(QStringLiteral("composer.resize_monitor_to_image")); });
    // The Markers window (p.420).
    QAction* markers = menu->addAction(tr("Markers Window"));
    connect(markers, &QAction::triggered, this, [this] { emit commandRequested(QStringLiteral("tools.markers")); });
    // The Clipboard into the Source monitor (p.480).
    QAction* clipboard = menu->addAction(tr("Clipboard Contents"));
    connect(clipboard, &QAction::triggered, this, [this] { emit commandRequested(QStringLiteral("edit.clipboard_contents")); });
    // "Right clicking on the clip in the Source monitor, selecting Source Settings" (p.316; 8.5b1): the loaded clip's.
    const model::LoadedClip* source = state(MonitorId::Source).current();
    if (source && (source->item.kind == model::BinItemKind::MasterClip || source->item.kind == model::BinItemKind::Subclip)) {
        QAction* settings = menu->addAction(tr("Source Settings"));
        settings->setObjectName(QStringLiteral("sourceSettings"));
        connect(settings, &QAction::triggered, this, [this] { emit commandRequested(QStringLiteral("bin.source_settings")); });
    }
    return menu;
}

QMenu* Composer::contextMenu(MonitorId monitor) {
    QMenu* menu = contextMenu();
    // "With a sequence loaded in a monitor, right-click the monitor and select Sequence Report" (p.369; 9.2c).
    if (const model::LoadedClip* loaded = state(monitor).current(); loaded && loaded->item.kind == model::BinItemKind::Sequence) {
        QAction* report = menu->addAction(tr("Sequence Report"));
        report->setObjectName(QStringLiteral("sequenceReport"));
        connect(report, &QAction::triggered, this, [this, monitor] {
            setActiveMonitor(monitor);
            emit commandRequested(QStringLiteral("composer.sequence_report"));
        });
    }
    // Spot to Timecode "can be accessed by right-clicking in a bin or the Source monitor" (2026.12 guide p.497): the Source
    // monitor's clip within its marks; "Or right-click in the Record Monitor and choose Spot to Timecode" (What's New
    // 2026.12 p.15): the bin's selected clips, into the sequence there.
    if (monitor == MonitorId::Source || monitor == MonitorId::Record) {
        QAction* spot = menu->addAction(tr("Spot to Timecode"));
        spot->setObjectName(QStringLiteral("spotToTimecode"));
        const bool source = monitor == MonitorId::Source;
        spot->setEnabled(!state(monitor).isEmpty() || !source);
        connect(spot, &QAction::triggered, this, [this, source] {
            emit commandRequested(source ? QStringLiteral("composer.spot_to_timecode") : QStringLiteral("bin.spot_to_timecode"));
        });
    }
    // Show Captions (p.983), a choice of each monitor's.
    QAction* captions = menu->addAction(tr("Show Captions"));
    captions->setObjectName(QStringLiteral("showCaptions"));
    captions->setCheckable(true);
    captions->setChecked(showsCaptions(monitor));
    connect(captions, &QAction::toggled, this, [this, monitor](bool on) { setShowCaptions(monitor, on); });
    // "Right-click in the source or record viewer and select Target Mask" (p.552), with the four choices.
    QMenu* target = menu->addMenu(tr("Target Mask"));
    target->setObjectName(QStringLiteral("targetMask"));
    auto* masks = new QActionGroup(target);
    const QStringList labels = model::targetMaskLabels();
    for (int i = 0; i < labels.size(); ++i) {
        const auto mask = static_cast<model::TargetMask>(i);
        QAction* a = target->addAction(labels.at(i));
        a->setObjectName(model::targetMaskValue(mask));
        a->setCheckable(true);
        a->setChecked(mask == targetMask(monitor));
        masks->addAction(a);
        connect(a, &QAction::triggered, this, [this, monitor, mask] { setTargetMask(monitor, mask); });
    }
    // "Right-click in the desired viewer (source /record), select Display Color Space, and choose from the list" (p.544).
    QMenu* display = menu->addMenu(tr("Display Color Space"));
    display->setObjectName(QStringLiteral("displayColorSpace"));
    auto* group = new QActionGroup(display);
    for (const QString& space : media::displayColorSpaces()) {
        QAction* a = display->addAction(space);
        a->setObjectName(space);
        a->setCheckable(true);
        // ACESproxy is for ACES projects (p.559, p.1161).
        if (space == QLatin1String("ACESproxy")) a->setEnabled(projectColorSpace_.contains(QLatin1String("ACES")));
        a->setChecked(space == displayColorSpace(monitor));
        group->addAction(a);
        connect(a, &QAction::triggered, this, [this, monitor, space] { setDisplayColorSpace(monitor, space); });
    }
    if (monitor == MonitorId::Record) {
        // "right click in the Record Monitor and select Update Group"; "Right click in the Record Monitor and choose
        // Create Group" (p.1126).
        const model::LoadedClip* rec = state(MonitorId::Record).current();
        const bool sequence = rec && rec->item.kind == model::BinItemKind::Sequence;
        QAction* update = menu->addAction(tr("Update Group"));
        update->setObjectName(QStringLiteral("updateGroup"));
        update->setEnabled(sequence && model::Sequence::fromItem(rec->item).editedGroup().size() == 2);
        connect(update, &QAction::triggered, this, [this] { emit commandRequested(QStringLiteral("composer.update_group")); });
        QAction* create = menu->addAction(tr("Create Group"));
        create->setObjectName(QStringLiteral("createGroup"));
        create->setEnabled(sequence);
        connect(create, &QAction::triggered, this, [this] { emit commandRequested(QStringLiteral("composer.create_group")); });
    }
    return menu;
}

void Composer::setGroupSplit(int split) {
    split = split == 4 || split == 9 ? split : 1;
    // Pressing a split's button again goes back to Full-Monitor display (p.1128).
    groupSplit_ = split == groupSplit_ ? 1 : split;
    groupBank_ = 0;
    splitCells_.clear();
    showButtonStates();
    if (MonitorPicture* w = picture(MonitorId::Source)) w->update();
}

void Composer::swapCamBank(int angles) {
    if (angles < 0) {
        const model::LoadedClip* loaded = state(MonitorId::Source).current();
        const auto group = loaded ? model::groupOf(loaded->item) : std::nullopt;
        angles = group ? static_cast<int>(group->angles.size()) : 0;
    }
    if (angles <= 0 || groupSplit_ <= 1) return;
    const int banks = std::max(1, (angles + groupSplit_ - 1) / groupSplit_);
    groupBank_ = (groupBank_ + 1) % banks;
    splitCells_.clear();
    if (MonitorPicture* w = picture(MonitorId::Source)) w->update();
}

void Composer::setAudioFollowVideo(bool on) {
    audioFollowVideo_ = on;
    refresh();
}

QMenu* Composer::groupMenu() {
    auto* menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("groupMenu"));
    // Audio Follow Video first, then each track's section, as the guide's picture shows (p.1133).
    QAction* follow = menu->addAction(tr("Audio Follow Video"));
    follow->setObjectName(QStringLiteral("audioFollowVideo"));
    follow->setCheckable(true);
    follow->setChecked(audioFollowVideo_);
    connect(follow, &QAction::toggled, this, &Composer::setAudioFollowVideo);
    if (const auto info = groupMenu_ ? groupMenu_() : std::nullopt) {
        for (const GroupMenuSection& section : info->sections) {
            QAction* title = menu->addAction(QStringLiteral("=== %1 ===").arg(section.track));
            title->setEnabled(false);
            for (const int i : section.angles) {
                if (i < 0 || i >= info->angles.size()) continue;
                QAction* a = menu->addAction(info->angles[i]);
                a->setObjectName(QStringLiteral("%1:%2").arg(section.track).arg(i));
                a->setCheckable(true);
                a->setChecked(i == section.shown);
                connect(a, &QAction::triggered, this, [this, track = section.track, i] {
                    if (chooseAngle_) chooseAngle_(track, i);
                });
            }
        }
    }
    return menu;
}

void Composer::setSplitCell(int place, int shows) {
    splitCells_.insert(place, shows);
    if (MonitorPicture* w = picture(MonitorId::Source)) w->update();
}

void Composer::setMultiCameraMode(bool on) {
    if (multiCamera_ == on) return;
    multiCamera_ = on;
    if (on) {
        if (groupSplit_ <= 1) groupSplit_ = 4;
        groupBank_ = 0;
        active_ = MonitorId::Record;
    }
    refresh();
}

QString Composer::displayColorSpace(MonitorId monitor) const {
    const QString& chosen = displaySpace_[monitor == MonitorId::Record ? 1 : 0];
    // Until one is chosen, Project: the setting's default (p.1161).
    return chosen.isEmpty() ? media::displayColorSpaces().constFirst() : chosen;
}

void Composer::setDisplayColorSpace(MonitorId monitor, const QString& space) {
    if (!media::displayColorSpaces().contains(space)) return;
    displaySpace_[monitor == MonitorId::Record ? 1 : 0] = space;
    if (MonitorPicture* w = picture(monitor)) w->update();
}

void Composer::setProjectColorSpace(const QString& space) {
    projectColorSpace_ = space;
    for (MonitorId m : {MonitorId::Source, MonitorId::Record}) {
        if (MonitorPicture* w = picture(m)) w->update();
    }
}

void Composer::setMaskMargins(const model::MaskMargins& margins) {
    maskMargins_ = margins;
    for (MonitorId m : {MonitorId::Source, MonitorId::Record}) {
        if (MonitorPicture* w = picture(m)) w->update();
    }
}

void Composer::setTargetMask(MonitorId monitor, model::TargetMask mask) {
    targetMask_[monitor == MonitorId::Record ? 1 : 0] = mask;
    if (MonitorPicture* w = picture(monitor)) w->update();
}

void Composer::setOutputColorSpace(const QString& space) {
    outputColorSpace_ = space;
    for (MonitorId m : {MonitorId::Source, MonitorId::Record}) {
        if (MonitorPicture* w = picture(m)) w->update();
    }
}

QImage Composer::displayed(MonitorId monitor, const QImage& image) const {
    QString display = displayColorSpace(monitor);
    // In ACES projects Project shows the working space as the Output Color Space (ours).
    if (display == QLatin1String("Project") && !outputColorSpace_.isEmpty() && projectColorSpace_.contains(QLatin1String("ACES"))) {
        display = outputColorSpace_;
    }
    return media::toDisplayColorSpace(image, projectColorSpace_, display);
}

bool Composer::showsCaptions(MonitorId monitor) const {
    return showCaptions_[monitor == MonitorId::Record ? 1 : 0];
}

void Composer::setShowCaptions(MonitorId monitor, bool on) {
    showCaptions_[monitor == MonitorId::Record ? 1 : 0] = on;
    if (MonitorPicture* w = picture(monitor)) w->update();
}

std::optional<model::CaptionScreen> Composer::shownCaption(MonitorId monitor) const {
    const model::MonitorState& s = state(monitor);
    if (!showsCaptions(monitor) || !captions_ || s.isEmpty()) return std::nullopt;
    return captions_(monitor, s.position());
}

QToolButton* Composer::button(MonitorId monitor, const QString& commandId) const {
    return column(monitor).buttons.value(commandId);
}

QToolButton* Composer::clipNameButton(MonitorId monitor) const {
    return column(monitor).clipName;
}

QToolButton* Composer::trackingButton(MonitorId monitor) const {
    return column(monitor).tracking;
}

PositionBar* Composer::positionBar(MonitorId monitor) const {
    return column(monitor).bar;
}

MonitorPicture* Composer::picture(MonitorId monitor) const {
    return column(monitor).picture;
}

std::optional<QColor> Composer::colorAt(MonitorId monitor, const QPointF& fraction) const {
    if (fraction.x() < 0.0 || fraction.y() < 0.0 || fraction.x() > 1.0 || fraction.y() > 1.0) return std::nullopt;
    // The picture at a size of our own (480 wide, the project's aspect): enough for a pick, quick to make.
    const Rational a = aspectRatio();
    const double ratio = a.num() > 0 && a.den() > 0 ? static_cast<double>(a.num()) / static_cast<double>(a.den()) : 16.0 / 9.0;
    const QSize size(480, std::max(1, static_cast<int>(std::lround(480 / ratio))));
    const QImage image = picture(monitor, size);
    if (image.isNull()) return std::nullopt;
    const int x = std::clamp(static_cast<int>(fraction.x() * image.width()), 0, image.width() - 1);
    const int y = std::clamp(static_cast<int>(fraction.y() * image.height()), 0, image.height() - 1);
    return image.pixelColor(x, y);
}

std::optional<QColor> Composer::colorAtScreen(const QPoint& global) const {
    for (MonitorId m : {MonitorId::Record, MonitorId::Source}) {
        MonitorPicture* w = picture(m);
        if (!w || !w->isVisible()) continue;
        const QPoint local = w->mapFromGlobal(global);
        if (!w->rect().contains(local)) continue;
        const QRectF pic = w->pictureRect();
        if (pic.width() <= 0.0 || pic.height() <= 0.0) return std::nullopt;
        return colorAt(m, QPointF((local.x() - pic.left()) / pic.width(), (local.y() - pic.top()) / pic.height()));
    }
    return std::nullopt;
}

// Brings every widget up to date with the monitor states (clip names, tracking, Gang button, picture,
// bars, center duration) and emits changed(). Most setters end here, so changed() fires often:
// listeners (the Timeline, digital audio scrub in MainWindow) must be cheap.
// The Composer's modes on every button carrying them (ButtonMapper::setOn): Gang (p.495), Quad and
// Nine Split (p.1128), Mouse Jog and Mouse Shuttle while they follow the mouse.
void Composer::showButtonStates() {
    ButtonMapper& mapper = ButtonMapper::instance();
    mapper.setOn(QStringLiteral("other.gang"), ganged_);
    mapper.setOn(QStringLiteral("mcam.quad_split"), groupSplit_ == 4);
    mapper.setOn(QStringLiteral("mcam.nine_split"), groupSplit_ == 9);
    mapper.setOn(QStringLiteral("play.mouse_jog"), mouseControl_ == MouseControl::Jog);
    mapper.setOn(QStringLiteral("play.mouse_shuttle"), mouseControl_ == MouseControl::Shuttle);
}

void Composer::refresh() {
    showButtonStates();
    if (correctionMode_) correctionMonitors_->refresh();
    for (MonitorId m : {MonitorId::Source, MonitorId::Record}) {
        if (!columns_[m == MonitorId::Source ? 0 : 1]) continue;
        Column& c = column(m);
        const model::LoadedClip* clip = state(m).current();
        c.clipName->setText(clip ? clip->item.name + QStringLiteral("  ") : QString());
        c.tracking->setText(trackingText(m));
        c.tracking2->setText(secondTrackingText(m));
        if (c.gangIcon) c.gangIcon->setVisible(ganged_);
        if (c.groupIcon) {
            c.groupIcon->setVisible(groupMenu_ && groupMenu_().has_value());
            // "The Group Menu icon changes to green when you select the Audio Follow Video option" (p.1133).
            c.groupIcon->setIcon(glyphIcon(GlyphIcon::Group, audioFollowVideo_ ? QColor(80, 200, 80) : QColor(kInfoText)));
        }
        // The playing monitor's Play button shows how it plays.
        QToolButton* playButton = c.buttons.value(QStringLiteral("play.play"));
        if (playButton && m == active_ && isPlaying() && playButton->isVisible()) {
            c.playState->place(QRect(playButton->mapTo(c.controls, QPoint(0, 0)), playButton->size()), playDisplay());
        } else {
            c.playState->hide();
        }
        c.picture->update();
        c.bar->update();
        if (smallTrim_) smallTrim_->update();
    }
    if (center_) center_->setText(centerDuration());
    if (effect_.on && effectLength_) {
        // Seconds and frames (p.77): "5:07" in the picture on p.76.
        const model::LoadedClip* rec = state(MonitorId::Record).current();
        const std::int64_t fps = rec ? std::max(TimecodeFormat::forRate(rec->item.editRate, false).nominalFps, 1) : 30;
        auto text = [fps](std::int64_t frames) {
            return QStringLiteral("%1:%2").arg(frames / fps).arg(frames % fps, 2, 10, QLatin1Char('0'));
        };
        effectLength_->setText(text(effect_.length));
        effectPosition_->setText(text(std::clamp<std::int64_t>(state(MonitorId::Record).position() - effect_.start, 0, effect_.length)));
    }
    emit changed();
}

// Without a stop resolver, Go to Previous/Next Event stop at the events.
QList<std::int64_t> Composer::stops(MonitorId monitor) const {
    return stops_ ? stops_(monitor) : events(monitor);
}

// Without an event resolver, a clip's only events are its start and its end (duration).
QList<std::int64_t> Composer::events(MonitorId monitor) const {
    if (events_) return events_(monitor);
    const model::MonitorState& s = state(monitor);
    return {0, s.duration()};
}

} // namespace lumenis::ui
