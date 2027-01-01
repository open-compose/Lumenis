#include "lumenis/ui/settings.h"
#include "lumenis/media/managed.h"
#include "lumenis/media/transcription.h"
#include "lumenis/ui/translation.h"

#include <algorithm>
#include <map>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

// The settings schema and the settings in use (settings.h).
//
// SettingsSchema parses the built-in resource src/ui/resources/settings.json: each setting kind, its
// scope (User or Project), its dialog tabs and options with defaults. Settings holds the three
// settings files (model::SettingsFile in src/model/settings.*) for the user, the open project and the
// site, and resolves option values against the schema. MainWindow owns it; app/main.cpp sets the site
// folder and the user chosen in SelectProjectDialog, MainWindow::setProject() sets the project, and
// SettingsWindow (settings_window.cpp) edits the files.

namespace lumenis::ui {

using model::SettingsFile;
using model::SettingsScope;

const SettingOption* SettingKind::option(const QString& key) const {
    for (const SettingTab& t : tabs) {
        for (const SettingOption& o : t.options) {
            if (o.key == key) return &o;
        }
    }
    return nullptr;
}

QString SettingKind::title() const {
    return QObject::tr("%1 Settings").arg(translatedResource("settings", kind));
}

// The document is {"settings": [{"kind", "scope", "page", "opens", "versions": [{"name", "values"}], "tabs": [{"name", "options":
// [{"key", "type", "label", "suffix", "specialText", "resetButton", "style", "default", "min", "max", "page", "guide", "later", "always",
// "choices": [{"value", "label", "later", "windowsOnly"}], "choicesFrom"}]}]}]}.
SettingsSchema SettingsSchema::fromJson(const QByteArray& json, QString* error) {
    SettingsSchema schema;
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        if (error) *error = parseError.errorString();
        return schema;
    }
    for (const QJsonValue& k : doc.object().value(QStringLiteral("settings")).toArray()) {
        const QJsonObject ko = k.toObject();
        SettingKind kind;
        kind.kind = ko.value(QStringLiteral("kind")).toString();
        const QString scope = ko.value(QStringLiteral("scope")).toString();
        kind.scope = scope == QLatin1String("project") ? SettingsScope::Project : SettingsScope::User;
        kind.page = ko.value(QStringLiteral("page")).toInt();
        kind.opens = ko.value(QStringLiteral("opens")).toString();
        for (const QJsonValue& v : ko.value(QStringLiteral("versions")).toArray()) {
            kind.versions << model::SettingEntry{kind.kind, v.toObject().value(QStringLiteral("name")).toString(), false,
                                                 v.toObject().value(QStringLiteral("values")).toObject()};
        }
        for (const QJsonValue& t : ko.value(QStringLiteral("tabs")).toArray()) {
            SettingTab tab;
            tab.name = t.toObject().value(QStringLiteral("name")).toString();
            for (const QJsonValue& o : t.toObject().value(QStringLiteral("options")).toArray()) {
                const QJsonObject oo = o.toObject();
                SettingOption option;
                option.key = oo.value(QStringLiteral("key")).toString();
                option.type = oo.value(QStringLiteral("type")).toString();
                option.label = oo.value(QStringLiteral("label")).toString();
                option.suffix = oo.value(QStringLiteral("suffix")).toString();
                option.specialText = oo.value(QStringLiteral("specialText")).toString();
                option.resetButton = oo.value(QStringLiteral("resetButton")).toString();
                option.style = oo.value(QStringLiteral("style")).toString();
                option.defaultValue = oo.value(QStringLiteral("default"));
                option.min = oo.value(QStringLiteral("min")).toInt();
                option.max = oo.value(QStringLiteral("max")).toInt();
                option.minNumber = oo.value(QStringLiteral("min")).toDouble();
                option.maxNumber = oo.value(QStringLiteral("max")).toDouble();
                option.decimals = oo.value(QStringLiteral("decimals")).toInt(2);
                option.page = oo.value(QStringLiteral("page")).toInt();
                option.guide = oo.value(QStringLiteral("guide")).toString();
                option.fxGuide = option.guide == QLatin1String("fx");
                option.later = oo.value(QStringLiteral("later")).toBool();
                option.always = oo.value(QStringLiteral("always")).toBool();
                option.ours = oo.value(QStringLiteral("ours")).toBool();
                option.choicesFrom = oo.value(QStringLiteral("choicesFrom")).toString();
                option.applies = oo.value(QStringLiteral("applies")).toString();
                option.videoDrive = oo.value(QStringLiteral("videoDrive")).toString();
                option.audioDrive = oo.value(QStringLiteral("audioDrive")).toString();
                for (const QJsonValue& c : oo.value(QStringLiteral("choices")).toArray()) {
                    const QJsonObject co = c.toObject();
                    // "windowsOnly": a choice made only on Windows (Windows Media export, p.881), dimmed elsewhere.
#if defined(Q_OS_WIN)
                    const bool elsewhere = false;
#else
                    const bool elsewhere = co.value(QStringLiteral("windowsOnly")).toBool();
#endif
                    option.choices << SettingChoice{co.value(QStringLiteral("value")).toString(),
                                                    co.value(QStringLiteral("label")).toString(),
                                                    co.value(QStringLiteral("later")).toBool() || elsewhere};
                }
                // Choices from a list kept elsewhere: "languages", the interface languages built in (translation.h, 10.4).
                if (oo.value(QStringLiteral("choicesFrom")).toString() == QLatin1String("languages")) {
                    for (const Language& l : availableLanguages()) option.choices << SettingChoice{l.code, l.name, false};
                }
                // "resolutions" and "resolutionNames": the resolutions media can be made in here (media::resolutions(),
                // Apple ProRes where this build and computer can make it) after those listed, by id or by name.
                const QString from = oo.value(QStringLiteral("choicesFrom")).toString();
                // "whisperModels": the transcription models found when the application started (media::whisperModels()),
                // best first, by file name; "Largest Found" keeps following what is there.
                if (from == QLatin1String("whisperModels")) {
                    for (const QString& path : media::whisperModels()) {
                        const QString name = QFileInfo(path).fileName();
                        option.choices << SettingChoice{name, name, false};
                    }
                }
                if (from == QLatin1String("resolutions") || from == QLatin1String("resolutionNames")) {
                    for (const media::Resolution& r : media::resolutions()) {
                        const QString value = from == QLatin1String("resolutions") ? r.id : r.name;
                        const bool listed = std::any_of(option.choices.begin(), option.choices.end(),
                                                        [&](const SettingChoice& c) { return c.value == value; });
                        if (!listed) option.choices << SettingChoice{value, r.name, false};
                    }
                }
                tab.options << option;
            }
            kind.tabs << tab;
        }
        schema.kinds_ << kind;
    }
    return schema;
}

const SettingsSchema& SettingsSchema::builtIn() {
    static const SettingsSchema schema = [] {
        QFile file(QStringLiteral(":/lumenis/ui/settings.json"));
        if (!file.open(QIODevice::ReadOnly)) qFatal("built-in settings.json is missing");
        QString error;
        SettingsSchema s = fromJson(file.readAll(), &error);
        if (!error.isEmpty()) qFatal("built-in settings.json is invalid: %s", qPrintable(error));
        return s;
    }();
    return schema;
}

const SettingKind* SettingsSchema::find(const QString& kind) const {
    for (const SettingKind& k : kinds_) {
        if (k.kind == kind) return &k;
    }
    return nullptr;
}

int SettingsSchema::addShippedVersions(model::SettingsFile& file, SettingsScope scope) const {
    int added = 0;
    for (const SettingKind& k : kinds_) {
        if (k.scope != scope) continue;
        for (const model::SettingEntry& v : k.versions) {
            const QList<int> have = file.versions(v.kind);
            const bool present = std::any_of(have.begin(), have.end(), [&](int i) { return file.entries.at(i).name == v.name; });
            if (present) continue;
            file.add(v);
            ++added;
        }
    }
    return added;
}

QStringList SettingsSchema::kindNames(SettingsScope scope) const {
    QStringList out;
    for (const SettingKind& k : kinds_) {
        if (k.scope == scope) out << k.kind;
    }
    return out;
}

// ---------------------------------------------------------------- Settings

// Until setUser() and setProject() are called, both files are default versions in memory.
Settings::Settings(QObject* parent) : QObject(parent) {
    userFile_ = SettingsFile::seeded(SettingsSchema::builtIn().kindNames(SettingsScope::User));
    project_ = SettingsFile::seeded(SettingsSchema::builtIn().kindNames(SettingsScope::Project));
    SettingsSchema::builtIn().addShippedVersions(userFile_, SettingsScope::User);
    SettingsSchema::builtIn().addShippedVersions(project_, SettingsScope::Project);
}

SettingsFile Settings::load(const QString& path, SettingsScope scope) const {
    const QStringList kinds = SettingsSchema::builtIn().kindNames(scope);
    if (!path.isEmpty()) {
        if (auto f = SettingsFile::read(path)) {
            // Settings added since the file was written (p.1144).
            f->ensure(kinds);
            return *f;
        }
    }
    SettingsFile fresh = SettingsFile::seeded(kinds, &site_);
    SettingsSchema::builtIn().addShippedVersions(fresh, scope);
    return fresh;
}

void Settings::setSiteFolder(const QString& folder) {
    siteFolder_ = folder;
    site_ = {};
    if (const QString p = path(SettingsScope::Site); !p.isEmpty()) {
        if (auto f = SettingsFile::read(p)) site_ = *f;
    }
}

// A new user's file is seeded from the site settings and written at once, so the user exists on
// disk.
void Settings::setUser(const QString& usersRoot, const QString& name) {
    emit aboutToChangeUser();
    usersRoot_ = usersRoot;
    user_ = name;
    const QString p = path(SettingsScope::User);
    const bool existed = !p.isEmpty() && QFile::exists(p);
    userFile_ = load(p, SettingsScope::User);
    if (!existed && !p.isEmpty()) userFile_.write(p);
    emit changed();
    emit userChanged();
}

void Settings::setProject(const QString& folder) {
    projectFolder_ = folder;
    const QString p = path(SettingsScope::Project);
    const bool existed = !p.isEmpty() && QFile::exists(p);
    project_ = load(p, SettingsScope::Project);
    if (!existed && !p.isEmpty()) project_.write(p);
    emit changed();
}

SettingsFile& Settings::file(SettingsScope scope) {
    switch (scope) {
    case SettingsScope::Project: return project_;
    case SettingsScope::User: return userFile_;
    case SettingsScope::Site: return site_;
    }
    return userFile_;
}

const SettingsFile& Settings::file(SettingsScope scope) const {
    return const_cast<Settings*>(this)->file(scope);
}

QString Settings::path(SettingsScope scope) const {
    switch (scope) {
    case SettingsScope::Project:
        return projectFolder_.isEmpty() ? QString() : QDir(projectFolder_).filePath(SettingsFile::fileName());
    case SettingsScope::User:
        return usersRoot_.isEmpty() || user_.isEmpty()
                   ? QString()
                   : QDir(usersRoot_).filePath(user_ + QLatin1Char('/') + SettingsFile::fileName());
    case SettingsScope::Site:
        return siteFolder_.isEmpty() ? QString() : QDir(siteFolder_).filePath(SettingsFile::fileName());
    }
    return {};
}

void Settings::commit(SettingsScope scope) {
    if (const QString p = path(scope); !p.isEmpty()) file(scope).write(p);
    emit changed();
}

QJsonValue Settings::value(const QString& kind, const QString& key) const {
    const SettingKind* k = SettingsSchema::builtIn().find(kind);
    if (!k) return QJsonValue();
    const QJsonValue v = file(k->scope).activeValues(kind).value(key);
    // A key the schema does not know is returned as stored.
    const SettingOption* o = k->option(key);
    return o ? o->effectiveValue(v) : (v.isUndefined() ? QJsonValue() : v);
}

namespace {
std::map<QString, std::function<QList<SettingChoice>()>>& dynamicSources() {
    static std::map<QString, std::function<QList<SettingChoice>()>> sources;
    return sources;
}
} // namespace

void setDynamicChoices(const QString& from, std::function<QList<SettingChoice>()> choices) {
    if (choices) dynamicSources()[from] = std::move(choices);
    else dynamicSources().erase(from);
}

QList<SettingChoice> dynamicChoices(const QString& from) {
    const auto it = dynamicSources().find(from);
    return it == dynamicSources().end() || !it->second ? QList<SettingChoice>() : it->second();
}

QJsonValue SettingOption::effectiveValue(const QJsonValue& stored) const {
    // Options not available yet keep their default.
    if (later || always || stored.isUndefined()) return defaultValue;
    if (stored.type() != defaultValue.type() && !defaultValue.isNull()) return defaultValue;
    // A choice that is not available yet counts as the default.
    if (type == QLatin1String("choice")) {
        for (const SettingChoice& c : choices) {
            if (c.value == stored.toString()) return c.later ? defaultValue : stored;
        }
        if (!choicesFrom.isEmpty()) {
            for (const SettingChoice& c : dynamicChoices(choicesFrom)) {
                if (c.value == stored.toString()) return stored;
            }
        }
        return defaultValue;
    }
    return stored;
}

void Settings::setValue(const QString& kind, const QString& key, const QJsonValue& value) {
    const SettingKind* k = SettingsSchema::builtIn().find(kind);
    if (!k) return;
    SettingsFile& f = file(k->scope);
    int i = f.activeIndex(kind);
    if (i < 0) i = f.add(model::SettingEntry{kind, {}, true, {}});
    f.entries[i].values.insert(key, value);
    commit(k->scope);
}

} // namespace lumenis::ui
