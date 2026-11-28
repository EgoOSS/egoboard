#pragma once

#include <QFileInfo>
#include <QObject>
#include <QString>
#include <QVector>

struct ScriptAction {
    QString id; // filename without extension
    QString label;
    QString filePath;
    QString source; // preprocessed at reload time; apply() never re-reads the file
    QString matchPattern; // regex string from meta.match, may be empty
    bool hasTransform = false;
};

/**
 * @brief Loads and executes user JS transforms from ~/.local/share/egoboard/actions
 *
 * Sandbox: QJSEngine with no file/network globals and no exposed Qt/C++ objects.
 * The file is capped at 64 kB, the input at 256 kB, and execution is interrupted
 * by a watchdog thread once it exceeds a 2 s budget, so a runaway loop cannot
 * freeze the GUI. The result is capped at 1 MB. Supports both CommonJS
 * `function transform(text){}` and ES `export function transform` forms by
 * stripping `export` before evaluation.
 *
 * Trust boundary (security hardening): the actions folder must be owned by
 * this user and is forced to 0700; every script file must be owner-only
 * writable. Each script's content hash is pinned in an allowlist manifest
 * (manifestPath()): new files that pass the trust checks are approved on
 * first sight, a file whose content later changes stops running until the
 * manifest is reset — so a planted edit cannot persist a pathological
 * `matchPattern` (which is additionally length-bounded and must compile).
 * The manifest is tamper-evidence against persistence, not a defense against
 * a same-UID attacker who can rewrite the manifest too.
 */
class ScriptActionManager : public QObject {
    Q_OBJECT
public:
    explicit ScriptActionManager(QObject *parent = nullptr);

    void reload();
    QVector<ScriptAction> actions() const { return m_actions; }
    bool hasAction(const QString &id) const;

    // Problems found while loading (untrusted folder, changed script,
    // rejected match pattern) — surfaced by Settings ▸ Automation and tests.
    QStringList problems() const { return m_problems; }

    struct Result {
        bool ok = false;
        QString output;
        QString error;
    };
    Result apply(const QString &id, const QString &input) const;

    static QString actionsDir();
    // The per-script hash allowlist ("approved hashes") inside actionsDir().
    static QString manifestPath();
    static QString exampleSource(); // returns JS template for a new action

    // Trust checks (security hardening), exposed for tests: the folder must
    // be a real directory owned by this user and inaccessible to others; a
    // script file must be a regular file owned by this user and not writable
    // by anyone else.
    static bool actionsDirIsTrusted(const QString &dirPath);
    static bool isTrustedScriptFile(const QFileInfo &info);

private:
    // Creates the actions folder if needed, forces it owner-only (0700) and
    // records a problem (returning false) when it cannot be trusted.
    bool ensureTrustedActionsDir(const QString &dirPath);
    static QString preprocessSource(const QString &source);
    static ScriptAction parseMeta(const QString &id, const QString &filePath, const QString &source);

    QVector<ScriptAction> m_actions;
    QStringList m_problems;
};
