#pragma once

#include <QSqlDatabase>

namespace DatabaseSchema {

// Creates all tables/indexes and applies connection pragmas. Idempotent.
bool ensure(QSqlDatabase &db);

// PRAGMA quick_check: true when the database reports "ok". A failed check
// leaves *error at the first reported problem.
bool quickCheck(QSqlDatabase &db, QString *error = nullptr);
// Rejects extra triggers in an untrusted native backup before its pages are
// copied into the user's live database.
bool validateBackupTriggers(QSqlDatabase &db, QString *error = nullptr);
// Rebuilds the FTS index from the entries table; repairs a stale or damaged
// search index without touching the history itself.
bool rebuildSearchIndex(QSqlDatabase &db);

bool isSqlCipherAvailable(QSqlDatabase &db);
bool probeKey(QSqlDatabase &db);
bool setKey(QSqlDatabase &db, const QString &key);
// Re-encrypts an already-encrypted, already-unlocked database under newKey
// (PRAGMA rekey). SQLCipher has no decrypt pragma, so rekey refuses an empty
// newKey; use exportPlaintext() for decryption.
bool rekey(QSqlDatabase &db, const QString &newKey);
// Copies the (unlocked) database into a freshly encrypted file at targetPath
// protected by key, or into a plaintext file when key is empty. SQLCipher's
// only conversion primitive: ATTACH the target with its key plus
// sqlcipher_export(), then detach. The caller owns targetPath afterwards.
bool exportWithKey(QSqlDatabase &db, const QString &targetPath, const QString &key);
// Opens path on a private connection, applies key (empty = plaintext), runs
// quick_check and closes again. Verifies an export before it replaces the
// live database file.
bool verifyFile(const QString &path, const QString &key, QString *error = nullptr);
QString cipherVersion(QSqlDatabase &db);

} // namespace DatabaseSchema
