#pragma once

// In-memory IClipboardStorage test fixture: lets a consumer run entirely
// against the storage seam instead of the concrete SQLite StorageManager
// (P5-13 seam-coverage acceptance). The documented StorageManager contract is
// mirrored where consumers observe it:
//   - insertOrUpdate dedups on hash: use_count bumped, incoming payload and
//     metadata win, timestamp only moves forward, a pin is never dropped and
//     existing OCR text survives a copy that carries none;
//   - fetchSummary returns list-view fields only (no text/blob/ocr payload,
//     hasBlob reflects payload presence);
//   - fetchPage applies the FilterSpec dimensions with keyset cursors per
//     sort mode. Text matching is a simplification: case-insensitive
//     substring over the active scope (no FTS tokenization, quoted phrases
//     or OR-groups) — sufficient for the seam contract, not for search
//     semantics, which tst_searchengine covers against the real engine.

#include "IClipboardStorage.h"

#include <QDateTime>
#include <QHash>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

class FakeClipboardStorage final : public IClipboardStorage {
public:
    using IClipboardStorage::IClipboardStorage;

    const ClipboardRecord *recordById(qint64 id) const
    {
        for (const ClipboardRecord &entry : m_entries) {
            if (entry.id == id)
                return &entry;
        }
        return nullptr;
    }

    qint64 insertOrUpdate(const ClipboardRecord &record, bool *updatedExisting = nullptr) override
    {
        if (updatedExisting)
            *updatedExisting = false;
        if (record.hash.isEmpty())
            return 0; // callers always hash the payload; refuse ambiguous rows

        // A payload-less copy must not wipe a stored blob (mirror of the
        // StorageManager CASE WHEN :has_blob guard).
        const bool hasPayload = record.hasBlob && !record.blobData.isEmpty();

        for (ClipboardRecord &entry : m_entries) {
            if (entry.hash != record.hash)
                continue;
            entry.timestamp = qMax(entry.timestamp, record.timestamp);
            entry.useCount += 1;
            entry.sourceApp = record.sourceApp;
            entry.sourceWindow = record.sourceWindow;
            entry.preview = record.preview;
            entry.sizeBytes = record.sizeBytes;
            entry.textData = record.textData;
            if (hasPayload)
                entry.blobData = record.blobData;
            entry.hasBlob = !entry.blobData.isEmpty();
            entry.sensitive = record.sensitive;
            entry.pinned = entry.pinned || record.pinned;
            if (!record.ocrText.isEmpty())
                entry.ocrText = record.ocrText;
            if (updatedExisting)
                *updatedExisting = true;
            emit entryTouched(entry.id);
            return entry.id;
        }

        ClipboardRecord stored = record;
        stored.id = m_nextId++;
        stored.useCount = 0;
        stored.hasBlob = hasPayload;
        if (!hasPayload)
            stored.blobData.clear();
        m_entries.append(stored);
        emit entryAdded(stored.id);
        return stored.id;
    }

    QVector<ClipboardRecord> fetchPage(const FilterSpec &filter, const PageCursor &cursor,
                                       int limit, bool *hasMore = nullptr,
                                       bool *regexIncomplete = nullptr) const override
    {
        if (hasMore)
            *hasMore = false;
        if (regexIncomplete)
            *regexIncomplete = false;
        if (limit <= 0)
            return {};

        QVector<ClipboardRecord> matching;
        matching.reserve(m_entries.size());
        for (const ClipboardRecord &entry : m_entries) {
            if (matchesFilter(entry, filter))
                matching.append(entry);
        }
        applySortOrder(matching, filter.sortMode);
        if (cursor.valid)
            matching = pageAfter(matching, filter.sortMode, cursor);

        // Pages carry list-view fields only, like the real summary SELECT
        // (no text_data / ocr_text / blob payload).
        QVector<ClipboardRecord> page;
        page.reserve(qMin(limit, matching.size()));
        for (int i = 0; i < matching.size() && page.size() < limit; ++i) {
            ClipboardRecord summary = matching.at(i);
            summary.textData.clear();
            summary.ocrText.clear();
            summary.blobData.clear();
            summary.hasBlob = !matching.at(i).blobData.isEmpty();
            page.append(summary);
        }
        if (matching.size() > limit && hasMore)
            *hasMore = true;
        return page;
    }

    bool fetchFull(qint64 id, ClipboardRecord *out) const override
    {
        const ClipboardRecord *entry = recordById(id);
        if (!entry || !out)
            return false;
        *out = *entry;
        return true;
    }

    bool fetchSummary(qint64 id, ClipboardRecord *out) const override
    {
        const ClipboardRecord *entry = recordById(id);
        if (!entry || !out)
            return false;
        *out = *entry;
        out->textData.clear();
        out->blobData.clear();
        out->ocrText.clear();
        out->hasBlob = !entry->blobData.isEmpty();
        return true;
    }

    bool remove(qint64 id) override
    {
        for (int i = 0; i < m_entries.size(); ++i) {
            if (m_entries.at(i).id == id) {
                m_entries.remove(i);
                m_entryTags.remove(id);
                m_entryGroups.remove(id);
                emit entriesRemoved({id});
                return true;
            }
        }
        return false;
    }

    int removeEntries(const QList<qint64> &ids) override
    {
        const QSet<qint64> wanted(ids.cbegin(), ids.cend());
        QList<qint64> removed;
        for (int i = m_entries.size() - 1; i >= 0; --i) {
            if (wanted.contains(m_entries.at(i).id)) {
                removed.append(m_entries.at(i).id);
                m_entryTags.remove(m_entries.at(i).id);
                m_entryGroups.remove(m_entries.at(i).id);
                m_entries.remove(i);
            }
        }
        if (!removed.isEmpty())
            emit entriesRemoved(removed);
        return removed.size();
    }

    int clearHistory(bool includePinned) override
    {
        QList<qint64> removed;
        for (int i = m_entries.size() - 1; i >= 0; --i) {
            if (includePinned || !m_entries.at(i).pinned) {
                removed.append(m_entries.at(i).id);
                m_entryTags.remove(m_entries.at(i).id);
                m_entryGroups.remove(m_entries.at(i).id);
                m_entries.remove(i);
            }
        }
        if (!removed.isEmpty())
            emit entriesRemoved(removed);
        emit storageReset();
        return removed.size();
    }

    bool setPinned(qint64 id, bool pinned) override
    {
        ClipboardRecord *entry = mutableRecord(id);
        if (!entry)
            return false;
        entry->pinned = pinned;
        emit pinnedChanged(id, pinned);
        return true;
    }

    bool setOcrText(qint64 id, const QString &ocrText) override
    {
        ClipboardRecord *entry = mutableRecord(id);
        if (!entry)
            return false;
        entry->ocrText = ocrText;
        return true;
    }

    bool touchEntry(qint64 id) override
    {
        ClipboardRecord *entry = mutableRecord(id);
        if (!entry)
            return false;
        entry->timestamp = QDateTime::currentMSecsSinceEpoch();
        entry->useCount += 1;
        emit entryTouched(id);
        return true;
    }

    QStringList allTags() const override
    {
        QStringList names;
        for (auto it = m_tagNames.cbegin(), end = m_tagNames.cend(); it != end; ++it)
            names.append(it.value());
        return names;
    }

    QStringList tagsForEntry(qint64 entryId) const override
    {
        QStringList names;
        const QSet<QString> tags = m_entryTags.value(entryId);
        for (const QString &tag : tags)
            names.append(m_tagNames.value(tag, tag));
        return names;
    }

    bool addTag(qint64 entryId, const QString &tag) override
    {
        if (!recordById(entryId) || tag.trimmed().isEmpty())
            return false;
        const QString key = tag.trimmed().toLower();
        if (!m_tagNames.contains(key))
            m_tagNames.insert(key, tag.trimmed());
        m_entryTags[entryId].insert(key);
        return true;
    }

    bool removeTag(qint64 entryId, const QString &tag) override
    {
        if (!recordById(entryId))
            return false;
        m_entryTags[entryId].remove(tag.trimmed().toLower());
        return true;
    }

    QList<SavedSearch> savedSearches() const override { return m_savedSearches; }

    qint64 addSavedSearch(const QString &name, const FilterSpec &filter) override
    {
        if (name.trimmed().isEmpty())
            return 0;
        for (SavedSearch &search : m_savedSearches) {
            if (search.name.compare(name, Qt::CaseInsensitive) == 0) {
                search.filter = filter;
                return search.id;
            }
        }
        SavedSearch search;
        search.id = m_nextSavedSearchId++;
        search.name = name;
        search.filter = filter;
        m_savedSearches.append(search);
        return search.id;
    }

    bool removeSavedSearch(qint64 id) override
    {
        for (int i = 0; i < m_savedSearches.size(); ++i) {
            if (m_savedSearches.at(i).id == id) {
                m_savedSearches.remove(i);
                return true;
            }
        }
        return false;
    }

    QStringList sourceApps() const override
    {
        QSet<QString> apps;
        for (const ClipboardRecord &entry : m_entries) {
            if (!entry.sourceApp.isEmpty())
                apps.insert(entry.sourceApp);
        }
        return QStringList(apps.cbegin(), apps.cend());
    }

    StorageStats stats() const override
    {
        StorageStats result;
        result.entryCount = m_entries.size();
        for (const ClipboardRecord &entry : m_entries) {
            result.totalBytes += entry.sizeBytes;
            result.pinnedCount += entry.pinned ? 1 : 0;
            result.imageCount += entry.type == ContentType::Image ? 1 : 0;
            result.ocrCount += !entry.ocrText.isEmpty() ? 1 : 0;
            result.sensitiveCount += entry.sensitive ? 1 : 0;
        }
        return result;
    }

    int enforceDiskCap(qint64 maxBytes) override
    {
        QList<qint64> victims;
        qint64 total = 0;
        for (const ClipboardRecord &entry : m_entries)
            total += entry.sizeBytes;
        if (total <= maxBytes)
            return 0;
        for (const ClipboardRecord &entry : oldestNonPinnedFirst()) {
            if (total <= maxBytes)
                break;
            victims.append(entry.id);
            total -= entry.sizeBytes;
        }
        return victims.isEmpty() ? 0 : removeEntries(victims);
    }

    int enforceMaxEntries(qint64 maxEntries) override
    {
        const QList<ClipboardRecord> ordered = oldestNonPinnedFirst();
        int excess = static_cast<int>(m_entries.size() - qMin<qint64>(maxEntries, m_entries.size()));
        if (excess <= 0)
            return 0;
        QList<qint64> victims;
        for (const ClipboardRecord &entry : ordered) {
            if (excess-- == 0)
                break;
            victims.append(entry.id);
        }
        return victims.isEmpty() ? 0 : removeEntries(victims);
    }

    // Fixture helpers beyond the interface (used by tests to arrange state).
    void assignEntry(qint64 entryId, qint64 groupId) { m_entryGroups[entryId].insert(groupId); }
    void unassignEntry(qint64 entryId, qint64 groupId) { m_entryGroups[entryId].remove(groupId); }

private:
    ClipboardRecord *mutableRecord(qint64 id)
    {
        for (ClipboardRecord &entry : m_entries) {
            if (entry.id == id)
                return &entry;
        }
        return nullptr;
    }

    bool matchesFilter(const ClipboardRecord &entry, const FilterSpec &filter) const
    {
        if (!filter.searchText.isEmpty()
            && !matchesScope(entry, filter.searchText, filter.searchScope))
            return false;
        if (!filter.excludeText.isEmpty()
            && matchesScope(entry, filter.excludeText, FilterSpec::SearchScope::All))
            return false;
        if (!filter.regexText.isEmpty()) {
            const QRegularExpression pattern(filter.regexText);
            if (!pattern.isValid() || !matchesScope(entry, pattern, filter.searchScope))
                return false;
        }
        if (filter.contentType >= 0 && static_cast<int>(entry.type) != filter.contentType)
            return false;
        if (filter.fromMs > 0 && entry.timestamp < filter.fromMs)
            return false;
        if (filter.toMs > 0 && entry.timestamp > filter.toMs)
            return false;
        if (!filter.sourceApp.isEmpty() && entry.sourceApp != filter.sourceApp)
            return false;
        if (filter.groupId.has_value() && !m_entryGroups.value(entry.id).contains(filter.groupId.value()))
            return false;
        if (filter.pinnedOnly && !entry.pinned)
            return false;
        if (filter.sensitiveOnly && !entry.sensitive)
            return false;
        if (filter.hasOcrOnly && entry.ocrText.isEmpty())
            return false;
        // Entry must carry EVERY requested tag (AND, case-insensitive).
        const QSet<QString> entryTags = m_entryTags.value(entry.id);
        for (const QString &tag : filter.tags) {
            if (!entryTags.contains(tag.trimmed().toLower()))
                return false;
        }
        return true;
    }

    bool matchesScope(const ClipboardRecord &entry, const QString &needle,
                      FilterSpec::SearchScope scope) const
    {
        const auto contains = [&needle](const QString &haystack) {
            return haystack.contains(needle, Qt::CaseInsensitive);
        };
        switch (scope) {
        case FilterSpec::SearchScope::Preview:
            return contains(entry.preview);
        case FilterSpec::SearchScope::FullText:
            return contains(entry.textData);
        case FilterSpec::SearchScope::Ocr:
            return contains(entry.ocrText);
        case FilterSpec::SearchScope::All:
        default:
            return contains(entry.preview) || contains(entry.textData) || contains(entry.ocrText);
        }
    }

    bool matchesScope(const ClipboardRecord &entry, const QRegularExpression &pattern,
                      FilterSpec::SearchScope scope) const
    {
        const auto has = [&pattern](const QString &haystack) {
            return haystack.contains(pattern);
        };
        switch (scope) {
        case FilterSpec::SearchScope::Preview:
            return has(entry.preview);
        case FilterSpec::SearchScope::FullText:
            return has(entry.textData);
        case FilterSpec::SearchScope::Ocr:
            return has(entry.ocrText);
        case FilterSpec::SearchScope::All:
        default:
            return has(entry.preview) || has(entry.textData) || has(entry.ocrText);
        }
    }

    static void applySortOrder(QVector<ClipboardRecord> &rows, FilterSpec::SortMode mode)
    {
        switch (mode) {
        case FilterSpec::SortMode::Oldest:
            std::sort(rows.begin(), rows.end(), [](const ClipboardRecord &a, const ClipboardRecord &b) {
                if (a.timestamp != b.timestamp)
                    return a.timestamp < b.timestamp;
                return a.id < b.id;
            });
            break;
        case FilterSpec::SortMode::MostUsed:
            std::sort(rows.begin(), rows.end(), [](const ClipboardRecord &a, const ClipboardRecord &b) {
                if (a.useCount != b.useCount)
                    return a.useCount > b.useCount;
                if (a.timestamp != b.timestamp)
                    return a.timestamp > b.timestamp;
                return a.id > b.id;
            });
            break;
        case FilterSpec::SortMode::Newest:
        default:
            std::sort(rows.begin(), rows.end(), [](const ClipboardRecord &a, const ClipboardRecord &b) {
                if (a.timestamp != b.timestamp)
                    return a.timestamp > b.timestamp;
                return a.id > b.id;
            });
            break;
        }
    }

    // Drops everything at or after the cursor row, mirroring the keyset
    // predicates in StorageManager::fetchPageSql.
    static QVector<ClipboardRecord> pageAfter(const QVector<ClipboardRecord> &rows,
                                              FilterSpec::SortMode mode, const PageCursor &cursor)
    {
        QVector<ClipboardRecord> result;
        result.reserve(rows.size());
        for (const ClipboardRecord &row : rows) {
            bool after = false;
            switch (mode) {
            case FilterSpec::SortMode::Oldest:
                after = row.timestamp > cursor.timestampMs
                    || (row.timestamp == cursor.timestampMs && row.id > cursor.id);
                break;
            case FilterSpec::SortMode::MostUsed:
                after = row.useCount < cursor.useCount
                    || (row.useCount == cursor.useCount
                        && (row.timestamp < cursor.timestampMs
                            || (row.timestamp == cursor.timestampMs && row.id < cursor.id)));
                break;
            case FilterSpec::SortMode::Newest:
            default:
                after = row.timestamp < cursor.timestampMs
                    || (row.timestamp == cursor.timestampMs && row.id < cursor.id);
                break;
            }
            if (after)
                result.append(row);
        }
        return result;
    }

    QList<ClipboardRecord> oldestNonPinnedFirst() const
    {
        QList<ClipboardRecord> candidates;
        for (const ClipboardRecord &entry : m_entries) {
            if (!entry.pinned)
                candidates.append(entry);
        }
        std::sort(candidates.begin(), candidates.end(),
                  [](const ClipboardRecord &a, const ClipboardRecord &b) {
                      if (a.timestamp != b.timestamp)
                          return a.timestamp < b.timestamp;
                      return a.id < b.id;
                  });
        return candidates;
    }

    QVector<ClipboardRecord> m_entries;
    QHash<qint64, QSet<QString>> m_entryTags; // lowercased tag names per entry
    QHash<QString, QString> m_tagNames; // lowercased key -> first-used spelling
    QList<SavedSearch> m_savedSearches;
    QHash<qint64, QSet<qint64>> m_entryGroups;
    qint64 m_nextId = 1;
    qint64 m_nextSavedSearchId = 1;
};
