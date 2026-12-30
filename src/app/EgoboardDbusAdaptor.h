#pragma once

#include "EntryRow.h"

#include <QDBusAbstractAdaptor>
#include <QDBusContext>
#include <QElapsedTimer>
#include <QObject>
#include <QStringList>

class IClipboardStorage;
class EgoboardReadAdaptor;
class EgoboardControlAdaptor;

/**
 * @brief Minimal D-Bus service for KRunner / automation.
 *
 * Exposes two interfaces at /org/egoboard/Egoboard — the checked-in contract
 * lives in data/org.egoboard.Egoboard.xml:
 *   org.egoboard.Egoboard         (read)     Search / SearchDetailed / Preview
 *                                            / Ping
 *   org.egoboard.Egoboard.Control (control)  Paste / Copy / Pin / Delete /
 *                                            ShowWindow / ShowQuickPaste /
 *                                            ReportCursorPos
 *
 * The split is a security boundary, not cosmetics:
 *   - Read callers on the session bus must run as the same UID as this
 *     process and are rate-limited (token bucket). Sensitive entries are
 *     never disclosed (skipped in Search, empty Preview).
 *   - Control callers must be same-UID *and* a known automation client at a
 *     trusted install path (KRunner, KWin scripting, a second egoboard
 *     instance — see isTrustedControlClient()), so a random same-UID process
 *     cannot drive paste/copy/pin/delete or open windows.
 * Direct (non-D-Bus) in-process calls bypass the transport checks and are
 * used by tests and local wiring. Local only, no network.
 */
class EgoboardDbusAdaptor : public QObject {
    Q_OBJECT
public:
    explicit EgoboardDbusAdaptor(IClipboardStorage *storage, QObject *parent = nullptr);
    ~EgoboardDbusAdaptor() override;
    bool registerService();

    // --- org.egoboard.Egoboard (read) implementation ---
    // Returns previews (joined as "id<TAB>preview" strings) for quick scripting.
    QStringList Search(const QString &query, int limit);
    // Richer variant of Search(): one EntryRow per entry (see EntryRow.h).
    QStringList SearchDetailed(const QString &query, int limit);
    // The entry's text (capped), for previews. Empty when the id is unknown.
    QString Preview(qint64 id);
    int Ping(int v) const { return v; }

    // --- org.egoboard.Egoboard.Control (control) implementation ---
    bool Paste(qint64 id);
    // Clipboard only: no keystroke is simulated, so it is safe from KRunner.
    bool Copy(qint64 id);
    // Returns false when the entry does not exist (KRunner actions report that).
    bool Pin(qint64 id, bool pinned);
    bool Delete(qint64 id);
    // Ensures the main window is visible and active.
    bool ShowWindow();
    // Opens the quick-paste popup at the cursor (automation / debugging).
    bool ShowQuickPaste();
    // KWin scripting reports the global cursor position here (Wayland).
    // The script rounds the coordinates so they arrive as D-Bus integers.
    void ReportCursorPos(int x, int y);

    bool entryExists(qint64 id) const;

    // Control-interface caller allowlist (security hardening): a session-bus
    // caller must not only share our UID, its process must be one of the
    // known automation clients — KRunner's per-match actions, KWin scripting
    // (ReportCursorPos), or a second egoboard instance (ShowWindow fallback).
    // The executable path is what /proc/<pid>/exe resolves to. The basename
    // alone is not trusted (a same-UID copy named /tmp/egoboard or
    // /tmp/krunner would match it): the canonical path must be a system
    // install root (/usr, /opt, /snap, Nix store, Flatpak), or our own running
    // binary. Paths under /tmp, /dev/shm, /run/user or the home directory are refused. This stops
    // non-targeted same-UID callers (scripts, renamed binaries); same-UID
    // code with direct file access can already read the database itself.
    static bool isTrustedControlClient(const QString &executablePath);

    // Pure metadata policy for a LIVE control caller's executable inode
    // (checked via open()+fstat() on /proc/<pid>/exe's target, never via a
    // path-string stat race): regular file, not group/other writable, and
    // root-owned when under a system install root (our own running binary is
    // exempt from root ownership so development builds in $HOME still work,
    // while still requiring non-group/other-writable permissions). Path-only
    // identification is not strong against malicious same-UID code (which
    // already owns this user's data); this narrows accidental/spoofed callers
    // and writable-binary replacement.
    static bool isTrustedExecutableStat(const QString &canonicalPath, quint32 ownerId,
                                        bool regularFile, bool groupOrOtherWritable);

    // Method-level control authorization. Beyond the client allowlist, KWin
    // is trusted only for ReportCursorPos: its scripting bridge can be driven
    // by any same-UID process, so granting it Paste/Delete/... is a confused
    // deputy. methodName is the D-Bus member name; executablePath is the
    // resolved /proc/<pid>/exe target.
    static bool controlMethodAllowed(const QString &methodName,
                                     const QString &executablePath);

signals:
    void pasteRequested(qint64 id);
    void copyRequested(qint64 id);
    void pinRequested(qint64 id, bool pinned);
    void deleteRequested(qint64 id);
    void showQuickPasteRequested();
    void showWindowRequested();
    void cursorPosReported(int x, int y); // rounded, from KWin scripting (Wayland)

private:
    IClipboardStorage *m_storage = nullptr;
    EgoboardReadAdaptor *m_read = nullptr;
    EgoboardControlAdaptor *m_control = nullptr;
};

/**
 * @brief org.egoboard.Egoboard — the read-only interface.
 *
 * Session-bus callers must be the same UID and are token-bucket limited
 * (KRunner queries on every keystroke; the sustained rate only stops a
 * same-UID script from scraping the history in a tight loop).
 */
class EgoboardReadAdaptor : public QDBusAbstractAdaptor, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.egoboard.Egoboard")
public:
    explicit EgoboardReadAdaptor(EgoboardDbusAdaptor *service);

public slots:
    Q_SCRIPTABLE QStringList Search(const QString &query, int limit);
    Q_SCRIPTABLE QStringList SearchDetailed(const QString &query, int limit);
    Q_SCRIPTABLE QString Preview(qint64 id);
    Q_SCRIPTABLE int Ping(int v);

private:
    // Same-UID peer check for session-bus callers. Direct (non-D-Bus)
    // in-process calls are allowed (tests, local wiring).
    bool isCallerAuthorized() const;
    // Token bucket for read calls from the session bus (in-process calls are free).
    bool takeReadToken();

    EgoboardDbusAdaptor *m_service = nullptr;
    double m_readTokens = 0.0;
    QElapsedTimer m_readClock;
};

/**
 * @brief org.egoboard.Egoboard.Control — the control interface.
 *
 * Paste/Copy/Pin/Delete and the window/automation entry points. Session-bus
 * callers must be same-UID *and* one of the trusted automation clients (see
 * EgoboardDbusAdaptor::isTrustedControlClient); a random same-UID process is
 * refused with AccessDenied.
 */
class EgoboardControlAdaptor : public QDBusAbstractAdaptor, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.egoboard.Egoboard.Control")
public:
    explicit EgoboardControlAdaptor(EgoboardDbusAdaptor *service);

public slots:
    Q_SCRIPTABLE bool Paste(qint64 id);
    Q_SCRIPTABLE bool Copy(qint64 id);
    Q_SCRIPTABLE bool Pin(qint64 id, bool pinned);
    Q_SCRIPTABLE bool Delete(qint64 id);
    Q_SCRIPTABLE bool ShowWindow();
    Q_SCRIPTABLE bool ShowQuickPaste();
    Q_SCRIPTABLE void ReportCursorPos(int x, int y);

private:
    // Same-UID + trusted-client check for session-bus callers. Direct
    // (non-D-Bus) in-process calls are allowed (tests, local wiring).
    bool isCallerAuthorized() const;

    EgoboardDbusAdaptor *m_service = nullptr;
};
