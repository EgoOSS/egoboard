#pragma once

#include <QByteArray>
#include <QDeadlineTimer>
#include <QVector>

// One hash-based dedup gate shared by the QClipboard and data-control capture
// paths (security hardening, P1). Before egoboard writes the clipboard itself
// it registers the record hash that write will produce; both capture paths
// then drop any capture whose hash matches a registered self-write inside a
// short monotonic window.
//
// Matching by hash (instead of a "the next change event is mine" token or a
// blanket per-path deadline) means a genuine user copy that interleaves with
// a paste-back is never swallowed, and the one shared gate covers whichever
// capture path sees the echo — the old per-path pair could miss the other
// path entirely.
//
// Entries are not consumed on match: one self-write can legitimately be seen
// by both capture paths, and re-suppressing the same hash inside the window
// is harmless (the content is already in history). Captures that do not match
// a registered self-write are never suppressed.
class CaptureGate {
public:
    // Monotonic grace window for a registered self-write: long enough for the
    // capture debounce plus the Wayland data-control read round trip, short
    // enough that a later genuine re-copy of the same content is recorded
    // again.
    static constexpr int kGraceMs = 2500;

    void expectOwnChange(const QByteArray &recordHash, int graceMs = kGraceMs)
    {
        if (recordHash.isEmpty())
            return;
        prune();
        for (Entry &entry : m_entries) {
            if (entry.hash == recordHash) {
                entry.deadline = QDeadlineTimer(graceMs);
                return;
            }
        }
        if (m_entries.size() >= kMaxEntries)
            m_entries.removeFirst();
        m_entries.append({recordHash, QDeadlineTimer(graceMs)});
    }

    bool suppressIfOwn(const QByteArray &recordHash) const
    {
        if (recordHash.isEmpty())
            return false;
        prune();
        for (const Entry &entry : m_entries) {
            if (entry.hash == recordHash)
                return true;
        }
        return false;
    }

private:
    struct Entry {
        QByteArray hash;
        QDeadlineTimer deadline;
    };
    static constexpr int kMaxEntries = 8;

    void prune() const
    {
        m_entries.removeIf([](const Entry &entry) { return entry.deadline.hasExpired(); });
    }

    mutable QVector<Entry> m_entries;
};
