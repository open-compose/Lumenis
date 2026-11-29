#pragma once

#include "lumenis/ui/command_registry.h"

#include <QHash>
#include <QIcon>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QToolButton>

#include <functional>

class QAction;
class QMimeData;

namespace lumenis::ui {

class MappableButton;

// Button mapping with the Command Palette (guide p.96-99). The mode is
// chosen at the bottom of the Command Palette:
// * Button to Button: drag a button from the palette onto a button of a
//   Tool palette or the Composer;
// * Active Palette: clicking a palette button runs its command;
// * Menu to Button: click a target button, then choose a menu command.
// One application-wide instance; the Command Palette sets its mode and every
// MappableButton consults it on click and paint.
class ButtonMapper : public QObject {
    Q_OBJECT

public:
    enum class Mode { ButtonToButton, Active, MenuToButton };

    // The application-wide mapper.
    static ButtonMapper& instance();
    // The drag MIME type that carries a command id (UTF-8).
    static QString mimeType() { return QStringLiteral("application/x-cutthulhu-command"); }
    // The drag data for a command ("" is the Blank button, p.97). The caller
    // owns the result (normally it passes it to QDrag).
    static QMimeData* mimeFor(const QString& commandId);

    Mode mode() const { return mode_; }
    // Changes the mode, clears any Menu to Button target and emits
    // modeChanged; does nothing if the mode is unchanged.
    void setMode(Mode mode);

    // Commands' texts, for initials and tooltips.
    void setRegistry(CommandRegistry* registry);
    CommandRegistry* registry() const { return registry_; }
    // The command's menu text; "Blank" for "", and the id itself when there
    // is no registry or the command has no text.
    QString text(const QString& commandId) const;

    // Menu to Button: the button waiting for a menu command.
    MappableButton* target() const { return target_; }
    // Sets (nullptr clears) the target; the old and new buttons repaint and
    // targetChanged is emitted.
    void setTarget(MappableButton* button);
    // Maps a chosen menu command to the target, clears the target and emits
    // the button's commandMapped; false without one.
    bool mapMenuCommand(const QString& commandId);

    // A command whose buttons carry an orange mark in their corner while a mode of it is on (the
    // Overwrite button during Sync Point editing, p.496).
    void setMarked(const QString& commandId, bool on);
    bool isMarked(const QString& commandId) const { return marked_.contains(commandId); }

    // The on/off state of a command that is a mode or a switch, which every button carrying the
    // command shows as pressed or not (an editor's report, 2026-11-29: a Digital Audio Scrub button
    // under a monitor looked the same on and off). The window that holds the state calls setOn
    // whenever it changes: the Timeline for its mode and Smart Tool buttons, the Composer for Gang,
    // the splits and Mouse Jog/Shuttle. A command whose QAction is checkable needs no call: its
    // buttons follow the action's check mark. Emits statesChanged when the state changes.
    void setOn(const QString& commandId, bool on);
    // Whether setOn was ever called for the command.
    bool hasState(const QString& commandId) const { return states_.contains(commandId); }
    // The command's state: setOn's, else its checkable action's check mark, else false.
    bool isOn(const QString& commandId) const;
    // Whether the command's buttons show a state: setOn was called for it, or its action is checkable.
    bool showsState(const QString& commandId) const;

    // Command pictures changed (a workspace button's name): every button
    // shows its command's picture again.
    void refreshIcons() { emit iconsChanged(); }

signals:
    void modeChanged(Mode mode);
    // The Menu to Button target was set or cleared.
    void targetChanged();
    // Emitted by refreshIcons(); every MappableButton reloads its icon.
    void iconsChanged();
    // setMarked() changed a command's mark; buttons repaint.
    void marksChanged();
    // setOn() changed a command's state, or the registry changed; buttons show it again.
    void statesChanged();

private:
    Mode mode_ = Mode::ButtonToButton;
    QPointer<CommandRegistry> registry_; // cleared when it goes
    QPointer<MappableButton> target_;
    QSet<QString> marked_;
    QHash<QString, bool> states_;
};

// A command's button picture: one registered by the window that draws it
// (the Composer's and Timeline's own buttons), otherwise the command's
// initials, as a mapped menu command shows them (p.98-99).
// registerCommandIcon replaces any earlier picture for the command; buttons
// already showing it update only after ButtonMapper::refreshIcons().
void registerCommandIcon(const QString& commandId, const QIcon& icon);
// The registered picture, else a 32 px initials picture; a null icon for "".
QIcon commandIcon(const QString& commandId);
// A picture of a few letters (initials, a workspace button's label).
QIcon labelIcon(const QString& text, bool italic = false);
// "Load Filler" -> "LF": the first letter or digit of each word (words split
// at white space and '/'), upper-cased, at most three.
QString commandInitials(const QString& text);

// A user-selectable button (p.96): a command, or Blank. It takes commands
// dropped from the Command Palette, and in Menu to Button mode a click picks
// it as the target instead of running it.
class MappableButton : public QToolButton {
    Q_OBJECT

public:
    explicit MappableButton(QWidget* parent = nullptr);

    // The mapped command id; "" is Blank.
    const QString& command() const { return command_; }
    // Shows the command (its picture and name); "" is Blank. Does not emit
    // commandMapped; that is only for the user's own mapping.
    void setCommand(const QString& commandId);
    bool isBlank() const { return command_.isEmpty(); }

signals:
    // The user mapped a command (or Blank) to this button.
    void commandMapped(const QString& commandId);
    // Clicked with a command, outside Menu to Button mode.
    void commandClicked(const QString& commandId);

protected:
    // A button showing its command's state does not change it itself: the click runs the command and
    // the state comes back through ButtonMapper, so a refused command leaves the button as it was.
    void nextCheckState() override;
    void mousePressEvent(QMouseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    // Shows the command's state (ButtonMapper::isOn) as pressed or not, and follows its action.
    void showState();

    QString command_;
    QMetaObject::Connection actionToggled_;
    QMetaObject::Connection actionChanged_;
    QPointer<QAction> action_;
};

} // namespace lumenis::ui
