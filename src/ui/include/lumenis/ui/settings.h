#pragma once

#include "lumenis/model/settings.h"

#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QString>

#include <functional>

namespace lumenis::ui {

// The settings and their options, from the built-in settings.json (guide
// ch.33). The Settings window lists them; a generic dialog edits them.
// The schema lives in src/ui/resources/settings.json; the values in settings
// files (model::SettingsFile, src/model/settings.*).

// One value of a "choice" option.
struct SettingChoice {
    QString value;
    QString label;
    bool later = false; // shown, not available yet
};

// Choices known only at run time, for "choicesFrom" sources the built-in schema cannot list (16.6: "controlSurfaces" and
// "controlSurfacePorts", from the control surface providers): the Settings dialog lists them after the option's own, and a
// stored value among them counts. MainWindow sets them.
void setDynamicChoices(const QString& from, std::function<QList<SettingChoice>()> choices);
QList<SettingChoice> dynamicChoices(const QString& from);

// One option of a setting: a control in its dialog and a key in the
// setting's values.
struct SettingOption {
    QString key;  // the key in the setting's values
    QString type; // bool, int, number, choice, drive, timecode, text, info, color, font, safeColorGraph, button (opens a window: SettingsDialog::buttonClicked), applyToAll, driveMode
    QString label;
    QString suffix; // text after the control (a unit)
    QString specialText; // int options: shown for `min` instead of the number ("Recommended")
    QString resetButton; // int options: a button with this text that puts the default back ("rs")
    QString style; // choices: radio or menu
    QJsonValue defaultValue; // also the type a stored value must have
    int min = 0; // int options' range; 0 when not given
    int max = 0;
    // number options (a value with decimals, the Safe Colors limits): their range and decimals.
    double minNumber = 0.0;
    double maxNumber = 0.0;
    int decimals = 2;
    int page = 0; // the Editing Guide page that describes it; 0 when not given
    bool fxGuide = false; // `page` is the FX Guide's ("guide": "fx")
    // The document `page` is in when it is not the 2025.12 Editing Guide: "fx", "2026.12" (the 2026.12 Editing
    // Guide) or "whatsnew-2026.12" (What's New for 2026.12).
    QString guide;
    bool later = false; // shown, not available yet: value() returns the default
    // Shown checked (its default) and dimmed: what it turns on is always so here (Use Windows compatible file names,
    // p.1192: our names keep to those rules on every system). value() returns the default.
    bool always = false;
    bool ours = false;  // not in the guides (no page to cite): ours, on the watch list (docs/spec/ui-inventory.md)
    QList<SettingChoice> choices;
    // Where a choice option's extra choices come from ("languages", "resolutions", "resolutionNames").
    QString choicesFrom;
    // applyToAll options, Media Creation's Apply to All buttons (p.135, p.1207): "resolution" copies the tab's Video
    // Resolution to every resolution menu of the setting, "drives" its video and audio drives to every drive menu.
    QString applies;
    // driveMode options, the Single/Dual Drives Mode button (p.135; a bool, true for dual): in single mode the tab shows
    // only the video drive menu, which `audioDrive`'s value follows.
    QString videoDrive;
    QString audioDrive;

    // The value a stored one stands for: the default when nothing is stored,
    // the option is not available yet, the stored value has another JSON
    // type than the default, or it is a choice that is unknown or not
    // available yet; otherwise the stored value. Settings::value() and the
    // setting's dialog both use it.
    QJsonValue effectiveValue(const QJsonValue& stored) const;
};

// A tab of a setting's dialog.
struct SettingTab {
    QString name;
    QList<SettingOption> options;
};

// A setting ("Bin", "Timeline", ...): which file it is kept in and its
// dialog's tabs.
struct SettingKind {
    QString kind;
    // Project or User; settings.json has no Site-only settings.
    model::SettingsScope scope = model::SettingsScope::User;
    int page = 0; // the Editing Guide page; 0 when not given
    QString opens; // a tool opened instead of a dialog
    QList<SettingTab> tabs;
    // Named versions shipped with the application, such as the Export setting's "Link To Effects Mixdown" (Editing
    // Guide p.884). New settings files get them, and so does Update User Profiles (p.1144) when one is missing.
    QList<model::SettingEntry> versions;

    // The option with this key on any tab, or nullptr.
    const SettingOption* option(const QString& key) const;
    // "Bin Settings" (p.1152).
    QString title() const;
};

// Every setting kind, in settings.json order.
class SettingsSchema {
public:
    // The schema from the built-in :/lumenis/ui/settings.json, parsed once;
    // aborts (qFatal) if it is missing or not JSON.
    static const SettingsSchema& builtIn();
    // Parses a settings.json document. On a JSON error returns an empty schema
    // and sets *error; fields that are missing get their zero values.
    static SettingsSchema fromJson(const QByteArray& json, QString* error = nullptr);

    const QList<SettingKind>& kinds() const { return kinds_; }
    // The kind with this name, or nullptr.
    const SettingKind* find(const QString& kind) const;
    // The names of the kinds kept in a scope's file, in schema order.
    QStringList kindNames(model::SettingsScope scope) const;
    // Adds to a scope's file each shipped version (SettingKind::versions) that has no version of its kind and name
    // there, inactive. Returns how many were added.
    int addShippedVersions(model::SettingsFile& file, model::SettingsScope scope) const;

private:
    QList<SettingKind> kinds_;
};

// The settings in use: the user's, the open project's and the site's
// (p.1136-1137). Each is a file; a User or Project settings file that does
// not exist yet starts from the site settings (p.1141).
// MainWindow owns the one instance; windows read options with value() and
// friends and apply them on changed(). The Settings window edits the files.
class Settings : public QObject {
    Q_OBJECT

public:
    explicit Settings(QObject* parent = nullptr);

    // Where site settings are kept: empty for none. Reads the site file at
    // once; emits nothing.
    void setSiteFolder(const QString& folder);
    QString siteFolder() const { return siteFolder_; }
    // The user profile whose settings are used (p.1138); `usersRoot` empty
    // keeps them in memory only. The file is <usersRoot>/<name>/ followed by
    // SettingsFile::fileName(); one that does not exist is created from the
    // site settings. Emits aboutToChangeUser, then changed and userChanged.
    void setUser(const QString& usersRoot, const QString& name);
    const QString& user() const { return user_; }
    const QString& usersRoot() const { return usersRoot_; }
    // The open project's folder; empty when no project is open. Loads (or
    // creates from the site settings) the project's file and emits changed.
    void setProject(const QString& folder);
    bool hasProject() const { return !projectFolder_.isEmpty(); }

    // A scope's settings file, for editing; call commit() after a change.
    model::SettingsFile& file(model::SettingsScope scope);
    const model::SettingsFile& file(model::SettingsScope scope) const;
    // The file a scope is saved in; empty when it is not saved.
    QString path(model::SettingsScope scope) const;
    // Saves a scope's file after a change and tells everyone (emits changed).
    // A scope with no path is only kept in memory.
    void commit(model::SettingsScope scope);

    // An option's value in the active version of its setting, or its
    // default. The default is also returned for an option or choice not
    // available yet ("later") and for a stored value of the wrong type. Keys
    // not in the schema return the stored value as is (null if none).
    QJsonValue value(const QString& kind, const QString& key) const;
    bool flag(const QString& kind, const QString& key) const { return value(kind, key).toBool(); }
    int number(const QString& kind, const QString& key) const { return value(kind, key).toInt(); }
    QString text(const QString& kind, const QString& key) const { return value(kind, key).toString(); }

    // Sets an option in the active version of its setting (adding an active
    // version if the kind has none), then commits. Unknown kinds are ignored.
    void setValue(const QString& kind, const QString& key, const QJsonValue& value);

signals:
    // Any setting changed, or other settings were loaded.
    void changed();
    // Another user's settings are about to be loaded, and were (p.1138):
    // what lives in the windows (workspaces) is saved first and read after.
    void aboutToChangeUser();
    void userChanged();

private:
    // Reads a scope's file and adds any kinds it lacks; if there is no path or
    // the file cannot be read, a new file seeded from the site settings.
    model::SettingsFile load(const QString& path, model::SettingsScope scope) const;

    QString siteFolder_;
    QString usersRoot_;
    QString user_;
    QString projectFolder_;
    model::SettingsFile userFile_;
    model::SettingsFile project_;
    model::SettingsFile site_;
};

} // namespace lumenis::ui
