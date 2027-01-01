#pragma once

#include "lumenis/model/project_store.h"
#include "lumenis/ui/settings.h"

#include <QDialog>
#include <QToolButton>
#include <QTreeWidget>
#include <QWidget>

#include <functional>
#include <optional>

class QComboBox;
class QFormLayout;
class QLineEdit;
class QMenu;
class QTabWidget;

class QDialogButtonBox;

namespace lumenis::ui {

class TargetSettingsDialog;

// A setting's dialog box, made from its options (guide ch.33): check
// boxes, number boxes, menus and radio buttons, on tabs when the setting
// has several. Options not available yet are shown dimmed.
// SettingsList::openEntry() shows it; it does not change the entry itself.
// The Set Multichannel Audio window of the Link setting's Link Options tab (Editing Guide p.330-332): "Click the format
// buttons to select one of the following audio track formats for each pair of source channels: Mono, Stereo", up to
// 64 channels. "You must map source audio channels in mono or stereo pairs." Its result is the mapping as the Track
// Formats column writes it (model::trackFormatsText: the stereo pairs; the others mono).
class MultichannelMapDialog : public QDialog {
    Q_OBJECT

public:
    static constexpr int kChannels = 64;
    MultichannelMapDialog(const QString& trackFormats, QWidget* parent = nullptr);
    QString trackFormats() const;
    // The pair starting at channel `first` (1, 3, 5 ...) as stereo or mono.
    void setStereo(int first, bool stereo);

private:
    QList<QToolButton*> pairs_;
};

class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    // `kind` must outlive the dialog (normally it is SettingsSchema::builtIn()'s).
    // Controls start from `entry`'s values, or the defaults where it has none.
    SettingsDialog(const SettingKind& kind, const model::SettingEntry& entry, QWidget* parent = nullptr);

    // Read-only values for "info" options (General settings' Project
    // Format, p.1192).
    void setInfo(const QString& key, const QString& text);
    // The entry's values with the dialog's changes. Options not available
    // yet and "info" options keep what the entry had; a timecode that does
    // not parse at the edit rate becomes the option's default.
    QJsonObject values() const;
    // The project's edit rate, for checking timecodes (default 30 fps, when
    // no project is open). Written with ';' a timecode is drop-frame.
    void setEditRate(const Rational& rate) { editRate_ = rate; }
    // The editor of an option: a QCheckBox, QSpinBox, QComboBox, QLineEdit
    // or, for radio buttons, the QGroupBox (or QWidget) holding them.
    QWidget* editor(const QString& key) const;
    // The tabs, or nullptr when the setting has only one.
    QTabWidget* tabs() const { return tabs_; }

    // The Export Settings dialog box opened from the Export As dialog's Options (p.869-870): "To save your settings in
    // the existing settings file, click Save. To create a new settings file, click Save As. The Save Export Setting
    // dialog box opens. Type a name in the Setting Name text box, and click OK." Replaces OK with Save and adds Save
    // As, which asks for the name ("Save <kind> Setting", "Setting Name") and accepts the dialog with it.
    void useSaveButtons();
    // Save As with the name, as if typed (tests): accepts the dialog. An empty name does nothing.
    void saveAs(const QString& name);
    // The name given to Save As; empty when the dialog was closed with Save.
    const QString& saveAsName() const { return saveAsName_; }

signals:
    // A "button" option was clicked (its key: Transcript's manageSpeakers, p.445).
    void buttonClicked(const QString& key);

private:
    // Apply to All (applyToAll options): the menus `sources` (one tab's) copied to the menus of their kind on every tab.
    void applyToAll(const QStringList& sources);
    static bool sameKind(const SettingOption& option, const QString& applies);
    // The Single/Dual Drives Mode buttons (driveMode options) and the drive menus they show and keep in step.
    void connectDriveModes();

    QDialogButtonBox* buttons_ = nullptr;
    QString saveAsName_;
    const SettingKind& kind_;
    QJsonObject values_;
    QHash<QString, QWidget*> editors_;
    QTabWidget* tabs_ = nullptr;
    Rational editRate_{30};
};

// The Settings list of one scope (p.1136-1141): one row per setting, its
// versions under it when it has several, each with a check box for the
// active one; Setting and Name columns. Double-click a setting to open its
// dialog, or its Name to name it. Settings are dragged between lists to
// copy them. The list edits Settings::file(scope) directly, commits after
// each change and rebuilds itself on Settings::changed.
class SettingsList : public QTreeWidget {
    Q_OBJECT

public:
    // Item data on the Setting column: the entry's index in the file. A
    // group row (a kind with several versions) has none.
    static constexpr int kEntryRole = Qt::UserRole + 1;
    static constexpr int kSettingColumn = 0;
    static constexpr int kNameColumn = 1;
    // The drag MIME type: {"settings": [...]} as a settings file writes it.
    static QString mimeType() { return QStringLiteral("application/x-cutthulhu-settings"); }

    SettingsList(Settings& settings, model::SettingsScope scope, QWidget* parent = nullptr);
    model::SettingsScope scope() const { return scope_; }

    // Rebuilds the rows from the file, keeping expanded groups and the
    // selection.
    void refresh();
    // Entries (indices into the file) of the selected rows, ascending.
    QList<int> selectedEntries() const;
    // The row of an entry, or nullptr.
    QTreeWidgetItem* itemFor(int entry) const;
    // Selects exactly these entries' rows, expanding their groups.
    void selectEntries(const QList<int>& entries);

    // Edit > Duplicate (p.1138).
    void duplicateSelection();
    // Edit > Delete or the Delete key (p.1140). In Project and User settings
    // a kind left with no version gets a default one again.
    void deleteSelection();
    // Restore to Default (p.1140): Copy & Restore keeps a copy first.
    enum class Restore { Ask, Restore, CopyAndRestore };
    // Ask shows a message box with both choices and Cancel.
    void restoreSelection(Restore how = Restore::Ask);
    // Makes the entry the active version of its kind; out-of-range is ignored.
    void setActive(int entry);
    // Sets the entry's custom name (trimmed); out-of-range is ignored.
    void rename(int entry, const QString& name);
    // Copies settings dropped from another list (p.1141). Into Project or
    // User settings, `replace` replaces the active versions; otherwise they
    // are added. Kinds that do not belong in this scope are skipped.
    // Returns how many were copied.
    int copyIn(const QList<model::SettingEntry>& entries, bool replace);
    // Opens a setting's dialog; true if it was changed. A setting that opens
    // a tool is made active and emits toolRequested instead (returns false).
    bool openEntry(int entry);
    // A new Duplicate / Delete / Restore to Default menu for the selection,
    // parented to the list; the caller shows it.
    QMenu* contextMenu();

    // The dialog openEntry() shows, for tests: called with it before exec.
    std::function<void(SettingsDialog&)> dialogHook;
    // The project format, for General settings.
    QString projectFormat;
    // The project's edit rate, for the dialogs' timecodes; none without a
    // project (SettingsDialog::setEditRate).
    std::optional<Rational> projectEditRate;

signals:
    // The user changed the file from this list (after the commit).
    void edited();
    // A setting that opens a tool was opened (the Tool Palette).
    void toolRequested(const QString& tool);

protected:
    QStringList mimeTypes() const override;
    QMimeData* mimeData(const QList<QTreeWidgetItem*>& items) const override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    model::SettingsFile& file() const { return settings_.file(scope_); }
    // Saves the scope's file (Settings::commit) and emits edited.
    void commit();
    // True for drag data in mimeType().
    bool accepts(const QMimeData* mime) const;

    Settings& settings_;
    model::SettingsScope scope_;
    bool filling_ = false; // refresh() is rebuilding the rows: ignore itemChanged
};

// File > Settings (p.1136): the Format, Project, User and Site tabs. The
// User tab has the User Profile menu (p.1143-1145). A tool window that
// MainWindow::showSettings() creates once and keeps.
class SettingsWindow : public QWidget {
    Q_OBJECT

public:
    // In tab order.
    enum class Tab { Format, Project, User, Site };

    SettingsWindow(Settings& settings, QWidget* parent = nullptr);

    // Fills the Format tab from the open project; nullopt when none is open,
    // which also disables the Project tab.
    void setProject(const std::optional<model::ProjectEntry>& project);
    void showTab(Tab tab);
    Tab currentTab() const;
    // The list of a scope's tab.
    SettingsList* list(model::SettingsScope scope) const;
    // The list on the current tab, if it has one.
    SettingsList* currentList() const;
    // The User Profile menu: the profiles, then Create, Update and Reveal.
    QComboBox* userProfiles() const { return profiles_; }
    QFormLayout* formatForm() const { return format_; }
    // The Format tab's Mask Margins button (p.551): opens the Target Settings dialog; for tests the hook gets the dialog
    // and returns whether it was accepted.
    void openMaskMargins();
    void setMaskDialogHook(std::function<bool(TargetSettingsDialog&)> hook) { maskHook_ = std::move(hook); }

    // The User Profile menu's commands. selectUser loads another profile's
    // settings; false if `name` is empty or already the user.
    bool selectUser(const QString& name);
    // Creates a profile and switches to it. False when settings are kept in
    // memory only, or (after a warning box) when the profile cannot be made.
    bool createUser(const QString& name);
    // Rebuilds the three lists and the User Profile menu.
    void refresh();

signals:
    // A setting that opens a tool was opened (the Tool Palette, p.392).
    void toolRequested(const QString& tool);
    // The Format tab's Proxy was changed (p.527: "click Proxy and choose the appropriate setting"; 8.5e2): 0, 4 or 16.
    void proxyChanged(int mode);
    // The Format tab's Edit timebase (p.1289-1290; 16.2): true for half the project's rate.
    void editTimebaseChanged(bool lower);
    // The Target Settings dialog's OK or Apply (p.551; 8.5e3).
    void maskMarginsChanged(const lumenis::model::MaskMargins& margins);
    // The Format tab's Output Color Space in ACES projects (p.559; 8.5e4b2).
    void outputColorSpaceChanged(const QString& space);
    // The Format tab's Project Type changed to another format of the same edit rate (p.1287-1288; 8.7c1b).
    void projectFormatChanged(const lumenis::ProjectFormat& format);

private:
    // Rebuilds the User Profile menu and selects the current user.
    void fillProfiles();

    Settings& settings_;
    QTabWidget* tabs_ = nullptr;
    QFormLayout* format_ = nullptr;
    QComboBox* profiles_ = nullptr;
    SettingsList* project_ = nullptr;
    SettingsList* user_ = nullptr;
    SettingsList* site_ = nullptr;
    std::optional<model::ProjectEntry> entry_;
    bool filling_ = false; // fillProfiles() is running: ignore the menu's signals
    std::function<bool(TargetSettingsDialog&)> maskHook_;
};

// Windows > Site Settings (p.1141): the site settings, which settings are
// dragged into.
class SiteSettingsWindow : public QWidget {
    Q_OBJECT

public:
    explicit SiteSettingsWindow(Settings& settings, QWidget* parent = nullptr);
    SettingsList* list() const { return list_; }

private:
    SettingsList* list_ = nullptr;
};

// Create User Profile (p.1143): the profile's default settings and name.
class CreateUserProfileDialog : public QDialog {
    Q_OBJECT

public:
    explicit CreateUserProfileDialog(QWidget* parent = nullptr);
    // The name typed, trimmed; OK is enabled only when it is not empty.
    QString profileName() const;
    QLineEdit* nameEdit() const { return name_; }

private:
    QLineEdit* name_ = nullptr;
};

} // namespace lumenis::ui
