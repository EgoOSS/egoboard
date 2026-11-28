#pragma once

#include <KConfigWatcher>

#include <QObject>
#include <QString>

class QFileSystemWatcher;
class QTimer;

// Watches the desktop's kdeglobals, where Plasma keeps the active color scheme
// ([General] ColorScheme) and the active icon theme ([Icons] Theme). Switching
// either in System Settings then reaches the running app, which re-reads the
// scheme files and repaints instead of waiting for a restart.
//
// Two channels on purpose: KDE's own change notification (what System Settings
// sends) and a filesystem watch for writers that stay silent, such as a config
// file replaced by hand or by a script.
class SystemThemeWatcher : public QObject {
    Q_OBJECT
public:
    explicit SystemThemeWatcher(QObject *parent = nullptr);

    // True when a kdeglobals notification touches a theme key. An empty key list
    // means the writer did not name the keys, so the change is assumed relevant.
    static bool touchesTheme(const QString &group, const QByteArrayList &keys);

    // Content fingerprint of the watched file (security hardening): mtime+size
    // collides when the file is rewritten in place with the same size, and
    // both are attacker-controlled anyway; hashing the (bounded) content
    // cannot collide like that.
    static QString fingerprintOf(const QString &path);

    // True when the theme ids currently named in kdeglobals are well-formed
    // (empty or plain ids). The change signal is unauthenticated — any
    // same-UID writer can churn kdeglobals — so every trigger re-reads and
    // re-validates the ids before the app is woken up.
    static bool activeThemeIdsValid();

signals:
    void changed();

private:
    void armFileWatch();
    void onFileActivity();
    // Validate-then-emit, rate limited (see the .cpp).
    void triggerChecked();

    KConfigWatcher::Ptr m_configWatcher;
    QFileSystemWatcher *m_fileWatcher = nullptr;
    QTimer *m_coalesce = nullptr;
    QTimer *m_rateLimit = nullptr;
    bool m_pendingEmit = false;
    QString m_lastFingerprint; // last seen state of kdeglobals
};
