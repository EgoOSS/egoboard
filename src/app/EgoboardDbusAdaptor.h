#pragma once

#include "EntryRow.h"

#include <QDBusContext>
#include <QElapsedTimer>
#include <QObject>
#include <QStringList>

class IClipboardStorage;

/**
 * @brief Minimal D-Bus adaptor for KRunner / automation.
 *
 * Exposes org.egoboard.Egoboard at /org/egoboard/Egoboard.
 *   Search(query, limit)          → "id\tpreview" rows (plain scripting)
 *   SearchDetailed(query, limit)  → EntryRow rows with type/app/window/pinned
 *   Preview(id)                   → the entry text, for a preview panel
 *   Paste(id) / Copy(id)          → put an entry on the clipboard (Copy does not
 *                                   simulate a paste keystroke)
 *   Pin(id, pinned) / Delete(id)  → KRunner's per-match actions
 * Local only, no network. Callers on the session bus must run as the same
 * UID as this process; other UIDs are denied. Sensitive entries are never
 * disclosed over D-Bus (skipped in Search, empty Preview).
 */
class EgoboardDbusAdaptor : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.egoboard.Egoboard")
public:
    explicit EgoboardDbusAdaptor(IClipboardStorage *storage, QObject *parent = nullptr);
    bool registerService();

signals:
    void pasteRequested(qint64 id);
    void copyRequested(qint64 id);
    void pinRequested(qint64 id, bool pinned);
    void deleteRequested(qint64 id);
    void showQuickPasteRequested();
    void showWindowRequested();
    void cursorPosReported(int x, int y); // rounded, from KWin scripting (Wayland)

public slots:
    // Returns previews (joined as "id<TAB>preview" strings) for quick scripting.
    Q_SCRIPTABLE QStringList Search(const QString &query, int limit);
    // Richer variant of Search(): one EntryRow per entry (see EntryRow.h).
    Q_SCRIPTABLE QStringList SearchDetailed(const QString &query, int limit);
    // The entry's text (capped), for previews. Empty when the id is unknown.
    Q_SCRIPTABLE QString Preview(qint64 id);
    Q_SCRIPTABLE bool Paste(qint64 id);
    // Clipboard only: no keystroke is simulated, so it is safe from KRunner.
    Q_SCRIPTABLE bool Copy(qint64 id);
    // Returns false when the entry does not exist (KRunner actions report that).
    Q_SCRIPTABLE bool Pin(qint64 id, bool pinned);
    Q_SCRIPTABLE bool Delete(qint64 id);
    // Ensures the main window is visible and active.
    Q_SCRIPTABLE bool ShowWindow();
    // Opens the quick-paste popup at the cursor (automation / debugging).
    Q_SCRIPTABLE bool ShowQuickPaste();
    // KWin scripting reports the global cursor position here (Wayland).
    // The script rounds the coordinates so they arrive as D-Bus integers.
    Q_SCRIPTABLE void ReportCursorPos(int x, int y);
    int Ping(int v) { return v; }

private:
    bool entryExists(qint64 id) const;
    // Token bucket for read calls from the session bus (in-process calls are free).
    bool takeReadToken();
    // Same-UID peer check for session-bus callers. Direct (non-D-Bus)
    // in-process calls are allowed (tests, local wiring).
    bool isCallerAuthorized() const;

    IClipboardStorage *m_storage = nullptr;
    double m_readTokens = 0.0;
    QElapsedTimer m_readClock;
};
