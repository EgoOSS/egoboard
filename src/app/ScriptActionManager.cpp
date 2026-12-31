#include "ScriptActionManager.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJSEngine>
#include <QJSValue>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include <unistd.h>

namespace {
constexpr int kMaxFileBytes = 64 * 1024;
constexpr int kMaxInputBytes = 256 * 1024;
constexpr int kExecutionTimeoutMs = 2000;
// Trust boundary (security hardening): the result and the match pattern are
// bounded so a planted script cannot persist an unbounded result or a
// pathological pattern.
constexpr int kMaxOutputChars = 1024 * 1024;
constexpr int kMaxMatchPatternChars = 200;
// Per-script hash allowlist inside the actions folder. Plain text, one
// "<sha256-hex> <id>" line per approved script, rewritten on change (0600).
// Bounded so a bloated manifest cannot balloon in memory: ~1000 scripts
// fit comfortably, anything larger is ignored (re-approval starts over).
constexpr QLatin1String kManifestName(".approved-hashes");
constexpr qint64 kMaxManifestBytes = 256 * 1024;

QByteArray hashScript(const QByteArray &raw)
{
    return QCryptographicHash::hash(raw, QCryptographicHash::Sha256).toHex();
}

using ApprovedHashes = QHash<QString, QByteArray>;

ApprovedHashes loadApprovedHashes(const QString &dirPath)
{
    ApprovedHashes approved;
    QFile file(QDir(dirPath).filePath(kManifestName));
    if (!file.open(QIODevice::ReadOnly))
        return approved; // no manifest yet: first-seen trusted scripts approve
    if (file.size() > kMaxManifestBytes)
        return approved; // bloated/tampered manifest: treat as absent
    while (!file.atEnd()) {
        const QList<QByteArray> parts = file.readLine(256).trimmed().split(' ');
        if (parts.size() == 2 && parts[0].size() == 64)
            approved.insert(QString::fromUtf8(parts[1]), parts[0]);
    }
    return approved;
}

void saveApprovedHashes(const QString &dirPath, const ApprovedHashes &approved)
{
    // Atomic replace: truncating the live allowlist first and ignoring short
    // writes (ENOSPC/crash) could drop entries, which the next reload() would
    // treat as first-sight and silently pin to a tampered script's hash.
    QSaveFile file(QDir(dirPath).filePath(kManifestName));
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner); // 0600 on temp fd
    QStringList ids = approved.keys();
    ids.sort();
    for (const QString &id : ids) {
        const QByteArray line = approved.value(id) + ' ' + id.toUtf8() + '\n';
        if (file.write(line) != line.size()) {
            file.cancelWriting();
            return;
        }
    }
    if (!file.commit())
        return;
}

// Single shared watchdog thread for all in-flight QJSEngine evaluations
// (P4-11): the previous design spawned one std::thread per apply() call,
// so even a 1 ms fast-path transform paid thread-creation cost. A single
// hub thread monitors every registered engine against its 2 s deadline and
// calls QJSEngine::setInterrupted() from its own thread (documented as
// safe), so fast scripts cost only a mutex + vector insert. The hub is
// leaked on purpose: destroying a static mutex while it is waited on at
// process exit would be UB; the OS reclaims the detached thread.
struct WatchdogState {
    QJSEngine *engine = nullptr;
    std::atomic_bool finished{false};
    std::atomic_bool interrupted{false};
    std::chrono::steady_clock::time_point deadline;
};
struct WatchdogHub {
    std::mutex mutex;
    std::condition_variable wake;
    std::vector<std::shared_ptr<WatchdogState>> entries;
};
WatchdogHub &watchdogHub()
{
    static WatchdogHub *hub = new WatchdogHub();
    static const bool started = [] {
        WatchdogHub *hubPtr = hub;
        std::thread([hubPtr] {
            WatchdogHub *hub = hubPtr;
            WatchdogHub &h = *hub;
            for (;;) {
                std::unique_lock lock(h.mutex);
                if (h.entries.empty()) {
                    h.wake.wait(lock, [&h] { return !h.entries.empty(); });
                    continue;
                }
                // Earliest deadline drives the wait.
                auto earliest = h.entries.front();
                for (const auto &entry : h.entries) {
                    if (entry->deadline < earliest->deadline)
                        earliest = entry;
                }
                if (earliest->finished.load(std::memory_order_relaxed)) {
                    h.entries.erase(std::remove(h.entries.begin(), h.entries.end(), earliest),
                                    h.entries.end());
                    continue;
                }
                const auto now = std::chrono::steady_clock::now();
                if (now < earliest->deadline) {
                    h.wake.wait_until(lock, earliest->deadline);
                    continue;
                }
                if (!earliest->finished.load(std::memory_order_relaxed)) {
                    earliest->interrupted.store(true, std::memory_order_relaxed);
                    QJSEngine *engine = earliest->engine;
                    // setInterrupted() is thread-safe by design; the engine
                    // remains owned by the applying thread until it
                    // unregisters (which removes this entry first).
                    if (engine)
                        engine->setInterrupted(true);
                }
                h.entries.erase(std::remove(h.entries.begin(), h.entries.end(), earliest),
                                h.entries.end());
            }
        }).detach();
        return true;
    }();
    Q_UNUSED(started);
    return *hub;
}
struct WatchdogRegistration {
    std::shared_ptr<WatchdogState> state;
    ~WatchdogRegistration()
    {
        if (!state)
            return;
        state->finished.store(true, std::memory_order_relaxed);
        WatchdogHub &hub = watchdogHub();
        {
            std::lock_guard lock(hub.mutex);
            hub.entries.erase(std::remove(hub.entries.begin(), hub.entries.end(), state),
                              hub.entries.end());
        }
        hub.wake.notify_all();
    }
};
} // namespace

ScriptActionManager::ScriptActionManager(QObject *parent)
    : QObject(parent)
{
    reload();
}

QString ScriptActionManager::actionsDir()
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    // AppDataLocation is ~/.local/share/egoboard
    // Fallback to GenericDataLocation/egoboard if needed
    if (base.isEmpty())
        return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
            + QStringLiteral("/egoboard/actions");
    return base + QStringLiteral("/actions");
}

QString ScriptActionManager::manifestPath()
{
    return QDir(actionsDir()).filePath(kManifestName);
}

bool ScriptActionManager::actionsDirIsTrusted(const QString &dirPath)
{
    const QFileInfo info(dirPath);
    if (info.isSymLink() || !info.isDir())
        return false;
    if (info.ownerId() != uint(::getuid()))
        return false;
    const QFile::Permissions perms = info.permissions();
    return !(perms & (QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup
                      | QFile::ReadOther | QFile::WriteOther | QFile::ExeOther));
}

bool ScriptActionManager::isTrustedScriptFile(const QFileInfo &info)
{
    if (info.isSymLink() || !info.isFile())
        return false;
    if (info.ownerId() != uint(::getuid()))
        return false;
    const QFile::Permissions perms = info.permissions();
    if (perms & (QFile::WriteGroup | QFile::WriteOther))
        return false;
    // The approval manifest is a "<64-hex> <id>" line format: an id with
    // whitespace would desync the line (the entry drops out on every reload)
    // and an embedded newline could inject an arbitrary allowlist line. Only
    // plain [A-Za-z0-9._-] names can be pinned.
    const QString id = info.completeBaseName();
    if (id.isEmpty() || id.size() > 128)
        return false;
    for (const QChar c : id) {
        const ushort u = c.unicode();
        const bool plain = (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z')
            || (u >= '0' && u <= '9') || u == '.' || u == '_' || u == '-';
        if (!plain)
            return false;
    }
    return true;
}

bool ScriptActionManager::ensureTrustedActionsDir(const QString &dirPath)
{
    if (!QDir().mkpath(dirPath)) {
        m_problems << QObject::tr("Cannot create the actions folder %1; no scripts loaded.")
                          .arg(dirPath);
        return false;
    }
    // Owner-only, always: another user must never be able to plant scripts.
    QFile::setPermissions(dirPath, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    if (!actionsDirIsTrusted(dirPath)) {
        m_problems << QObject::tr("The actions folder %1 is not owned by this user or is "
                                 "accessible to others; no scripts loaded.")
                          .arg(dirPath);
        return false;
    }
    return true;
}

QString ScriptActionManager::exampleSource()
{
    return QStringLiteral(
        "// Egoboard script action — local, offline, sandboxed (QJSEngine)\n"
        "// File: ~/.local/share/egoboard/actions/<name>.js\n"
        "// Required: function transform(text) { return ...; }\n"
        "// Optional: var meta = { label: \"My Action\", match: \"^\\\\s*\\\\{\" };\n"
        "//   match is a JS regex string — empty or missing means always shown.\n"
        "// No file/network access — only pure string transforms.\n"
        "\n"
        "function transform(text) {\n"
        "  // Example: pretty-print JSON if possible, else return trimmed\n"
        "  try {\n"
        "    const obj = JSON.parse(text);\n"
        "    return JSON.stringify(obj, null, 2);\n"
        "  } catch (e) {\n"
        "    return text.trim();\n"
        "  }\n"
        "}\n"
        "\n"
        "var meta = {\n"
        "  label: \"Pretty JSON\",\n"
        "  match: \"^\\\\s*[\\\\{\\\\[]\"\n"
        "};\n");
}

QString ScriptActionManager::preprocessSource(const QString &source)
{
    QString out = source;
    // Strip ES module `export` so QJSEngine can evaluate the file.
    // Handles: export function, export const/var/let, export default function, export { ... }
    static const QRegularExpression exportDefaultRe(QStringLiteral(R"(^\s*export\s+default\s+)"), QRegularExpression::MultilineOption);
    static const QRegularExpression exportRe(QStringLiteral(R"(^\s*export\s+)"), QRegularExpression::MultilineOption);
    out.remove(exportDefaultRe);
    out.remove(exportRe);
    // Remove `export { ... };` lines (module re-exports not needed)
    static const QRegularExpression exportBlockRe(QStringLiteral(R"(^\s*export\s*\{[^}]*\}\s*;?\s*$)"), QRegularExpression::MultilineOption);
    out.remove(exportBlockRe);
    // `const transform = ...` / `let transform = ...` are lexically scoped to
    // the evaluated script and never appear on the global object; promote them
    // to `var` so arrow-function transforms are callable.
    static const QRegularExpression lexicalTransformRe(
        QStringLiteral(R"(^(\s*)(?:const|let)(\s+transform\s*=))"),
        QRegularExpression::MultilineOption);
    out.replace(lexicalTransformRe, QStringLiteral("\\1var\\2"));
    return out;
}

ScriptAction ScriptActionManager::parseMeta(const QString &id, const QString &filePath, const QString &source)
{
    ScriptAction a;
    a.id = id;
    a.filePath = filePath;
    a.label = id;
    // Function declarations, function expressions and arrow functions.
    static const QRegularExpression transformRe(QStringLiteral(
        R"((function\s+transform\s*\()|(\btransform\s*=\s*(?:function\b|async\s+function\b|\([^)]*\)\s*=>|[A-Za-z_$][\w$]*\s*=>)))"));
    a.hasTransform = transformRe.match(source).hasMatch();

    // Quick parse of meta.label and meta.match without executing JS (fast, no engine)
    // Supports: var meta = { label: "X", match: "Y" } or const meta = { ... }
    static const QRegularExpression labelRe(QStringLiteral(R"(meta\s*=\s*\{[^}]*label\s*:\s*[\"']([^\"']+)[\"'])"));
    static const QRegularExpression matchRe(QStringLiteral(R"(meta\s*=\s*\{[^}]*match\s*:\s*[\"']([^\"']*)[\"'])"));
    // Also support regex literal: match: /^\s*\{/
    static const QRegularExpression matchRegexRe(QStringLiteral(R"(meta\s*=\s*\{[^}]*match\s*:\s*/((?:\\/|[^/])+)/)"));

    auto lm = labelRe.match(source);
    if (lm.hasMatch()) {
        a.label = lm.captured(1);
    } else {
        // Capitalize id for fallback: my-action -> My Action
        QString pretty = id;
        pretty.replace(QLatin1Char('-'), QLatin1Char(' '));
        pretty.replace(QLatin1Char('_'), QLatin1Char(' '));
        bool cap = true;
        for (int i = 0; i < pretty.size(); ++i) {
            if (cap && pretty.at(i).isLetter()) { pretty[i] = pretty.at(i).toUpper(); cap = false; }
            else if (pretty.at(i).isSpace()) cap = true;
            else pretty[i] = pretty.at(i).toLower();
        }
        a.label = pretty;
        if (a.label.isEmpty()) a.label = id;
    }
    auto mm = matchRe.match(source);
    if (mm.hasMatch()) {
        a.matchPattern = mm.captured(1);
    } else {
        auto mr = matchRegexRe.match(source);
        if (mr.hasMatch()) a.matchPattern = mr.captured(1);
    }
    return a;
}

void ScriptActionManager::reload()
{
    m_actions.clear();
    m_problems.clear();
    const QString dirPath = actionsDir();
    if (!ensureTrustedActionsDir(dirPath))
        return; // untrusted actions folder: nothing from it is loaded

    ApprovedHashes approved = loadApprovedHashes(dirPath);
    bool manifestDirty = false;

    const QDir dir(dirPath);
    const QFileInfoList files = dir.entryInfoList(
        QStringList() << QStringLiteral("*.js"),
        QDir::Files | QDir::Readable | QDir::NoSymLinks, QDir::Name);
    for (const QFileInfo &fi : files) {
        if (fi.size() > kMaxFileBytes) continue;
        if (!isTrustedScriptFile(fi)) {
            m_problems << QObject::tr("Script \"%1\" is not owned by this user or is writable "
                                     "by others; not loaded.")
                              .arg(fi.completeBaseName());
            continue;
        }
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
        // Cap the read too, not just the size check: the file can grow between
        // the entryInfoList scan and this open.
        const QByteArray raw = f.read(kMaxFileBytes + 1);
        f.close();
        if (raw.size() > kMaxFileBytes) continue;
        const QString source = QString::fromUtf8(raw);
        if (source.trimmed().isEmpty()) continue;
        const QString id = fi.completeBaseName();

        // Per-script hash allowlist: approved content must not change
        // silently. A modified file stops running until the manifest is
        // reset (delete manifestPath() to re-approve everything).
        const QByteArray hash = hashScript(raw);
        if (approved.contains(id) && approved.value(id) != hash) {
            m_problems << QObject::tr("Script \"%1\" changed since it was approved; not "
                                     "loaded (delete %2 to re-approve).")
                              .arg(id, manifestPath());
            continue;
        }

        ScriptAction a = parseMeta(id, fi.absoluteFilePath(), source);
        // Only list files that at least define transform (otherwise not an action)
        if (!a.hasTransform) continue;
        if (!approved.contains(id)) {
            // First sight of a trusted file: approve and pin its content.
            approved.insert(id, hash);
            manifestDirty = true;
        }
        // matchPattern validation: bounded and must compile, so a planted
        // edit cannot persist a pathological pattern.
        if (a.matchPattern.size() > kMaxMatchPatternChars
            || !QRegularExpression(a.matchPattern).isValid()) {
            m_problems << QObject::tr("Script \"%1\": the match pattern is invalid or longer "
                                     "than %2 characters; it is ignored.")
                              .arg(id)
                              .arg(kMaxMatchPatternChars);
            a.matchPattern.clear();
        }
        a.source = preprocessSource(source);
        m_actions.append(a);
    }
    if (manifestDirty)
        saveApprovedHashes(dirPath, approved);
}

bool ScriptActionManager::hasAction(const QString &id) const
{
    for (const auto &a : m_actions) if (a.id == id) return true;
    return false;
}

ScriptActionManager::Result ScriptActionManager::apply(const QString &id, const QString &input) const
{
    if (input.size() > kMaxInputBytes) {
        return {false, {}, QObject::tr("Input too large for script transform (>256 kB)")};
    }
    const ScriptAction *action = nullptr;
    for (const auto &a : m_actions) {
        if (a.id == id) { action = &a; break; }
    }
    if (!action) {
        return {false, {}, QObject::tr("Script not found: %1").arg(id)};
    }

    QJSEngine engine;
    // No exposure of file/network APIs — engine starts clean.

    // Watchdog: the shared hub thread interrupts runaway loops
    // (while (true) {}) after kExecutionTimeoutMs. Registration is RAII so
    // every early return unregisters before the engine is destroyed.
    auto state = std::make_shared<WatchdogState>();
    state->engine = &engine;
    state->deadline = std::chrono::steady_clock::now()
        + std::chrono::milliseconds(kExecutionTimeoutMs);
    {
        WatchdogHub &hub = watchdogHub();
        std::lock_guard lock(hub.mutex);
        hub.entries.push_back(state);
    }
    watchdogHub().wake.notify_all();
    // Declared after `engine` so it is destroyed first (unregister, then tear
    // down the engine) on every return path.
    const WatchdogRegistration registration{state};
    const auto timedOut = [&]() -> Result {
        return {false, {}, QObject::tr("Script timed out after %1 ms").arg(kExecutionTimeoutMs)};
    };

    const QJSValue evalRes = engine.evaluate(action->source, action->filePath);
    if (state->interrupted.load(std::memory_order_relaxed))
        return timedOut();
    if (evalRes.isError()) {
        return {false, {}, QObject::tr("Script error at %1: %2").arg(evalRes.property(QStringLiteral("lineNumber")).toString(), evalRes.toString())};
    }
    QJSValue fn = engine.globalObject().property(QStringLiteral("transform"));
    if (!fn.isCallable()) {
        return {false, {}, QObject::tr("Script has no function transform(text)")};
    }
    const QJSValueList args = { QJSValue(input) };
    const QJSValue res = fn.call(args);
    if (state->interrupted.load(std::memory_order_relaxed))
        return timedOut();
    if (res.isError()) {
        return {false, {}, QObject::tr("transform() error at %1: %2").arg(res.property(QStringLiteral("lineNumber")).toString(), res.toString())};
    }
    if (res.isUndefined() || res.isNull())
        return {true, {}, {}};
    const QString output = res.toString();
    if (output.size() > kMaxOutputChars)
        return {false, {}, QObject::tr("Script output too large (>1 MB)")};
    return {true, output, {}};
}
