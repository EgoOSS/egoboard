#include "StorageManager.h"

#include "DatabaseSchema.h"
#include "SearchEngine.h"

#include <QDateTime>
#include <QDebug>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>

#include <atomic>

namespace {

// Regular-expression search is a guarded fallback: a page fetch scans at most
// this many rows (in small batches, so payloads never arrive in one huge query)
// and matches at most this many characters per field. Together these bound the
// work a pathological pattern can cause on the GUI thread.
constexpr int kRegexScanCap = 20000;
constexpr int kRegexBatch = 200;
constexpr int kRegexMaxSubjectChars = 20000;
// Wall-clock budget per regex page fetch. QRegularExpression exposes no public
// PCRE2 match-limit setter, but PCRE2's default match limit stops a single
// pathological match in ~40 ms; checking elapsed time per row bounds a page to
// budget + one match (~190 ms worst case) instead of 20,000 slow matches.
constexpr qint64 kRegexTimeBudgetMs = 150;

// U11 trash retention: soft-deleted rows stay restorable for an hour (far past
// the 5 s toast undo window, as crash-session grace), then are purged lazily
// on the next soft-delete and at open. Trash is invisible to history, stats,
// dedup and caps meanwhile.
constexpr qint64 kTrashRetentionMs = 3600 * 1000;
// A single page is bounded so a future caller cannot request an
// unbounded result set and stall the GUI thread; pagers use smaller pages.
constexpr int kMaxPageLimit = 500;

// Broad FTS match sets: below this share of the history SQLite's FTS-driven
// plan (fetch every match, sort it for one keyset page) stays cheap; at or
// above it walking the active sort index is faster and avoids a GUI-thread
// stall while scrolling a filtered list (see ftsMatchesAreBroad).
constexpr qint64 kBroadFtsDivisor = 20; // hint at >= 5% of the history
constexpr qint64 kBroadFtsMinMatches = 1000;

bool matchesRegex(const ClipboardRecord &row, const QRegularExpression &regex,
                  FilterSpec::SearchScope scope, bool *subjectTruncated)
{
    const auto hit = [&regex, subjectTruncated](const QString &text) {
        if (text.isEmpty())
            return false;
        if (text.size() > kRegexMaxSubjectChars && subjectTruncated)
            *subjectTruncated = true;
        return regex
            .match(text.size() > kRegexMaxSubjectChars ? text.left(kRegexMaxSubjectChars) : text)
            .hasMatch();
    };
    switch (scope) {
    case FilterSpec::SearchScope::Preview:
        return hit(row.preview);
    case FilterSpec::SearchScope::FullText:
        return hit(row.textData);
    case FilterSpec::SearchScope::Ocr:
        return hit(row.ocrText);
    case FilterSpec::SearchScope::All:
    default:
        return hit(row.preview) || hit(row.textData) || hit(row.ocrText);
    }
}

// SQLCipher databases begin with a random salt, not SQLite's plaintext magic;
// a file without that header can only be read after PRAGMA key.
bool fileLooksEncrypted(const QString &path)
{
    QFile file(path);
    if (!file.exists() || file.size() < 16)
        return false;
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray header = file.read(16);
    return header.size() == 16 && !header.startsWith(QByteArrayLiteral("SQLite format 3"));
}

// History holds passwords/tokens: the database and its WAL sidecars must
// stay owner-only regardless of the process umask (typically 022 -> 0644).
void lockDownDatabaseFiles(const QString &databasePath)
{
    const QStringList files{
        databasePath,
        databasePath + QStringLiteral("-wal"),
        databasePath + QStringLiteral("-shm"),
    };
    for (const QString &path : files) {
        if (QFile::exists(path))
            QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    }
}

// Removes a database file and its WAL sidecars (conversion staging).
void removeDatabaseFiles(const QString &path)
{
    QFile::remove(path);
    QFile::remove(path + QStringLiteral("-wal"));
    QFile::remove(path + QStringLiteral("-shm"));
}

} // namespace

StorageManager::StorageManager(const QString &databasePath, QObject *parent)
    : IClipboardStorage(parent)
    , m_path(databasePath)
{
    static std::atomic_int connectionCounter{0};
    m_connectionName =
        QStringLiteral("egoboard-history-%1").arg(connectionCounter.fetch_add(1));
    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    m_db.setDatabaseName(databasePath);
    if (!m_db.open()) {
        // Journald logs keep only the file name, never the full directory path.
        qWarning("egoboard: cannot open database %s: %s",
                 qPrintable(QFileInfo(databasePath).fileName()),
                 qPrintable(m_db.lastError().text()));
        return;
    }
    lockDownDatabaseFiles(databasePath);
    if (fileLooksEncrypted(databasePath)) {
        // The schema cannot be touched before the key is applied; setEncryptionKey()
        // runs it once the database is readable.
        return;
    }
    DatabaseSchema::ensure(m_db);
    // Drop trash left over by crashed sessions past the retention bound.
    purgeTrash(QDateTime::currentMSecsSinceEpoch() - kTrashRetentionMs);
    lockDownDatabaseFiles(databasePath); // WAL sidecars appear after ensure()
}

StorageManager::~StorageManager()
{
    // Cached statements reference the connection; drop them before closing.
    clearPrepared();
    const QString connectionName = m_connectionName;
    if (m_db.isOpen())
        m_db.close();
    m_db = QSqlDatabase(); // release the handle before removing the connection
    QSqlDatabase::removeDatabase(connectionName);
}

qint64 StorageManager::databaseFileSize() const
{
    return QFile::exists(m_path) ? QFile(m_path).size() : 0;
}

bool StorageManager::beginTransaction()
{
    // An inner rollback inside a bulk already discarded the SQLite transaction.
    // Never open standalone transactions inside that aborted bulk: doing so
    // would auto-commit later rows individually past the rollback/cancel.
    if (m_bulkDepth > 0 && (m_bulkAborted || m_transactionDepth <= 0))
        return false;
    if (m_transactionDepth > 0) {
        ++m_transactionDepth; // join the open transaction (SQLite does not nest)
        return true;
    }
    if (!m_db.transaction())
        return false;
    m_transactionDepth = 1;
    return true;
}

bool StorageManager::commitTransaction()
{
    if (m_transactionDepth <= 0 || m_bulkAborted)
        return false;
    if (m_transactionDepth > 1) {
        --m_transactionDepth;
        return true; // the outermost scope still owns the transaction
    }
    if (!m_db.commit()) {
        // SQLite keeps the transaction active on a failed COMMIT (e.g. BUSY):
        // roll back explicitly so depth 0 never coexists with an open tx.
        m_db.rollback();
        m_transactionDepth = 0;
        if (m_bulkDepth > 0)
            m_bulkAborted = true;
        return false;
    }
    m_transactionDepth = 0;
    return true;
}

void StorageManager::rollbackTransaction()
{
    if (m_transactionDepth > 0) {
        m_db.rollback();
        m_transactionDepth = 0; // a failure discards the whole (possibly nested) unit
    }
    if (m_bulkDepth > 0)
        m_bulkAborted = true;
}

bool StorageManager::beginBulk()
{
    if (m_bulkDepth > 0) {
        if (m_bulkAborted)
            return false;
        ++m_bulkDepth;
        return true;
    }
    m_bulkAborted = false;
    if (!beginTransaction())
        return false;
    m_bulkDepth = 1;
    return true;
}

QSqlQuery &StorageManager::preparedStatement(const QString &sql) const
{
    const auto it = m_prepared.find(sql);
    if (it != m_prepared.cend())
        return *it->second;
    auto statement = std::make_unique<QSqlQuery>(m_db);
    statement->prepare(sql);
    // Heap-owned: a stable address for the connection's lifetime.
    return *m_prepared.emplace(sql, std::move(statement)).first->second;
}

bool StorageManager::endBulk(bool commit)
{
    if (m_bulkDepth <= 0)
        return false;
    if (--m_bulkDepth > 0) {
        if (!commit)
            rollbackTransaction(); // inner abort poisons the outer unit too
        return commit && !m_bulkAborted;
    }

    if (!commit || m_bulkAborted || m_transactionDepth <= 0) {
        const bool failedCommit = commit; // wanted commit, but unit must roll back
        m_bulkAborted = false;
        if (m_transactionDepth > 0) {
            m_db.rollback();
            m_transactionDepth = 0;
        }
        // Other managers sharing this connection (notably BookmarkManager)
        // may have emitted model notifications inside the transaction. Make
        // views reload after rollback so any cached derived state is restored.
        emit storageReset();
        return !failedCommit;
    }
    if (!commitTransaction()) {
        m_bulkAborted = false;
        emit storageReset(); // reload after the rollback above
        return false;
    }
    return true;
}

void StorageManager::resetPreparedStatements()
{
    m_prepared.clear();
    m_ftsAvailable.reset();
}

void StorageManager::notifyStorageReset()
{
    // Out-of-band imports/restores can change tables and schema behind cached
    // statements; drop them before telling views to reload.
    resetPreparedStatements();
    emit storageReset();
}

qint64 StorageManager::insertOrUpdate(const ClipboardRecord &record, bool *updatedExisting)
{
    if (updatedExisting)
        *updatedExisting = false;
    if (!m_db.isOpen())
        return 0;

    // A capture may claim a binary payload while carrying no bytes (e.g. a
    // failed image read). Treat it as payload-less so a re-copy can never
    // overwrite the stored PNG with an empty BLOB.
    const bool hasPayload = record.hasBlob && !record.blobData.isEmpty();

    if (!beginTransaction()) {
        qWarning("egoboard: cannot begin transaction: %s", qPrintable(m_db.lastError().text()));
        return 0;
    }

    const QString hashText = QString::fromLatin1(record.hash);
    {
        QSqlQuery &find = preparedStatement(
            QStringLiteral("SELECT id FROM entries WHERE content_hash = :h LIMIT 1"));
        // The column is TEXT; hashes are hex, so bind them as text to match
        // both older normalized rows and new ones (BLOB binds would not).
        find.bindValue(QStringLiteral(":h"), hashText);
        if (!find.exec()) {
            qWarning("egoboard: duplicate lookup failed: %s", qPrintable(find.lastError().text()));
            rollbackTransaction();
            return 0;
        }
        if (find.next()) {
            const qint64 existingId = find.value(0).toLongLong();
            // Dedup touch: the latest copy wins for payload and metadata, but
            // the timestamp only moves forward - copying an old entry again
            // must not sink it in Newest order. Pin and sensitive flag are
            // sticky (MAX): a later unflagged import/copy must never make a
            // sensitive row eligible for non-sensitive export. Existing OCR
            // text survives a copy that carries none.
            QSqlQuery &touch = preparedStatement(QStringLiteral(
                "UPDATE entries SET"
                " timestamp_ms = MAX(timestamp_ms, :ts),"
                " use_count = use_count + 1,"
                " source_app = :app, source_window = :win,"
                " preview = :preview, size_bytes = :size,"
                " text_data = :text,"
                " blob_data = CASE WHEN :has_blob THEN :blob ELSE blob_data END,"
                " sensitive = MAX(sensitive, :sensitive),"
                " pinned = MAX(pinned, :pinned),"
                " ocr_text = CASE WHEN :ocr != '' THEN :ocr ELSE ocr_text END"
                " WHERE id = :id"));
            touch.bindValue(QStringLiteral(":ts"), record.timestamp);
            touch.bindValue(QStringLiteral(":app"), record.sourceApp);
            touch.bindValue(QStringLiteral(":win"), record.sourceWindow);
            touch.bindValue(QStringLiteral(":preview"), record.preview);
            touch.bindValue(QStringLiteral(":size"), record.sizeBytes);
            touch.bindValue(QStringLiteral(":text"), record.textData);
            touch.bindValue(QStringLiteral(":has_blob"), hasPayload ? 1 : 0);
            touch.bindValue(QStringLiteral(":blob"), record.blobData);
            touch.bindValue(QStringLiteral(":sensitive"), record.sensitive ? 1 : 0);
            touch.bindValue(QStringLiteral(":pinned"), record.pinned ? 1 : 0);
            touch.bindValue(QStringLiteral(":ocr"), record.ocrText);
            touch.bindValue(QStringLiteral(":id"), existingId);
            if (!touch.exec() || !commitTransaction()) {
                qWarning("egoboard: duplicate update failed: %s",
                         qPrintable(touch.lastError().text()));
                rollbackTransaction();
                return 0;
            }
            if (updatedExisting)
                *updatedExisting = true;
            if (!signalsSuppressed())
                emit entryTouched(existingId);
            return existingId;
        }
    }

    QSqlQuery &insert = preparedStatement(QStringLiteral(
        "INSERT INTO entries (timestamp_ms, content_type, content_hash, text_data, blob_data,"
        " preview, size_bytes, pinned, sensitive, use_count, source_app, source_window, ocr_text)"
        " VALUES (:ts, :type, :h, :text, :blob, :preview, :size, :pinned, :sensitive, 0, :app, :win, :ocr)"));
    insert.bindValue(QStringLiteral(":ts"), record.timestamp);
    insert.bindValue(QStringLiteral(":type"), static_cast<int>(record.type));
    insert.bindValue(QStringLiteral(":h"), hashText);
    insert.bindValue(QStringLiteral(":text"), record.textData);
    insert.bindValue(QStringLiteral(":blob"),
                     hasPayload ? QVariant(record.blobData) : QVariant());
    insert.bindValue(QStringLiteral(":preview"), record.preview);
    insert.bindValue(QStringLiteral(":size"), record.sizeBytes);
    insert.bindValue(QStringLiteral(":pinned"), record.pinned ? 1 : 0);
    insert.bindValue(QStringLiteral(":sensitive"), record.sensitive ? 1 : 0);
    insert.bindValue(QStringLiteral(":app"), record.sourceApp);
    insert.bindValue(QStringLiteral(":win"), record.sourceWindow);
    insert.bindValue(QStringLiteral(":ocr"), record.ocrText);
    if (!insert.exec()) {
        qWarning("egoboard: insert failed: %s", qPrintable(insert.lastError().text()));
        rollbackTransaction();
        return 0;
    }
    if (!commitTransaction()) {
        qWarning("egoboard: insert commit failed: %s", qPrintable(m_db.lastError().text()));
        rollbackTransaction();
        return 0;
    }

    const qint64 id = insert.lastInsertId().toLongLong();
    if (!signalsSuppressed())
        emit entryAdded(id);
    return id;
}

QVector<ClipboardRecord> StorageManager::fetchPage(const FilterSpec &filter, const PageCursor &cursor,
                                                   int limit, bool *hasMore,
                                                   bool *regexIncomplete) const
{
    if (hasMore)
        *hasMore = false;
    if (regexIncomplete)
        *regexIncomplete = false;
    if (!m_db.isOpen() || limit <= 0)
        return {};
    limit = qMin(limit, kMaxPageLimit);
    if (filter.regexText.isEmpty())
        return fetchPageSql(filter, cursor, limit, hasMore, false);
    return fetchPageRegex(filter, cursor, limit, hasMore, regexIncomplete);
}

QVector<ClipboardRecord> StorageManager::fetchPageRegex(const FilterSpec &filter,
                                                        const PageCursor &cursor, int limit,
                                                        bool *hasMore, bool *regexIncomplete) const
{
    if (regexIncomplete)
        *regexIncomplete = false;
    if (filter.regexText.size() > 200) {
        qWarning("egoboard: regex search rejected because the pattern exceeds 200 characters");
        // Surface the rejection instead of an empty-looking "no matches"
        // result: the list model shows its incomplete-results state.
        if (regexIncomplete)
            *regexIncomplete = true;
        return {};
    }
    QRegularExpression regex(filter.regexText);
    if (!regex.isValid()) {
        qWarning("egoboard: regex search rejected: %s", qPrintable(regex.errorString()));
        if (regexIncomplete)
            *regexIncomplete = true;
        return {};
    }

    FilterSpec plain = filter;
    plain.regexText.clear();

    QVector<ClipboardRecord> matches;
    matches.reserve(limit);
    PageCursor scan = cursor;
    int scanned = 0;
    bool sourceHasMore = false;
    bool warnedLongSubject = false;
    bool anySubjectTruncated = false;
    bool budgetExceeded = false;
    QElapsedTimer regexBudget;
    regexBudget.start();
    while (scanned < kRegexScanCap) {
        bool batchHasMore = false;
        const int batchSize = qMin(kRegexBatch, kRegexScanCap - scanned);
        const QVector<ClipboardRecord> batch =
            fetchPageSql(plain, scan, batchSize, &batchHasMore, true);
        if (batch.isEmpty())
            break;
        scanned += batch.size();
        for (const ClipboardRecord &row : batch) {
            if (regexBudget.elapsed() > kRegexTimeBudgetMs) {
                budgetExceeded = true;
                break;
            }
            bool subjectTruncated = false;
            const bool matched = matchesRegex(row, regex, filter.searchScope, &subjectTruncated);
            if (subjectTruncated && !warnedLongSubject) {
                qWarning("egoboard: regex search checks only the first %d characters per field",
                         kRegexMaxSubjectChars);
                warnedLongSubject = true;
            }
            if (subjectTruncated)
                anySubjectTruncated = true;
            if (!matched)
                continue;
            if (matches.size() == limit) {
                if (hasMore)
                    *hasMore = true; // found one match past the page
                return matches;
            }
            matches.append(row);
        }
        if (budgetExceeded)
            break;
        sourceHasMore = batchHasMore;
        if (!batchHasMore)
            break;
        const ClipboardRecord &last = batch.constLast();
        scan = PageCursor{true, last.timestamp, last.id, last.useCount};
    }
    if (budgetExceeded) {
        qWarning("egoboard: regex search stopped at the %lld ms time budget; results may be incomplete",
                 static_cast<long long>(kRegexTimeBudgetMs));
    } else if (scanned >= kRegexScanCap && sourceHasMore) {
        qWarning("egoboard: regex search scan reached the %d-row limit; results may be incomplete",
                 kRegexScanCap);
    }
    if (budgetExceeded || (scanned >= kRegexScanCap && sourceHasMore) || anySubjectTruncated) {
        if (regexIncomplete)
            *regexIncomplete = true;
    }
    return matches;
}

bool StorageManager::ftsMatchesAreBroad(const QString &ftsQuery) const
{
    // MAX(id) tracks the history size closely enough for a threshold and is an
    // O(1) index lookup; sparse ids after deletions only overestimate the
    // corpus, which makes the threshold more conservative (never unsafe).
    QSqlQuery sizeQuery(m_db);
    if (!sizeQuery.exec(QStringLiteral("SELECT MAX(id) FROM entries"))
        || !sizeQuery.next())
        return false;
    const qint64 historySize = sizeQuery.value(0).toLongLong();
    if (historySize <= 0)
        return false;
    const qint64 threshold = qMax(kBroadFtsMinMatches, historySize / kBroadFtsDivisor);
    // Bounded probe: ask whether the match set reaches the threshold without
    // counting every match.
    QSqlQuery probe(m_db);
    probe.prepare(QStringLiteral(
        "SELECT 1 FROM entries_fts WHERE entries_fts MATCH :q LIMIT 1 OFFSET :skip"));
    probe.bindValue(QStringLiteral(":q"), ftsQuery);
    probe.bindValue(QStringLiteral(":skip"), threshold - 1);
    if (!probe.exec())
        return false;
    return probe.next();
}

QVector<ClipboardRecord> StorageManager::fetchPageSql(const FilterSpec &filter,
                                                      const PageCursor &cursor, int limit,
                                                      bool *hasMore, bool includeText) const
{
    QVector<ClipboardRecord> results;
    if (hasMore)
        *hasMore = false;
    if (!m_db.isOpen() || limit <= 0)
        return results;

    QStringList where;
    QHash<QString, QVariant> binds; // unique named placeholders :w0, :w1, ...
    int bindIndex = 0;
    const auto addBind = [&binds, &bindIndex](const QVariant &value) {
        const QString name = QStringLiteral(":w%1").arg(bindIndex++);
        binds.insert(name, value);
        return name;
    };

    const bool hasTextQuery = !filter.searchText.isEmpty() || !filter.excludeText.isEmpty();
    // Cached probe: tableExists + a probe query would otherwise run for every
    // fetch with a text query (i.e. per keystroke). The table outlives clears
    // and imports; the cache is invalidated wherever entries/FTS are wiped.
    if (!m_ftsAvailable.has_value())
        m_ftsAvailable = SearchEngine::isFtsAvailable(m_db);
    const bool ftsAvailable = hasTextQuery && *m_ftsAvailable;

    // LIKE fallback for one term, restricted to the active search scope.
    const auto likeMatch = [&](const QString &placeholder) -> QString {
        switch (filter.searchScope) {
        case FilterSpec::SearchScope::Preview:
            return QStringLiteral("preview LIKE %1 ESCAPE '\\'").arg(placeholder);
        case FilterSpec::SearchScope::FullText:
            return QStringLiteral("text_data LIKE %1 ESCAPE '\\'").arg(placeholder);
        case FilterSpec::SearchScope::Ocr:
            return QStringLiteral("ocr_text LIKE %1 ESCAPE '\\'").arg(placeholder);
        case FilterSpec::SearchScope::All:
        default:
            return QStringLiteral("(preview LIKE %1 ESCAPE '\\' OR text_data LIKE %1 ESCAPE '\\' OR ocr_text LIKE %1 ESCAPE '\\')")
                .arg(placeholder);
        }
    };

    QString ftsOrderIndex; // set when a broad FTS search should walk this index
    if (!filter.searchText.isEmpty()) {
        const QString ftsQuery = SearchEngine::buildFtsQuery(filter.searchText, filter.searchScope);
        if (!ftsQuery.isEmpty() && ftsAvailable) {
            const QString placeholder = addBind(ftsQuery);
            where << QStringLiteral("id IN (SELECT rowid FROM entries_fts WHERE entries_fts MATCH %1)")
                         .arg(placeholder);
            // Broad matches: without a hint SQLite joins every match and sorts
            // them in a temp B-tree before applying LIMIT, which costs >100 ms
            // at 50k entries and stalls scrolling a filtered view. Steer it
            // through the index that already provides the ORDER BY instead.
            if (ftsMatchesAreBroad(ftsQuery)) {
                ftsOrderIndex = filter.sortMode == FilterSpec::SortMode::MostUsed
                                    ? QStringLiteral("idx_entries_use_count")
                                    : QStringLiteral("idx_entries_order");
            }
        } else {
            // OR-groups: alternatives of AND terms ("a b OR c"). Each term
            // ORs the same bounded orthographic variants as the FTS builder.
            QStringList orParts;
            for (const QStringList &group : SearchEngine::orGroups(filter.searchText)) {
                QStringList andParts;
                for (const QString &term : group) {
                    QStringList variants = SearchEngine::orthographicVariants(term);
                    if (variants.isEmpty())
                        variants << term;
                    QStringList variantParts;
                    variantParts.reserve(variants.size());
                    for (const QString &variant : variants) {
                        const QString needle = QStringLiteral("%")
                            + SearchEngine::likeEscape(variant) + QStringLiteral("%");
                        variantParts << likeMatch(addBind(needle));
                    }
                    andParts << (variantParts.size() == 1
                                     ? variantParts.first()
                                     : QStringLiteral("(%1)").arg(
                                           variantParts.join(QStringLiteral(" OR "))));
                }
                if (!andParts.isEmpty())
                    orParts << QStringLiteral("(%1)").arg(andParts.join(QStringLiteral(" AND ")));
            }
            if (!orParts.isEmpty())
                where << QStringLiteral("(%1)").arg(orParts.join(QStringLiteral(" OR ")));
        }
    }
    if (!filter.excludeText.isEmpty()) {
        // Every "-term" / NOT term excludes on its own; a match anywhere drops
        // the entry, regardless of the search scope.
        for (const QStringList &group : SearchEngine::orGroups(filter.excludeText)) {
            for (const QString &term : group) {
                const QString ftsTerm = SearchEngine::buildFtsTerm(term);
                if (!ftsTerm.isEmpty() && ftsAvailable) {
                    const QString placeholder = addBind(ftsTerm);
                    where << QStringLiteral("id NOT IN (SELECT rowid FROM entries_fts WHERE entries_fts MATCH %1)")
                                 .arg(placeholder);
                    continue;
                }
                QStringList variants = SearchEngine::orthographicVariants(term);
                if (variants.isEmpty())
                    variants << term;
                // A hit on any spelling drops the row, matching FTS exclusions.
                for (const QString &variant : variants) {
                    const QString needle = QStringLiteral("%")
                        + SearchEngine::likeEscape(variant) + QStringLiteral("%");
                    const QString placeholder = addBind(needle);
                    // COALESCE: NULL NOT LIKE x is NULL, which would drop every row.
                    where << QStringLiteral(
                                 "(COALESCE(preview, '') NOT LIKE %1 ESCAPE '\\'"
                                 " AND COALESCE(text_data, '') NOT LIKE %1 ESCAPE '\\'"
                                 " AND COALESCE(ocr_text, '') NOT LIKE %1 ESCAPE '\\')")
                                 .arg(placeholder);
                }
            }
        }
    }
    if (filter.contentType >= 0)
        where << QStringLiteral("content_type = %1").arg(addBind(filter.contentType));
    if (filter.fromMs > 0)
        where << QStringLiteral("timestamp_ms >= %1").arg(addBind(filter.fromMs));
    if (filter.toMs > 0)
        where << QStringLiteral("timestamp_ms <= %1").arg(addBind(filter.toMs));
    if (!filter.sourceApp.isEmpty())
        where << QStringLiteral("source_app = %1").arg(addBind(filter.sourceApp));
    if (filter.groupId.has_value())
        where << QStringLiteral("id IN (SELECT entry_id FROM entry_groups WHERE group_id = %1)")
                     .arg(addBind(filter.groupId.value()));
    if (filter.pinnedOnly)
        where << QStringLiteral("pinned = 1");
    if (filter.sensitiveOnly)
        where << QStringLiteral("sensitive = 1");
    if (filter.hasOcrOnly)
        where << QStringLiteral("(ocr_text IS NOT NULL AND ocr_text <> '')");
    // Entry must carry EVERY tag in the filter (AND semantics via subqueries).
    for (const QString &tag : filter.tags) {
        const QString placeholder = addBind(tag);
        where << QStringLiteral(
            "id IN (SELECT et.entry_id FROM entry_tags et"
            " JOIN tags t ON t.id = et.tag_id WHERE t.name = %1 COLLATE NOCASE)")
                 .arg(placeholder);
    }
    if (cursor.valid) {
        // Keyset pagination condition follows the active sort order so pages
        // stay stable whatever the mode. When the broad-FTS hint walks a sort
        // index, row-value comparisons let SQLite seek straight to the cursor
        // instead of scanning from the top; all key columns are NOT NULL, so
        // the tuple form is equivalent to the OR form used otherwise.
        switch (filter.sortMode) {
        case FilterSpec::SortMode::Oldest: {
            const QString tsPlaceholder = addBind(cursor.timestampMs);
            const QString idPlaceholder = addBind(cursor.id);
            if (!ftsOrderIndex.isEmpty())
                where << QStringLiteral("(timestamp_ms, id) > (%1, %2)")
                             .arg(tsPlaceholder, idPlaceholder);
            else
                where << QStringLiteral("(timestamp_ms > %1 OR (timestamp_ms = %1 AND id > %2))")
                             .arg(tsPlaceholder, idPlaceholder);
            break;
        }
        case FilterSpec::SortMode::MostUsed: {
            const QString ucPlaceholder = addBind(cursor.useCount);
            const QString tsPlaceholder = addBind(cursor.timestampMs);
            const QString idPlaceholder = addBind(cursor.id);
            if (!ftsOrderIndex.isEmpty())
                where << QStringLiteral("(use_count, timestamp_ms, id) < (%1, %2, %3)")
                             .arg(ucPlaceholder, tsPlaceholder, idPlaceholder);
            else
                where << QStringLiteral(
                             "(use_count < %1 OR (use_count = %1 AND"
                             " (timestamp_ms < %2 OR (timestamp_ms = %2 AND id < %3))))")
                             .arg(ucPlaceholder, tsPlaceholder, idPlaceholder);
            break;
        }
        case FilterSpec::SortMode::Newest:
        default: {
            const QString tsPlaceholder = addBind(cursor.timestampMs);
            const QString idPlaceholder = addBind(cursor.id);
            if (!ftsOrderIndex.isEmpty())
                where << QStringLiteral("(timestamp_ms, id) < (%1, %2)")
                             .arg(tsPlaceholder, idPlaceholder);
            else
                where << QStringLiteral("(timestamp_ms < %1 OR (timestamp_ms = %1 AND id < %2))")
                             .arg(tsPlaceholder, idPlaceholder);
            break;
        }
        }
    }

    QString orderBy;
    switch (filter.sortMode) {
    case FilterSpec::SortMode::Oldest:
        orderBy = QStringLiteral(" ORDER BY timestamp_ms ASC, id ASC LIMIT :lim");
        break;
    case FilterSpec::SortMode::MostUsed:
        orderBy = QStringLiteral(" ORDER BY use_count DESC, timestamp_ms DESC, id DESC LIMIT :lim");
        break;
    case FilterSpec::SortMode::Newest:
    default:
        orderBy = QStringLiteral(" ORDER BY timestamp_ms DESC, id DESC LIMIT :lim");
        break;
    }
    QString sql = QStringLiteral(
        "SELECT id, timestamp_ms, content_type, content_hash, preview, size_bytes, pinned,"
        " sensitive, use_count, source_app, source_window,"
        " (blob_data IS NOT NULL AND LENGTH(blob_data) > 0) AS has_blob");
    if (includeText)
        sql += QStringLiteral(", text_data, ocr_text"); // regex verification
    sql += QStringLiteral(" FROM entries");
    if (!ftsOrderIndex.isEmpty())
        sql += QStringLiteral(" INDEXED BY ") + ftsOrderIndex;
    if (!where.isEmpty())
        sql += QStringLiteral(" WHERE ") + where.join(QStringLiteral(" AND "));
    sql += orderBy;

    QSqlQuery query(m_db);
    query.prepare(sql);
    for (auto it = binds.cbegin(); it != binds.cend(); ++it)
        query.bindValue(it.key(), it.value());
    query.bindValue(QStringLiteral(":lim"), limit + 1);

    if (!query.exec()) {
        qWarning("egoboard: fetchPage failed: %s", qPrintable(query.lastError().text()));
        return results;
    }
    while (query.next()) {
        if (results.size() == limit) {
            if (hasMore)
                *hasMore = true;
            break;
        }
        ClipboardRecord record = recordFromSummary(query);
        if (includeText) {
            record.textData = query.value(12).toString();
            record.ocrText = query.value(13).toString();
        }
        results.append(record);
    }
    return results;
}

QVector<ClipboardRecord> StorageManager::fetchAll(const FilterSpec &filter) const
{
    QVector<ClipboardRecord> all;
    PageCursor cursor;
    static constexpr int kPageSize = 500;
    while (true) {
        bool hasMore = false;
        const auto page = fetchPage(filter, cursor, kPageSize, &hasMore);
        if (page.isEmpty())
            break;
        all.append(page);
        if (!hasMore)
            break;
        // The cursor must carry every key the active sort compares, otherwise
        // paging past page 1 silently truncates (MostUsed also orders by
        // use_count before timestamp/id).
        cursor = PageCursor{true, page.last().timestamp, page.last().id, page.last().useCount};
    }
    return all;
}

QVector<ClipboardRecord> StorageManager::fetchAllFull(const FilterSpec &filter) const
{
    QVector<ClipboardRecord> full;
    PageCursor cursor;
    static constexpr int kPageSize = 500;
    while (true) {
        bool hasMore = false;
        const auto page = fetchPage(filter, cursor, kPageSize, &hasMore);
        if (page.isEmpty())
            break;

        // The payloads of one page are fetched in a single query; doing it per
        // entry made the export N+1 and dominated its runtime on large histories.
        QStringList placeholders;
        placeholders.reserve(page.size());
        for (int i = 0; i < page.size(); ++i)
            placeholders << QStringLiteral("?");
        QSqlQuery query(m_db);
        query.prepare(QStringLiteral(
            "SELECT id, timestamp_ms, content_type, content_hash, text_data, blob_data, preview,"
            " size_bytes, pinned, sensitive, use_count, source_app, source_window, ocr_text"
            " FROM entries WHERE id IN (%1)").arg(placeholders.join(QLatin1Char(','))));
        for (int i = 0; i < page.size(); ++i)
            query.bindValue(i, page.at(i).id);
        if (!query.exec()) {
            qWarning("egoboard: fetchAllFull page failed: %s", qPrintable(query.lastError().text()));
            break;
        }
        QHash<qint64, ClipboardRecord> byId;
        byId.reserve(page.size());
        while (query.next()) {
            ClipboardRecord record = recordFromFull(query);
            byId.insert(record.id, record);
        }
        for (const ClipboardRecord &summary : page) {
            const auto it = byId.constFind(summary.id);
            if (it != byId.constEnd())
                full.append(*it);
        }

        if (!hasMore)
            break;
        cursor = PageCursor{true, page.last().timestamp, page.last().id, page.last().useCount};
    }
    return full;
}

ClipboardRecord StorageManager::recordFromSummary(const QSqlQuery &query)
{
    ClipboardRecord record;
    record.id = query.value(0).toLongLong();
    record.timestamp = query.value(1).toLongLong();
    record.type = static_cast<ContentType>(query.value(2).toInt());
    record.hash = query.value(3).toByteArray();
    record.preview = query.value(4).toString();
    record.sizeBytes = query.value(5).toLongLong();
    record.pinned = query.value(6).toInt() != 0;
    record.sensitive = query.value(7).toInt() != 0;
    record.useCount = query.value(8).toInt();
    record.sourceApp = query.value(9).toString();
    record.sourceWindow = query.value(10).toString();
    record.hasBlob = query.value(11).toInt() != 0;
    return record;
}

ClipboardRecord StorageManager::recordFromFull(const QSqlQuery &query)
{
    ClipboardRecord record;
    record.id = query.value(0).toLongLong();
    record.timestamp = query.value(1).toLongLong();
    record.type = static_cast<ContentType>(query.value(2).toInt());
    record.hash = query.value(3).toByteArray();
    record.textData = query.value(4).toString();
    record.blobData = query.value(5).toByteArray();
    record.hasBlob = !record.blobData.isEmpty();
    record.preview = query.value(6).toString();
    record.sizeBytes = query.value(7).toLongLong();
    record.pinned = query.value(8).toInt() != 0;
    record.sensitive = query.value(9).toInt() != 0;
    record.useCount = query.value(10).toInt();
    record.sourceApp = query.value(11).toString();
    record.sourceWindow = query.value(12).toString();
    record.ocrText = query.value(13).toString();
    return record;
}

bool StorageManager::fetchFull(qint64 id, ClipboardRecord *out) const
{
    if (!m_db.isOpen() || !out)
        return false;
    QSqlQuery &query = preparedStatement(QStringLiteral(
        "SELECT id, timestamp_ms, content_type, content_hash, text_data, blob_data, preview,"
        " size_bytes, pinned, sensitive, use_count, source_app, source_window, ocr_text"
        " FROM entries WHERE id = :id"));
    query.bindValue(QStringLiteral(":id"), id);
    if (!query.exec() || !query.next()) {
        if (!query.isValid())
            qWarning("egoboard: fetchFull(%lld) failed: %s", id, qPrintable(query.lastError().text()));
        return false;
    }
    *out = recordFromFull(query);
    return true;
}

bool StorageManager::fetchSummary(qint64 id, ClipboardRecord *out) const
{
    if (!m_db.isOpen() || !out || id <= 0)
        return false;
    QSqlQuery &query = preparedStatement(QStringLiteral(
        "SELECT id, timestamp_ms, content_type, content_hash, preview, size_bytes, pinned,"
        " sensitive, use_count, source_app, source_window,"
        " (blob_data IS NOT NULL AND LENGTH(blob_data) > 0) AS has_blob"
        " FROM entries WHERE id = :id"));
    query.bindValue(QStringLiteral(":id"), id);
    if (!query.exec() || !query.next())
        return false;
    *out = recordFromSummary(query);
    return true;
}

bool StorageManager::remove(qint64 id)
{
    if (!m_db.isOpen())
        return false;
    QSqlQuery &query = preparedStatement(QStringLiteral("DELETE FROM entries WHERE id = :id"));
    query.bindValue(QStringLiteral(":id"), id);
    if (!query.exec())
        return false;
    const int removed = query.numRowsAffected();
    if (removed > 0 && !signalsSuppressed())
        emit entriesRemoved({id});
    return removed > 0;
}

int StorageManager::removeEntries(const QList<qint64> &ids)
{
    if (!m_db.isOpen() || ids.isEmpty())
        return 0;
    if (!beginTransaction()) {
        qWarning("egoboard: cannot begin transaction: %s", qPrintable(m_db.lastError().text()));
        return 0;
    }
    QList<qint64> removedIds;
    removedIds.reserve(ids.size());
    QSqlQuery &query = preparedStatement(QStringLiteral("DELETE FROM entries WHERE id = :id"));
    for (const qint64 id : ids) {
        query.bindValue(QStringLiteral(":id"), id);
        if (query.exec() && query.numRowsAffected() > 0)
            removedIds.append(id); // only rows that actually existed
    }
    if (!commitTransaction()) {
        qWarning("egoboard: removeEntries commit failed: %s",
                 qPrintable(m_db.lastError().text()));
        rollbackTransaction();
        return 0;
    }
    if (!removedIds.isEmpty() && !signalsSuppressed())
        emit entriesRemoved(removedIds);
    return removedIds.size();
}

int StorageManager::clearHistory(bool includePinned)
{
    if (!m_db.isOpen())
        return 0;
    // Collect the doomed ids first so listeners can react to exactly what was
    // removed instead of inferring it from the reset. The select and delete
    // share one transaction so a failure cannot half-clear the history.
    const QString where = includePinned ? QString() : QStringLiteral(" WHERE pinned = 0");
    if (!beginTransaction()) {
        qWarning("egoboard: cannot begin transaction: %s", qPrintable(m_db.lastError().text()));
        return 0;
    }
    QList<qint64> removedIds;
    {
        QSqlQuery select(m_db);
        if (!select.exec(QStringLiteral("SELECT id FROM entries") + where)) {
            qWarning("egoboard: clearHistory select failed: %s",
                     qPrintable(select.lastError().text()));
            rollbackTransaction();
            return 0;
        }
        while (select.next())
            removedIds.append(select.value(0).toLongLong());
    }
    if (removedIds.isEmpty()) {
        commitTransaction(); // empty transaction, nothing to report
        return 0;
    }

    QSqlQuery query(m_db);
    if (!query.exec(QStringLiteral("DELETE FROM entries") + where)) {
        qWarning("egoboard: clearHistory failed: %s", qPrintable(query.lastError().text()));
        rollbackTransaction();
        return 0;
    }
    if (!commitTransaction()) {
        qWarning("egoboard: clearHistory commit failed: %s", qPrintable(m_db.lastError().text()));
        rollbackTransaction();
        return 0;
    }
    if (!signalsSuppressed()) {
        emit entriesRemoved(removedIds);
        emit storageReset();
    }
    // Reset the cached FTS probe; the reset is where out-of-band schema
    // changes could surface. Prepared statements stay valid (table shape
    // did not change), so they are kept.
    m_ftsAvailable.reset();
    return removedIds.size();
}

bool StorageManager::setPinned(qint64 id, bool pinned)
{
    if (!m_db.isOpen())
        return false;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("UPDATE entries SET pinned = :p WHERE id = :id"));
    query.bindValue(QStringLiteral(":p"), pinned ? 1 : 0);
    query.bindValue(QStringLiteral(":id"), id);
    if (!query.exec() || query.numRowsAffected() == 0)
        return false;
    if (!signalsSuppressed())
        emit pinnedChanged(id, pinned);
    return true;
}

bool StorageManager::setOcrText(qint64 id, const QString &ocrText)
{
    if (!m_db.isOpen())
        return false;
    QSqlQuery &query = preparedStatement(QStringLiteral(
        "UPDATE entries SET ocr_text = :t WHERE id = :id"));
    query.bindValue(QStringLiteral(":t"), ocrText);
    query.bindValue(QStringLiteral(":id"), id);
    return query.exec() && query.numRowsAffected() > 0;
}

bool StorageManager::touchEntry(qint64 id)
{
    if (!m_db.isOpen() || id <= 0)
        return false;
    QSqlQuery &query = preparedStatement(QStringLiteral(
        "UPDATE entries SET timestamp_ms = :ts, use_count = use_count + 1 WHERE id = :id"));
    query.bindValue(QStringLiteral(":ts"), QDateTime::currentMSecsSinceEpoch());
    query.bindValue(QStringLiteral(":id"), id);
    if (!query.exec() || query.numRowsAffected() != 1) {
        qWarning("egoboard: touchEntry failed: %s", qPrintable(query.lastError().text()));
        return false;
    }
    if (!signalsSuppressed())
        emit entryTouched(id);
    return true;
}

QStringList StorageManager::allTags() const
{
    QStringList tags;
    if (!m_db.isOpen())
        return tags;
    QSqlQuery query(m_db);
    if (!query.exec(QStringLiteral("SELECT name FROM tags ORDER BY name COLLATE NOCASE")))
        return tags;
    while (query.next())
        tags.append(query.value(0).toString());
    return tags;
}

QStringList StorageManager::tagsForEntry(qint64 entryId) const
{
    QStringList tags;
    if (!m_db.isOpen() || entryId <= 0)
        return tags;
    QSqlQuery &query = preparedStatement(QStringLiteral(
        "SELECT t.name FROM tags t JOIN entry_tags et ON et.tag_id = t.id"
        " WHERE et.entry_id = :id ORDER BY t.name COLLATE NOCASE"));
    query.bindValue(QStringLiteral(":id"), entryId);
    if (!query.exec())
        return tags;
    while (query.next())
        tags.append(query.value(0).toString());
    return tags;
}

bool StorageManager::addTag(qint64 entryId, const QString &tag)
{
    if (!m_db.isOpen() || entryId <= 0 || tag.trimmed().isEmpty())
        return false;
    const QString name = tag.trimmed();

    if (!beginTransaction())
        return false;
    QSqlQuery insertTag(m_db);
    insertTag.prepare(QStringLiteral("INSERT OR IGNORE INTO tags (name) VALUES (:name)"));
    insertTag.bindValue(QStringLiteral(":name"), name);
    if (!insertTag.exec()) {
        qWarning("egoboard: addTag failed: %s", qPrintable(insertTag.lastError().text()));
        rollbackTransaction();
        return false;
    }
    QSqlQuery link(m_db);
    link.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO entry_tags (entry_id, tag_id)"
        " VALUES (:id, (SELECT id FROM tags WHERE name = :name COLLATE NOCASE))"));
    link.bindValue(QStringLiteral(":id"), entryId);
    link.bindValue(QStringLiteral(":name"), name);
    if (!link.exec() || !commitTransaction()) {
        qWarning("egoboard: addTag link failed: %s", qPrintable(link.lastError().text()));
        rollbackTransaction();
        return false;
    }
    return true;
}

bool StorageManager::removeTag(qint64 entryId, const QString &tag)
{
    if (!m_db.isOpen() || entryId <= 0 || tag.trimmed().isEmpty())
        return false;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "DELETE FROM entry_tags WHERE entry_id = :id"
        " AND tag_id = (SELECT id FROM tags WHERE name = :name COLLATE NOCASE)"));
    query.bindValue(QStringLiteral(":id"), entryId);
    query.bindValue(QStringLiteral(":name"), tag.trimmed());
    if (!query.exec()) {
        qWarning("egoboard: removeTag failed: %s", qPrintable(query.lastError().text()));
        return false;
    }
    if (query.numRowsAffected() <= 0)
        return false; // the entry did not carry the tag
    // Tags nobody uses anymore disappear from the list.
    QSqlQuery prune(m_db);
    prune.exec(QStringLiteral(
        "DELETE FROM tags WHERE id NOT IN (SELECT DISTINCT tag_id FROM entry_tags)"));
    return true;
}

QList<SavedSearch> StorageManager::savedSearches() const
{
    QList<SavedSearch> searches;
    if (!m_db.isOpen())
        return searches;
    QSqlQuery query(m_db);
    if (!query.exec(QStringLiteral("SELECT id, name, filter FROM saved_searches ORDER BY name COLLATE NOCASE")))
        return searches;
    while (query.next()) {
        SavedSearch search;
        search.id = query.value(0).toLongLong();
        search.name = query.value(1).toString();
        search.filter = FilterSpec::fromJsonString(query.value(2).toString());
        searches.append(search);
    }
    return searches;
}

qint64 StorageManager::addSavedSearch(const QString &name, const FilterSpec &filter)
{
    if (!m_db.isOpen() || name.trimmed().isEmpty())
        return 0;
    const QString trimmed = name.trimmed();

    // True upsert on the case-insensitive name: an existing search keeps its
    // row id, only its filter is replaced.
    QSqlQuery find(m_db);
    find.prepare(QStringLiteral(
        "SELECT id FROM saved_searches WHERE name = :name COLLATE NOCASE LIMIT 1"));
    find.bindValue(QStringLiteral(":name"), trimmed);
    if (!find.exec()) {
        qWarning("egoboard: addSavedSearch lookup failed: %s",
                 qPrintable(find.lastError().text()));
        return 0;
    }
    if (find.next()) {
        const qint64 id = find.value(0).toLongLong();
        QSqlQuery update(m_db);
        update.prepare(QStringLiteral("UPDATE saved_searches SET filter = :filter WHERE id = :id"));
        update.bindValue(QStringLiteral(":filter"), filter.toJsonString());
        update.bindValue(QStringLiteral(":id"), id);
        if (!update.exec()) {
            qWarning("egoboard: addSavedSearch update failed: %s",
                     qPrintable(update.lastError().text()));
            return 0;
        }
        return id;
    }

    QSqlQuery insert(m_db);
    insert.prepare(QStringLiteral(
        "INSERT INTO saved_searches (name, filter) VALUES (:name, :filter)"));
    insert.bindValue(QStringLiteral(":name"), trimmed);
    insert.bindValue(QStringLiteral(":filter"), filter.toJsonString());
    if (!insert.exec()) {
        qWarning("egoboard: addSavedSearch failed: %s", qPrintable(insert.lastError().text()));
        return 0;
    }
    return insert.lastInsertId().toLongLong();
}

bool StorageManager::removeSavedSearch(qint64 id)
{
    if (!m_db.isOpen() || id <= 0)
        return false;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("DELETE FROM saved_searches WHERE id = :id"));
    query.bindValue(QStringLiteral(":id"), id);
    return query.exec() && query.numRowsAffected() > 0;
}

QStringList StorageManager::sourceApps() const
{
    QStringList apps;
    if (!m_db.isOpen())
        return apps;
    QSqlQuery query(m_db);
    query.exec(QStringLiteral(
        "SELECT DISTINCT source_app FROM entries WHERE source_app IS NOT NULL AND source_app != ''"
        " ORDER BY source_app COLLATE NOCASE"));
    while (query.next())
        apps.append(query.value(0).toString());
    return apps;
}

StorageStats StorageManager::stats() const
{
    StorageStats stats;
    if (!m_db.isOpen())
        return stats;
    QSqlQuery query(m_db);
    if (query.exec(QStringLiteral("SELECT COUNT(*), COALESCE(SUM(size_bytes),0) FROM entries"))
        && query.next()) {
        stats.entryCount = query.value(0).toLongLong();
        stats.totalBytes = query.value(1).toLongLong();
    }
    if (query.exec(
            QStringLiteral("SELECT COALESCE(SUM(pinned = 1), 0),"
                           " COALESCE(SUM(content_type = %1), 0),"
                           " COALESCE(SUM(ocr_text IS NOT NULL AND ocr_text != ''), 0),"
                           " COALESCE(SUM(sensitive = 1), 0) FROM entries")
                .arg(static_cast<int>(ContentType::Image)))
        && query.next()) {
        stats.pinnedCount = query.value(0).toLongLong();
        stats.imageCount = query.value(1).toLongLong();
        stats.ocrCount = query.value(2).toLongLong();
        stats.sensitiveCount = query.value(3).toLongLong();
    }
    return stats;
}

int StorageManager::expireEntries(qint64 olderThanMs, int contentType,
                                  const QString &sourceAppWildcard, bool keepPinned)
{
    if (!m_db.isOpen() || olderThanMs <= 0)
        return 0;

    QStringList where;
    QHash<QString, QVariant> binds; // unique named placeholders :w0, :w1, ...
    int bindIndex = 0;
    const auto addBind = [&binds, &bindIndex](const QVariant &value) {
        const QString name = QStringLiteral(":w%1").arg(bindIndex++);
        binds.insert(name, value);
        return name;
    };

    where << QStringLiteral("timestamp_ms < %1").arg(addBind(olderThanMs));
    if (contentType >= 0)
        where << QStringLiteral("content_type = %1").arg(addBind(contentType));
    if (keepPinned)
        where << QStringLiteral("pinned = 0");
    if (!sourceAppWildcard.isEmpty()) {
        // Translate "firefox*" / "org.kde.*" into a LIKE pattern. Escape
        // literal backslash/%/_ FIRST so only the wildcards converted below
        // act as LIKE metacharacters.
        QString pattern = sourceAppWildcard;
        pattern.replace(QStringLiteral("\\"), QStringLiteral("\\\\"))
               .replace(QStringLiteral("%"), QStringLiteral("\\%"))
               .replace(QStringLiteral("_"), QStringLiteral("\\_"));
        pattern.replace(QStringLiteral("*"), QStringLiteral("%"));
        pattern.replace(QStringLiteral("?"), QStringLiteral("_"));
        where << QStringLiteral("source_app LIKE %1 ESCAPE '\\'").arg(addBind(pattern));
    }

    QString sql = QStringLiteral("SELECT id FROM entries");
    if (!where.isEmpty())
        sql += QStringLiteral(" WHERE ") + where.join(QStringLiteral(" AND "));

    QSqlQuery query(m_db);
    query.prepare(sql);
    for (auto it = binds.cbegin(); it != binds.cend(); ++it)
        query.bindValue(it.key(), it.value());
    if (!query.exec()) {
        qWarning("egoboard: expireEntries failed: %s", qPrintable(query.lastError().text()));
        return 0;
    }
    QList<qint64> victims;
    while (query.next())
        victims.append(query.value(0).toLongLong());
    return victims.isEmpty() ? 0 : removeEntries(victims);
}

namespace {

// U11 trash column lists: entries and trash_entries share every column except
// the trailing trashed_ms, so moves are explicit column copies (never SELECT *).
const QString kEntryColumns = QStringLiteral("id, timestamp_ms, content_type, content_hash, "
                                              "text_data, blob_data, preview, size_bytes, pinned, "
                                              "sensitive, use_count, source_app, source_window, "
                                              "ocr_text");

} // namespace

QList<qint64> StorageManager::softDeleteEntries(const QList<qint64> &ids)
{
    if (!m_db.isOpen() || ids.isEmpty())
        return {};
    // Bound the buffer before growing it.
    purgeTrash(QDateTime::currentMSecsSinceEpoch() - kTrashRetentionMs);
    if (!beginTransaction()) {
        qWarning("egoboard: cannot begin transaction: %s", qPrintable(m_db.lastError().text()));
        return {};
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QList<qint64> trashed;
    trashed.reserve(ids.size());
    // Statements hoisted from the loop: one prepare, N executions.
    QSqlQuery &tags =
        preparedStatement(QStringLiteral("INSERT OR IGNORE INTO trash_entry_tags(entry_id, tag_id) "
                                        "SELECT entry_id, tag_id FROM entry_tags WHERE entry_id = :id"));
    QSqlQuery &groups = preparedStatement(
        QStringLiteral("INSERT OR IGNORE INTO trash_entry_groups(entry_id, group_id) "
                       "SELECT entry_id, group_id FROM entry_groups WHERE entry_id = :id"));
    QSqlQuery &move =
        preparedStatement(QStringLiteral("INSERT INTO trash_entries(%1, trashed_ms) "
                                        "SELECT %1, :now FROM entries WHERE id = :id")
                              .arg(kEntryColumns));
    QSqlQuery &drop = preparedStatement(QStringLiteral("DELETE FROM entries WHERE id = :id"));
    for (const qint64 id : ids) {
        // Links first: the entries DELETE below would CASCADE them away.
        tags.bindValue(QStringLiteral(":id"), id);
        groups.bindValue(QStringLiteral(":id"), id);
        move.bindValue(QStringLiteral(":now"), now);
        move.bindValue(QStringLiteral(":id"), id);
        if (!tags.exec() || !groups.exec() || !move.exec()) {
            // A real failure (not a stale id): roll the whole batch back so a
            // partial trash cannot be restored by id later.
            qWarning("egoboard: softDeleteEntries failed: %s", qPrintable(m_db.lastError().text()));
            rollbackTransaction();
            return {};
        }
        if (move.numRowsAffected() == 0)
            continue; // stale id: already gone, nothing to trash
        drop.bindValue(QStringLiteral(":id"), id);
        if (!drop.exec() || drop.numRowsAffected() == 0) {
            qWarning("egoboard: softDeleteEntries delete failed: %s", qPrintable(m_db.lastError().text()));
            rollbackTransaction();
            return {};
        }
        trashed.append(id);
    }
    if (!commitTransaction()) {
        qWarning("egoboard: softDeleteEntries commit failed: %s",
                 qPrintable(m_db.lastError().text()));
        rollbackTransaction();
        return {};
    }
    if (!trashed.isEmpty() && !signalsSuppressed())
        emit entriesRemoved(trashed);
    return trashed;
}

QList<qint64> StorageManager::softClearHistory(bool includePinned)
{
    if (!m_db.isOpen())
        return {};
    const QString where = includePinned ? QString() : QStringLiteral(" WHERE pinned = 0");
    QList<qint64> victims;
    {
        QSqlQuery select(m_db);
        if (!select.exec(QStringLiteral("SELECT id FROM entries") + where)) {
            qWarning("egoboard: softClearHistory select failed: %s",
                     qPrintable(select.lastError().text()));
            return {};
        }
        while (select.next())
            victims.append(select.value(0).toLongLong());
    }
    return victims.isEmpty() ? QList<qint64>{} : softDeleteEntries(victims);
}

QList<qint64> StorageManager::expireEntriesToTrash(qint64 olderThanMs, int contentType,
                                                   const QString &sourceAppWildcard,
                                                   bool keepPinned)
{
    if (!m_db.isOpen() || olderThanMs <= 0)
        return {};

    QStringList where;
    QHash<QString, QVariant> binds;
    int bindIndex = 0;
    const auto addBind = [&binds, &bindIndex](const QVariant &value) {
        const QString name = QStringLiteral(":w%1").arg(bindIndex++);
        binds.insert(name, value);
        return name;
    };

    where << QStringLiteral("timestamp_ms < %1").arg(addBind(olderThanMs));
    if (contentType >= 0)
        where << QStringLiteral("content_type = %1").arg(addBind(contentType));
    if (keepPinned)
        where << QStringLiteral("pinned = 0");
    if (!sourceAppWildcard.isEmpty()) {
        QString pattern = sourceAppWildcard;
        pattern.replace(QStringLiteral("\\"), QStringLiteral("\\\\"))
                .replace(QStringLiteral("%"), QStringLiteral("\\%"))
                .replace(QStringLiteral("_"), QStringLiteral("\\_"));
        pattern.replace(QStringLiteral("*"), QStringLiteral("%"));
        pattern.replace(QStringLiteral("?"), QStringLiteral("_"));
        where << QStringLiteral("source_app LIKE %1 ESCAPE '\\'").arg(addBind(pattern));
    }

    QString sql = QStringLiteral("SELECT id FROM entries");
    if (!where.isEmpty())
        sql += QStringLiteral(" WHERE ") + where.join(QStringLiteral(" AND "));

    QSqlQuery query(m_db);
    query.prepare(sql);
    for (auto it = binds.cbegin(); it != binds.cend(); ++it)
        query.bindValue(it.key(), it.value());
    if (!query.exec()) {
        qWarning("egoboard: expireEntriesToTrash failed: %s", qPrintable(query.lastError().text()));
        return {};
    }
    QList<qint64> victims;
    while (query.next())
        victims.append(query.value(0).toLongLong());
    return victims.isEmpty() ? QList<qint64>{} : softDeleteEntries(victims);
}

int StorageManager::restoreTrashEntries(const QList<qint64> &ids)
{
    if (!m_db.isOpen() || ids.isEmpty())
        return 0;
    if (!beginTransaction()) {
        qWarning("egoboard: cannot begin transaction: %s", qPrintable(m_db.lastError().text()));
        return 0;
    }
    int restored = 0;
    bool changedExisting = false;
    // Statements hoisted from the loop: one prepare, N executions.
    QSqlQuery &hashQuery = preparedStatement(
        QStringLiteral("SELECT content_hash FROM trash_entries WHERE id = :id"));
    QSqlQuery &live =
        preparedStatement(QStringLiteral("SELECT id FROM entries WHERE content_hash = :h LIMIT 1"));
    const QString dropTagsSql = QStringLiteral("DELETE FROM trash_entry_tags WHERE entry_id = :id");
    const QString dropGroupsSql = QStringLiteral("DELETE FROM trash_entry_groups WHERE entry_id = :id");
    QSqlQuery &dropLinks = preparedStatement(dropTagsSql);
    QSqlQuery &dropGroups = preparedStatement(dropGroupsSql);
    QSqlQuery &drop = preparedStatement(QStringLiteral("DELETE FROM trash_entries WHERE id = :id"));
    QSqlQuery &back =
        preparedStatement(QStringLiteral("INSERT INTO entries(%1) SELECT %1 FROM trash_entries WHERE id = :id")
                              .arg(kEntryColumns));
    QSqlQuery &tags = preparedStatement(QStringLiteral(
        "INSERT OR IGNORE INTO entry_tags(entry_id, tag_id) "
        "SELECT :live, t.tag_id FROM trash_entry_tags t JOIN tags ON tags.id = t.tag_id "
        "WHERE t.entry_id = :id"));
    QSqlQuery &groups = preparedStatement(QStringLiteral(
        "INSERT OR IGNORE INTO entry_groups(entry_id, group_id) "
        "SELECT :live, g.group_id FROM trash_entry_groups g JOIN groups ON groups.id = g.group_id "
        "WHERE g.entry_id = :id"));
    QSqlQuery &mergeLive = preparedStatement(QStringLiteral(
        "UPDATE entries SET"
        " blob_data = CASE WHEN blob_data IS NULL OR length(blob_data) = 0"
        " THEN (SELECT blob_data FROM trash_entries WHERE id = :trash) ELSE blob_data END,"
        " size_bytes = MAX(size_bytes, (SELECT size_bytes FROM trash_entries WHERE id = :trash)),"
        " pinned = MAX(pinned, (SELECT pinned FROM trash_entries WHERE id = :trash)),"
        " sensitive = MAX(sensitive, (SELECT sensitive FROM trash_entries WHERE id = :trash)),"
        " use_count = CASE WHEN use_count > 9223372036854775807 -"
        " MAX(0, (SELECT use_count FROM trash_entries WHERE id = :trash))"
        " THEN 9223372036854775807 ELSE use_count +"
        " MAX(0, (SELECT use_count FROM trash_entries WHERE id = :trash)) END,"
        " ocr_text = CASE WHEN COALESCE(ocr_text, '') = ''"
        " THEN (SELECT ocr_text FROM trash_entries WHERE id = :trash) ELSE ocr_text END"
        " WHERE id = :live"));
    QSqlQuery &cleanLinks = preparedStatement(dropTagsSql);
    QSqlQuery &cleanGroups = preparedStatement(dropGroupsSql);
    QSqlQuery &clean = preparedStatement(QStringLiteral("DELETE FROM trash_entries WHERE id = :id"));
    bool failed = false;
    for (const qint64 id : ids) {
        hashQuery.bindValue(QStringLiteral(":id"), id);
        if (!hashQuery.exec()) {
            failed = true;
            break;
        }
        if (!hashQuery.next()) {
            hashQuery.finish();
            continue; // not in trash (already restored/purged)
        }
        const QString trashedHash = hashQuery.value(0).toString();
        hashQuery.finish();
        live.bindValue(QStringLiteral(":h"), trashedHash);
        if (!live.exec()) {
            failed = true;
            break;
        }
        const bool hasLiveRow = live.next();
        const qint64 liveId = hasLiveRow ? live.value(0).toLongLong() : 0;
        live.finish();
        if (hasLiveRow) {
            // A re-copy created a live row while this one was trashed. Keep
            // that row, but merge recoverable metadata and surviving links.
            mergeLive.bindValue(QStringLiteral(":trash"), id);
            mergeLive.bindValue(QStringLiteral(":live"), liveId);
            tags.bindValue(QStringLiteral(":id"), id);
            tags.bindValue(QStringLiteral(":live"), liveId);
            groups.bindValue(QStringLiteral(":id"), id);
            groups.bindValue(QStringLiteral(":live"), liveId);
            if (!mergeLive.exec() || !tags.exec() || !groups.exec()) {
                failed = true;
                break;
            }
            dropLinks.bindValue(QStringLiteral(":id"), id);
            if (!dropLinks.exec()) {
                failed = true;
                break;
            }
            dropGroups.bindValue(QStringLiteral(":id"), id);
            if (!dropGroups.exec()) {
                failed = true;
                break;
            }
            drop.bindValue(QStringLiteral(":id"), id);
            if (!drop.exec()) {
                failed = true;
                break;
            }
            changedExisting = true;
            continue;
        }
        back.bindValue(QStringLiteral(":id"), id);
        if (!back.exec() || back.numRowsAffected() == 0) {
            failed = true;
            break;
        }
        tags.bindValue(QStringLiteral(":id"), id);
        tags.bindValue(QStringLiteral(":live"), id);
        if (!tags.exec()) {
            failed = true;
            break;
        }
        groups.bindValue(QStringLiteral(":id"), id);
        groups.bindValue(QStringLiteral(":live"), id);
        if (!groups.exec()) {
            failed = true;
            break;
        }
        cleanLinks.bindValue(QStringLiteral(":id"), id);
        if (!cleanLinks.exec()) {
            failed = true;
            break;
        }
        cleanGroups.bindValue(QStringLiteral(":id"), id);
        if (!cleanGroups.exec()) {
            failed = true;
            break;
        }
        clean.bindValue(QStringLiteral(":id"), id);
        if (!clean.exec() || clean.numRowsAffected() == 0) {
            failed = true;
            break;
        }
        ++restored;
    }
    if (failed) {
        qWarning("egoboard: restoreTrashEntries failed: %s", qPrintable(m_db.lastError().text()));
        rollbackTransaction();
        return 0;
    }
    if (!commitTransaction()) {
        qWarning("egoboard: restoreTrashEntries commit failed: %s",
                 qPrintable(m_db.lastError().text()));
        rollbackTransaction();
        return 0;
    }
    if ((restored > 0 || changedExisting) && !signalsSuppressed())
        emit storageReset();
    return restored;
}

int StorageManager::purgeTrash(qint64 olderThanMs)
{
    if (!m_db.isOpen())
        return 0;
    if (!beginTransaction())
        return 0;
    QSqlQuery links(m_db);
    links.prepare(QStringLiteral("DELETE FROM trash_entry_tags WHERE entry_id IN "
                                 "(SELECT id FROM trash_entries WHERE trashed_ms <= :bound)"));
    links.bindValue(QStringLiteral(":bound"), olderThanMs);
    QSqlQuery groups(m_db);
    groups.prepare(QStringLiteral("DELETE FROM trash_entry_groups WHERE entry_id IN "
                                  "(SELECT id FROM trash_entries WHERE trashed_ms <= :bound)"));
    groups.bindValue(QStringLiteral(":bound"), olderThanMs);
    QSqlQuery rows(m_db);
    rows.prepare(QStringLiteral("DELETE FROM trash_entries WHERE trashed_ms <= :bound"));
    rows.bindValue(QStringLiteral(":bound"), olderThanMs);
    if (!links.exec() || !groups.exec() || !rows.exec()) {
        rollbackTransaction();
        return 0;
    }
    const int purged = rows.numRowsAffected();
    if (!commitTransaction()) {
        rollbackTransaction();
        return 0;
    }
    return purged;
}

int StorageManager::trashCount() const
{
    if (!m_db.isOpen())
        return 0;
    QSqlQuery query(m_db);
    if (!query.exec(QStringLiteral("SELECT COUNT(*) FROM trash_entries")) || !query.next())
        return 0;
    return query.value(0).toInt();
}

int StorageManager::enforceDiskCap(qint64 maxBytes)
{
    if (!m_db.isOpen() || maxBytes <= 0)
        return 0;
    qint64 total = stats().totalBytes;
    if (total <= maxBytes)
        return 0;

    QList<qint64> victims;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT id, size_bytes FROM entries WHERE pinned = 0 ORDER BY timestamp_ms ASC, id ASC"));
    if (!query.exec())
        return 0;
    while (query.next() && total > maxBytes) {
        total -= query.value(1).toLongLong();
        victims.append(query.value(0).toLongLong());
    }
    return removeEntries(victims);
}

int StorageManager::enforceMaxEntries(qint64 maxEntries)
{
    if (!m_db.isOpen() || maxEntries <= 0)
        return 0;
    const qint64 count = stats().entryCount;
    if (count <= maxEntries)
        return 0;

    QList<qint64> victims;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT id FROM entries WHERE pinned = 0 ORDER BY timestamp_ms ASC, id ASC LIMIT ?"));
    query.bindValue(0, count - maxEntries);
    if (!query.exec())
        return 0;
    while (query.next())
        victims.append(query.value(0).toLongLong());
    return removeEntries(victims);
}

bool StorageManager::setEncryptionKey(const QString &key)
{
    if (key.isEmpty())
        return false;
    if (!isSqlCipherAvailable()) {
        qWarning("egoboard: cannot unlock the database: SQLCipher is not available in this build");
        return false;
    }
    if (!DatabaseSchema::setKey(m_db, key)) {
        qWarning("egoboard: the database key was rejected");
        return false;
    }
    m_encrypted = true;
    // Schema setup was skipped while the file was locked; do it now that it reads.
    const bool ok = DatabaseSchema::ensure(m_db);
    if (ok) {
        lockDownDatabaseFiles(m_path);
        // The schema (re)created tables; drop the cached statements and
        // re-probe FTS availability.
        clearPrepared();
        m_ftsAvailable.reset();
    }
    return ok;
}

bool StorageManager::changeEncryptionKey(const QString &newKey)
{
    // Never convert under an open bulk transaction: the file swap below would
    // break the import's rollback guarantees.
    if (m_bulkDepth > 0) {
        qWarning("egoboard: refusing to convert encryption while an import is running");
        return false;
    }
    if (m_encrypted) {
        if (!newKey.isEmpty())
            return rotateEncryptionKey(newKey);
        return convertStorage(QString()); // decrypt
    }
    if (newKey.isEmpty())
        return true; // already plaintext, nothing to do
    if (!isSqlCipherAvailable()) {
        // Plain SQLite ignores PRAGMA rekey and reports success; refuse instead
        // of claiming the database is encrypted when it is not.
        qWarning("egoboard: cannot encrypt the database: SQLCipher is not available in this build");
        return false;
    }
    return convertStorage(newKey); // encrypt
}

bool StorageManager::rotateEncryptionKey(const QString &newKey)
{
    // In-place re-encryption of an already-unlocked database (PRAGMA rekey is
    // the documented SQLCipher rotation path). m_encrypted stays true.
    if (!DatabaseSchema::rekey(m_db, newKey)) {
        qWarning("egoboard: could not rotate the database key");
        return false;
    }
    return true;
}

bool StorageManager::convertStorage(const QString &newKey)
{
    // SQLCipher has no decrypt pragma and PRAGMA rekey refuses plaintext
    // sources, so both directions go through sqlcipher_export() into a
    // sibling file, verified before it is swapped in. The previous file is
    // kept aside until the converted one has been reopened, so a failure at
    // any step leaves the original database recoverable.
    const QString convertedPath = m_path + QStringLiteral(".convert-tmp");
    const QString previousPath = m_path + QStringLiteral(".convert-old");
    removeDatabaseFiles(convertedPath);
    removeDatabaseFiles(previousPath);

    if (!DatabaseSchema::exportWithKey(m_db, convertedPath, newKey)) {
        removeDatabaseFiles(convertedPath);
        qWarning("egoboard: could not %s the database: export failed",
                 newKey.isEmpty() ? "decrypt" : "encrypt");
        return false;
    }
    // History holds secrets: the converted file is owner-only from the first
    // byte on disk, not only after the rename.
    QFile::setPermissions(convertedPath, QFile::ReadOwner | QFile::WriteOwner);

    QString verifyError;
    if (!DatabaseSchema::verifyFile(convertedPath, newKey, &verifyError)) {
        removeDatabaseFiles(convertedPath);
        qWarning("egoboard: converted database failed verification: %s",
                 qPrintable(verifyError));
        return false;
    }

    // Swap under a closed connection. Renaming the original aside before the
    // converted file takes its place means a crash between the two renames
    // leaves the original recoverable at previousPath.
    clearPrepared();
    m_db.close();
    if (!QFile::rename(m_path, previousPath)) {
        tryReopenOriginal(); // original never moved
        qWarning("egoboard: could not stage the database for conversion");
        return false;
    }
    if (!QFile::rename(convertedPath, m_path)) {
        QFile::rename(previousPath, m_path);
        tryReopenOriginal();
        qWarning("egoboard: could not install the converted database");
        return false;
    }
    if (!reopenConverted(newKey)) {
        // The verified file still failed to come up: restore the original.
        m_db.close();
        removeDatabaseFiles(m_path);
        QFile::rename(previousPath, m_path);
        tryReopenOriginal();
        qWarning("egoboard: converted database did not reopen; the original was restored");
        return false;
    }
    removeDatabaseFiles(previousPath);
    notifyStorageReset();
    return true;
}

bool StorageManager::reopenConverted(const QString &key)
{
    // Reopens m_path after a conversion: an empty key means the converted
    // file is plaintext; a non-empty key is applied (and proven) before any
    // schema statement runs.
    m_db.setDatabaseName(m_path);
    if (!m_db.open()) {
        qWarning("egoboard: cannot reopen the database after conversion: %s",
                 qPrintable(m_db.lastError().text()));
        return false;
    }
    if (!key.isEmpty()) {
        if (!DatabaseSchema::setKey(m_db, key)) {
            qWarning("egoboard: the key was rejected by the converted database");
            return false;
        }
        m_encrypted = true;
    } else {
        m_encrypted = false;
    }
    if (!DatabaseSchema::ensure(m_db)) {
        qWarning("egoboard: schema setup failed after conversion");
        return false;
    }
    lockDownDatabaseFiles(m_path);
    return true;
}

void StorageManager::tryReopenOriginal()
{
    // Best-effort rollback reopen. A plaintext original reopens directly; an
    // encrypted one needs its key, which this manager never stores — its
    // connection stays closed and the next start unlocks from KWallet (the
    // wallet entry is only dropped after a successful conversion).
    if (fileLooksEncrypted(m_path)) {
        qWarning("egoboard: original encrypted database restored; "
                 "it will be unlocked from KWallet on the next start");
        return;
    }
    m_encrypted = false;
    m_db.setDatabaseName(m_path);
    if (!m_db.open())
        return;
    if (DatabaseSchema::ensure(m_db))
        lockDownDatabaseFiles(m_path);
}

bool StorageManager::verifyEncryptionKey() const
{
    QSqlDatabase db = m_db;
    return DatabaseSchema::probeKey(db);
}

bool StorageManager::requiresEncryptionKey() const
{
    return !m_encrypted && fileLooksEncrypted(m_path);
}

bool StorageManager::quickCheck(QString *error) const
{
    if (!m_db.isOpen()) {
        if (error)
            *error = tr("the database is not open");
        return false;
    }
    QSqlDatabase db = m_db;
    return DatabaseSchema::quickCheck(db, error);
}

bool StorageManager::rebuildSearchIndex()
{
    if (!m_db.isOpen())
        return false;
    return DatabaseSchema::rebuildSearchIndex(m_db);
}

bool StorageManager::isSqlCipherAvailable() const
{
    QSqlDatabase db = m_db;
    return DatabaseSchema::isSqlCipherAvailable(db);
}

QString StorageManager::cipherVersion() const
{
    QSqlDatabase db = m_db;
    return DatabaseSchema::cipherVersion(db);
}
