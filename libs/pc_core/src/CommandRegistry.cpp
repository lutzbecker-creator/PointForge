#include <pc/core/CommandRegistry.h>
#include <pc/core/ApplicationContext.h>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStringConverter>
#include <QTextStream>
#include <algorithm>

namespace pc::core {

namespace {

QString typeName(CommandParam::Type t)
{
    switch (t) {
    case CommandParam::Type::Number: return QStringLiteral("Zahl");
    case CommandParam::Type::Int:    return QStringLiteral("Ganzzahl");
    case CommandParam::Type::Bool:   return QStringLiteral("ja/nein");
    default:                         return QStringLiteral("Text");
    }
}

bool convert(const CommandParam& p, const QString& text, QVariant& out, QString& error)
{
    switch (p.type) {
    case CommandParam::Type::Number: {
        QString t = text;
        t.replace(QLatin1Char(','), QLatin1Char('.'));
        bool ok = false;
        const double v = t.toDouble(&ok);
        if (!ok) { error = QStringLiteral("Parameter „%1“: „%2“ ist keine Zahl.").arg(p.name, text); return false; }
        out = v;
        return true;
    }
    case CommandParam::Type::Int: {
        bool ok = false;
        const int v = text.toInt(&ok);
        if (!ok) { error = QStringLiteral("Parameter „%1“: „%2“ ist keine Ganzzahl.").arg(p.name, text); return false; }
        out = v;
        return true;
    }
    case CommandParam::Type::Bool: {
        const QString t = text.toLower();
        if (t == QLatin1String("ja") || t == QLatin1String("j") || t == QLatin1String("true") || t == QLatin1String("1")
            || t == QLatin1String("an") || t == QLatin1String("ein") || t == QLatin1String("on") || t == QLatin1String("yes"))
            { out = true; return true; }
        if (t == QLatin1String("nein") || t == QLatin1String("n") || t == QLatin1String("false") || t == QLatin1String("0")
            || t == QLatin1String("aus") || t == QLatin1String("off") || t == QLatin1String("no"))
            { out = false; return true; }
        error = QStringLiteral("Parameter „%1“: „%2“ ist weder ja noch nein.").arg(p.name, text);
        return false;
    }
    default:
        out = text;
        return true;
    }
}

}  // namespace

bool CommandRegistry::registerCommand(CommandDescriptor cmd)
{
    if (cmd.id.isEmpty() || m_commands.contains(cmd.id))
        return false;
    const QString id = cmd.id;
    m_commands.insert(id, std::move(cmd));
    return true;
}

const CommandDescriptor* CommandRegistry::find(const QString& id) const
{
    auto it = m_commands.constFind(id);
    return it == m_commands.constEnd() ? nullptr : &it.value();
}

bool CommandRegistry::execute(const QString& id, ApplicationContext& ctx) const
{
    const CommandDescriptor* cmd = find(id);
    if (!cmd || !cmd->execute)
        return false;
    if (cmd->isEnabled && !cmd->isEnabled(ctx))
        return false;
    cmd->execute(ctx);
    return true;
}

QList<CommandDescriptor> CommandRegistry::all() const
{
    QList<CommandDescriptor> list = m_commands.values();
    if (m_ui.commands.empty())
        return list;
    for (auto& d : list) {
        const auto it = m_ui.commands.find(d.id.toStdString());
        if (it == m_ui.commands.end())
            continue;
        UiPlacement p;
        p.title = d.title.toStdString();
        p.menuPath = d.menuPath.toStdString();
        p.ribbonTab = d.ribbonTab.toStdString();
        p.ribbonGroup = d.ribbonGroup.toStdString();
        p.shortcut = d.shortcut.toStdString();
        p.order = d.order;
        UiCustomizationData::apply(p, it->second, uiProtected(d.id));
        d.title = QString::fromStdString(p.title);
        d.menuPath = QString::fromStdString(p.menuPath);
        d.ribbonTab = QString::fromStdString(p.ribbonTab);
        d.ribbonGroup = QString::fromStdString(p.ribbonGroup);
        d.shortcut = QString::fromStdString(p.shortcut);
        d.order = p.order;
    }
    return list;
}

bool CommandRegistry::uiProtected(const QString& id) const
{
    return id == QLatin1String("ui.reset") || id == QLatin1String("help.show");
}

QString CommandRegistry::uiFilePath()
{
    return userDataDir() + QStringLiteral("/ui-layout.pfu");
}

bool CommandRegistry::loadUi(const QString& pathIn, QString* error)
{
    const QString path = pathIn.isEmpty() ? uiFilePath() : pathIn;
    QFile f(path);
    if (!f.exists()) {
        m_ui.clear();
        return true;
    }
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("Die Datei „%1“ kann nicht gelesen werden.").arg(path);
        return false;
    }
    const QByteArray bytes = f.readAll();
    std::vector<std::string> errs;
    UiCustomizationData d = UiCustomizationData::parse(std::string(bytes.constData(), static_cast<size_t>(bytes.size())), &errs);
    if (!errs.empty()) {
        if (error)
            *error = QString::fromStdString(errs.front());
        if (d.empty())
            return false;                                   // sonst: lesbare Zeilen uebernehmen, Fehler melden
    }
    m_ui = std::move(d);
    return errs.empty();
}

bool CommandRegistry::saveUi(const QString& pathIn, QString* error, bool alwaysWrite) const
{
    const QString path = pathIn.isEmpty() ? uiFilePath() : pathIn;
    if (m_ui.empty() && m_ui.windowState.empty() && !alwaysWrite) {
        QFile::remove(path);
        return true;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = QStringLiteral("Die Datei „%1“ kann nicht geschrieben werden.").arg(path);
        return false;
    }
    const std::string s = m_ui.serialize();
    f.write(s.data(), static_cast<qint64>(s.size()));
    return true;
}

// ---- Befehlszeile -------------------------------------------------------------------------------------------

QStringList CommandRegistry::tokenize(const QString& line, QString* error)
{
    QStringList out;
    QString cur;
    bool inQuote = false, have = false;
    for (const QChar c : line) {
        if (c == QLatin1Char('"')) {
            inQuote = !inQuote;
            have = true;
        } else if (c.isSpace() && !inQuote) {
            if (have) { out << cur; cur.clear(); have = false; }
        } else {
            cur += c;
            have = true;
        }
    }
    if (inQuote && error)
        *error = QStringLiteral("Anführungszeichen nicht geschlossen.");
    if (have)
        out << cur;
    return out;
}

QString CommandRegistry::quote(const QString& v)
{
    if (v.isEmpty() || v.contains(QLatin1Char(' ')) || v.contains(QLatin1Char('"')) || v.contains(QLatin1Char('=')))
        return QLatin1Char('"') + QString(v).remove(QLatin1Char('"')) + QLatin1Char('"');
    return v;
}

const CommandDescriptor* CommandRegistry::resolve(const QString& word, QString* error) const
{
    const QString w = word.trimmed().toLower();
    auto fail = [&](const QString& text) -> const CommandDescriptor* { if (error) *error = text; return nullptr; };
    if (w.isEmpty())
        return fail(QStringLiteral("Kein Befehl angegeben."));
    for (const auto& c : m_commands)
        if (c.id.toLower() == w)
            return &c;
    for (const auto& c : m_commands)
        for (const QString& a : c.aliases)
            if (a.toLower() == w)
                return &c;
    // letztes Wort der ID ("transform" -> register.transform), wenn eindeutig
    QList<const CommandDescriptor*> hits;
    for (const auto& c : m_commands)
        if (c.id.section(QLatin1Char('.'), -1).toLower() == w)
            hits << &c;
    if (hits.size() == 1)
        return hits.first();
    if (hits.isEmpty()) {
        for (const auto& c : m_commands) {
            bool match = c.id.toLower().startsWith(w);
            for (const QString& a : c.aliases)
                match = match || a.toLower().startsWith(w);
            if (match)
                hits << &c;
        }
        if (hits.size() == 1)
            return hits.first();
    }
    if (hits.isEmpty())
        return fail(QStringLiteral("Unbekannter Befehl „%1“. „help“ zeigt alle Befehle.").arg(word));
    QStringList ids;
    for (const auto* c : hits)
        ids << c->id;
    ids.sort();
    return fail(QStringLiteral("„%1“ ist mehrdeutig: %2").arg(word, ids.join(QStringLiteral(", "))));
}

QString CommandRegistry::usage(const CommandDescriptor& c)
{
    QString u = c.id;
    for (const CommandParam& p : c.params)
        u += p.required ? QStringLiteral(" <%1>").arg(p.name) : QStringLiteral(" [%1]").arg(p.name);
    return u;
}

QString CommandRegistry::accessTitle(AccessLevel a)
{
    switch (a) {
    case AccessLevel::Functions: return QStringLiteral("Funktionen");
    case AccessLevel::Data:      return QStringLiteral("Daten (Standpunkte)");
    case AccessLevel::Points:    return QStringLiteral("Punkte");
    case AccessLevel::Scripts:   return QStringLiteral("Skripte");
    }
    return {};
}

CommandResult CommandRegistry::run(const QString& line, ApplicationContext& ctx, const CommandCaller* caller)
{
    struct Restore {
        CommandCaller& ref;
        CommandCaller old;
        ~Restore() { ref = old; }
    } restore{m_caller, m_caller};
    if (caller)
        m_caller = *caller;
    return runLine(line, ctx);
}

CommandResult CommandRegistry::runLine(const QString& line, ApplicationContext& ctx)
{
    QString err;
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty())
        return {true, {}};
    int sp = 0;
    while (sp < trimmed.size() && !trimmed.at(sp).isSpace())
        ++sp;
    const QString rest = trimmed.mid(sp).trimmed();
    const CommandDescriptor* cmd = resolve(trimmed.left(sp), &err);
    if (!cmd)
        return {false, err};
    if (m_caller.source == CommandSource::Ai && !cmd->aiCallable)
        return {false, QStringLiteral("„%1“ darf die KI nicht aufrufen.").arg(cmd->id)};
    if (cmd->access > m_caller.maxAccess)
        return {false, QStringLiteral("„%1“ braucht die Zugriffsstufe „%2“ (erlaubt: „%3“).")
                           .arg(cmd->id, accessTitle(cmd->access), accessTitle(m_caller.maxAccess))};
    if (cmd->isEnabled && !cmd->isEnabled(ctx))
        return {false, QStringLiteral("„%1“ ist im Moment nicht verfügbar.").arg(cmd->id)};

    QStringList tokens;
    CommandArgs args;
    if (cmd->rawRest && !cmd->params.empty()) {
        if (!rest.isEmpty())
            args.insert(cmd->params.front().name, rest);       // alles nach dem Befehlswort bleibt unveraendert
    } else {
        tokens = tokenize(rest, &err);
        if (!err.isEmpty())
            return {false, err};
    }

    // Parameter zuordnen: name=wert, sonst der Reihe nach
    QStringList positional;
    for (const QString& t : tokens) {
        const int eq = t.indexOf(QLatin1Char('='));
        bool named = false;
        if (eq > 0) {
            const QString key = t.left(eq).toLower();
            for (const CommandParam& p : cmd->params)
                if (p.name == key) {
                    QVariant v;
                    if (!convert(p, t.mid(eq + 1), v, err))
                        return {false, err};
                    args.insert(key, v);
                    named = true;
                    break;
                }
        }
        if (!named)
            positional << t;
    }
    size_t next = 0;
    for (const QString& t : positional) {
        while (next < cmd->params.size() && args.contains(cmd->params[next].name))
            ++next;
        if (next >= cmd->params.size())
            return {false, QStringLiteral("Zu viele Parameter. Aufruf: %1").arg(usage(*cmd))};
        QVariant v;
        if (!convert(cmd->params[next], t, v, err))
            return {false, err};
        args.insert(cmd->params[next].name, v);
        ++next;
    }

    if (args.isEmpty() && cmd->execute) {
        cmd->execute(ctx);                         // ohne Parameter: wie ein Klick (mit Dialogen)
    } else if (cmd->executeArgs) {
        for (const CommandParam& p : cmd->params)
            if (p.required && !args.contains(p.name))
                return {false, QStringLiteral("Parameter „%1“ fehlt. Aufruf: %2").arg(p.name, usage(*cmd))};
        const QString e = cmd->executeArgs(ctx, args);
        if (!e.isEmpty())
            return {false, e};
    } else if (cmd->execute) {
        cmd->execute(ctx);                         // Befehl kennt keine Parameter: sie werden ignoriert
    } else {
        return {false, QStringLiteral("„%1“ lässt sich nicht ausführen.").arg(cmd->id)};
    }
    if (m_recording && !m_playing && m_scriptDepth == 0 && !cmd->id.startsWith(QLatin1String("macro.")))
        m_recorded << line.trimmed();
    return {true, {}};
}

QStringList CommandRegistry::completions() const
{
    QStringList out;
    for (const auto& c : m_commands) {
        if (!c.execute && !c.executeArgs)
            continue;
        out << c.id.toLower();
        for (const QString& a : c.aliases)
            out << a.toLower();
    }
    out.removeDuplicates();
    out.sort();
    return out;
}

QString CommandRegistry::help(const QString& word) const
{
    if (!word.trimmed().isEmpty()) {
        QString err;
        const CommandDescriptor* c = resolve(word, &err);
        if (!c)
            return err;
        QString t = QStringLiteral("%1 – %2\n").arg(c->id, c->title);
        if (!c->tooltip.isEmpty())
            t += c->tooltip + QLatin1Char('\n');
        if (!c->aliases.isEmpty())
            t += QStringLiteral("Kurznamen: %1\n").arg(c->aliases.join(QStringLiteral(", ")));
        t += QStringLiteral("Aufruf: %1\n").arg(usage(*c));
        for (const CommandParam& p : c->params)
            t += QStringLiteral("  %1 (%2%3): %4\n").arg(p.name, typeName(p.type), p.required ? QStringLiteral(", erforderlich") : QString(), p.description);
        return t.trimmed();
    }
    QStringList lines;
    for (const auto& c : m_commands) {
        if (!c.execute && !c.executeArgs)
            continue;
        QString l = QStringLiteral("%1").arg(c.id, -26);
        l += c.title;
        if (!c.aliases.isEmpty())
            l += QStringLiteral("  [%1]").arg(c.aliases.join(QStringLiteral(", ")));
        lines << l;
    }
    lines.sort();
    return lines.join(QLatin1Char('\n'));
}

QString CommandRegistry::catalog(AccessLevel maxAccess) const
{
    QStringList parts;
    for (const auto& c : m_commands) {
        if (!c.aiCallable || c.access > maxAccess || (!c.execute && !c.executeArgs))
            continue;
        QString t = QStringLiteral("%1: %2").arg(usage(c), c.title);
        if (!c.tooltip.isEmpty())
            t += QStringLiteral(" – ") + c.tooltip;
        for (const CommandParam& p : c.params)
            t += QStringLiteral("\n    %1 (%2%3): %4").arg(p.name, typeName(p.type), p.required ? QStringLiteral(", erforderlich") : QString(), p.description);
        parts << t;
    }
    parts.sort();
    return parts.join(QLatin1Char('\n'));
}

// ---- Makros -------------------------------------------------------------------------------------------------

bool CommandRegistry::startRecording(const QString& name)
{
    if (m_recording)
        return false;
    m_recording = true;
    m_recName = name;
    m_recorded.clear();
    return true;
}

QStringList CommandRegistry::stopRecording()
{
    m_recording = false;
    m_recName.clear();
    const QStringList out = m_recorded;
    m_recorded.clear();
    return out;
}

void CommandRegistry::record(const QString& line)
{
    if (m_recording && !m_playing && m_scriptDepth == 0 && !line.trimmed().isEmpty())
        m_recorded << line.trimmed();
}

CommandResult CommandRegistry::runMacro(const QStringList& lines, ApplicationContext& ctx, const CommandCaller* caller)
{
    struct Restore {
        CommandCaller& ref;
        CommandCaller old;
        ~Restore() { ref = old; }
    } restore{m_caller, m_caller};
    if (caller)
        m_caller = *caller;
    struct Playing {
        bool& flag;
        explicit Playing(bool& f) : flag(f) { flag = true; }
        ~Playing() { flag = false; }
    } playing(m_playing);
    if (m_macroDepth >= 8)
        return {false, QStringLiteral("Makros sind zu tief ineinander verschachtelt (Endlosschleife?).")};
    struct Depth {
        int& d;
        explicit Depth(int& x) : d(x) { ++d; }
        ~Depth() { --d; }
    } depth(m_macroDepth);
    int n = 0;
    for (const QString& raw : lines) {
        ++n;
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')) || line.startsWith(QLatin1Char(';')))
            continue;
        ctx.log(QStringLiteral("> ") + line);
        const CommandResult r = run(line, ctx);
        if (!r.ok)
            return {false, QStringLiteral("Zeile %1 (%2): %3").arg(n).arg(line, r.message)};
    }
    return {true, {}};
}

QString CommandRegistry::userDataDir()
{
    // Qt haengt Firma und Programmname an (Firma und Programm heissen beide "PointForge"): den doppelten Namen einmal entfernen.
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    const QString dup = QStringLiteral("/PointForge/PointForge");
    if (base.endsWith(dup, Qt::CaseInsensitive))
        base.chop(static_cast<qsizetype>(dup.size()) - static_cast<qsizetype>(QStringLiteral("/PointForge").size()));
    return base;
}

QString CommandRegistry::macroDir()
{
    return userDataDir() + QStringLiteral("/macros");
}

QString CommandRegistry::macroPath(const QString& nameOrPath)
{
    if (nameOrPath.contains(QLatin1Char('/')) || nameOrPath.contains(QLatin1Char('\\')) || QFileInfo(nameOrPath).isAbsolute())
        return nameOrPath;
    QString n = nameOrPath;
    if (!n.endsWith(QLatin1String(".pfm"), Qt::CaseInsensitive))
        n += QStringLiteral(".pfm");
    const QString path = QDir(macroDir()).filePath(n);
    // Makros aus frueheren Versionen lagen im Ordner mit doppeltem Namen
    const QString old = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/macros/") + n;
    return !QFileInfo::exists(path) && QFileInfo::exists(old) ? old : path;
}

QStringList CommandRegistry::macroNames()
{
    QStringList out;
    const QDir dir(macroDir());
    for (const QFileInfo& fi : dir.entryInfoList({QStringLiteral("*.pfm")}, QDir::Files, QDir::Name))
        out << fi.completeBaseName();
    return out;
}

bool CommandRegistry::writeMacro(const QString& path, const QString& name, const QStringList& lines, QString* error)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
        if (error) *error = f.errorString();
        return false;
    }
    QTextStream out(&f);
    out.setEncoding(QStringConverter::Utf8);
    out << "# PointForge-Makro: " << name << "\n";
    for (const QString& l : lines)
        out << l << "\n";
    return true;
}

QStringList CommandRegistry::readMacro(const QString& path, QString* error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (error) *error = QStringLiteral("%1: %2").arg(path, f.errorString());
        return {};
    }
    QTextStream in(&f);
    in.setEncoding(QStringConverter::Utf8);
    QStringList lines;
    while (!in.atEnd())
        lines << in.readLine();
    return lines;
}

QString CommandRegistry::workspaceDir()
{
    return userDataDir() + QStringLiteral("/workspaces");
}

QString CommandRegistry::workspaceFile(const QString& name)
{
    return workspaceDir() + QLatin1Char('/') + name.trimmed() + QStringLiteral(".pfu");
}

QStringList CommandRegistry::workspaceNames() const
{
    QStringList names;
    const QFileInfoList files = QDir(workspaceDir()).entryInfoList({QStringLiteral("*.pfu")}, QDir::Files, QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo& f : files)
        names << f.completeBaseName();
    return names;
}

bool CommandRegistry::loadWorkspace(const QString& nameIn, QString* error)
{
    const QString name = nameIn.trimmed();
    if (name.compare(standardWorkspace(), Qt::CaseInsensitive) == 0) {
        m_ui.clear();
        return true;
    }
    const QString path = workspaceFile(name);
    if (!QFile::exists(path)) {
        if (error)
            *error = QStringLiteral("Den Arbeitsbereich „%1“ gibt es nicht.").arg(name);
        return false;
    }
    return loadUi(path, error);
}

bool CommandRegistry::saveWorkspace(const QString& nameIn, QString* error) const
{
    const QString name = nameIn.trimmed();
    if (const std::string e = UiCustomizationData::checkWorkspaceName(name.toStdString()); !e.empty()) {
        if (error)
            *error = QString::fromStdString(e);
        return false;
    }
    return saveUi(workspaceFile(name), error, true);
}

bool CommandRegistry::deleteWorkspace(const QString& nameIn, QString* error) const
{
    const QString name = nameIn.trimmed();
    if (name.compare(standardWorkspace(), Qt::CaseInsensitive) == 0) {
        if (error)
            *error = QStringLiteral("„Standard“ ist fest eingebaut und lässt sich nicht löschen.");
        return false;
    }
    if (!QFile::remove(workspaceFile(name))) {
        if (error)
            *error = QStringLiteral("Den Arbeitsbereich „%1“ gibt es nicht oder er lässt sich nicht löschen.").arg(name);
        return false;
    }
    return true;
}

QString CommandRegistry::migrateOldUi() const
{
    const QString old = uiFilePath();
    if (!QFile::exists(old) || !workspaceNames().isEmpty())
        return {};
    const QString name = QStringLiteral("Mein Layout");
    QDir().mkpath(workspaceDir());
    if (!QFile::copy(old, workspaceFile(name)))
        return {};
    QFile::rename(old, old + QStringLiteral(".alt"));
    return name;
}

}  // namespace pc::core
