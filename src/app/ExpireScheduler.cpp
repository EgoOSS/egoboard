#include "ExpireScheduler.h"

#include "SettingsManager.h"
#include "StorageManager.h"

#include <QDateTime>
#include <QScopeGuard>

namespace {
constexpr int kIntervalMs = 15 * 60 * 1000; // 15 minutes
constexpr int kCaptureDebounceMs = 30 * 1000; // idle 30s after the last capture
} // namespace

ExpireScheduler::ExpireScheduler(StorageManager *storage, SettingsManager *settings,
                                 QObject *parent)
    : QObject(parent)
    , m_storage(storage)
    , m_settings(settings)
{
    m_timer.setInterval(kIntervalMs);
    connect(&m_timer, &QTimer::timeout, this, &ExpireScheduler::applyRules);
    m_captureDebounce.setSingleShot(true);
    m_captureDebounce.setInterval(kCaptureDebounceMs);
    connect(&m_captureDebounce, &QTimer::timeout, this, &ExpireScheduler::applyRules);
}

void ExpireScheduler::start()
{
    m_timer.start();
    applyRules(); // catch anything that aged out while egoboard wasn't running
}

QList<qint64> ExpireScheduler::takeLastExpiredIds()
{
    QList<qint64> victims = m_lastExpiredIds;
    m_lastExpiredIds.clear();
    return victims;
}

void ExpireScheduler::applyRules()
{
    // The 15-min timer and the post-capture debounce can both be queued while
    // a sweep runs; a nested call (e.g. an expired() handler that restarts
    // the debounce synchronously) must not sweep twice in one turn.
    if (m_applying)
        return;
    if (!m_storage || !m_settings)
        return;
    const QList<ExpireRule> rules = m_settings->expireRules();
    if (rules.isEmpty())
        return;
    m_applying = true;
    const QScopeGuard guard([this] { m_applying = false; });
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QList<qint64> victims;
    for (const ExpireRule &rule : rules) {
        if (!rule.isValid())
            continue;
        const qint64 cutoff = now - rule.ageSeconds * 1000;
        victims.append(m_storage->expireEntriesToTrash(cutoff, rule.contentType,
                                                       rule.sourceAppWildcard, rule.keepPinned));
    }
    if (victims.isEmpty())
        return;
    // Preserve victims across runs: a second sweep before takeLastExpiredIds()
    // is consumed (window hidden, toast pending) must not drop the first
    // sweep's undo ids. Deduplicate defensively: the same id cannot be
    // trashed twice, but overlapping rules already sweep each row once.
    for (const qint64 id : victims) {
        if (!m_lastExpiredIds.contains(id))
            m_lastExpiredIds.append(id);
    }
    emit expired(m_lastExpiredIds.size());
}

void ExpireScheduler::scheduleAfterCapture()
{
    m_captureDebounce.start();
}