#pragma once

#include <QList>
#include <QPair>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

// Detects likely-sensitive text in clipboard content (credit card numbers,
// passwords/API keys/secrets). Used to optionally exclude such captures from
// history.
//
// scan()/isSensitive()/redact() inspect at most the first kMaxScanChars
// characters (5 MiB, the default per-entry storage cap): clipboard text is
// unbounded input and runs these regexes on capture, so the subject is
// bounded like the StorageManager regex scan. Findings keep their offsets
// into the original text, but a secret starting past the bound is not
// reported.
class SensitiveDataDetector {
public:
    struct Finding {
        int offset = 0;
        int length = 0;
        QString kind; // "creditcard", "credential", "token", ...
    };

    static QList<Finding> scan(const QString &text, bool *scanIncomplete = nullptr);
    static bool isSensitive(const QString &text, bool *scanIncomplete = nullptr);
    static QStringList kinds(const QString &text, bool *scanIncomplete = nullptr);

    // Every built-in kind, in rule order (for settings toggles).
    static QStringList allKinds();

    struct RedactionResult {
        QString text;
        QStringList redactedKinds; // kinds actually redacted (enabled + present)
        int redactedCount = 0;
    };

    // Replaces matches whose kind is in enabledKinds with "••••".
    // An empty enabledKinds means "redact every detected kind".
    static RedactionResult redact(const QString &text, const QStringList &enabledKinds = {});

    // User-configured custom regexes (already compiled case-insensitively by
    // the caller). QRegularExpression exposes no public PCRE2 match-limit
    // setter, so these share one wall-clock budget across all patterns and
    // stop between individual match attempts (each bounded by PCRE2's own
    // internal match limit) rather than running unbounded QString::replace.
    // isCustomSensitive fails closed (returns true) when patterns exist and
    // either text exceeds maxSubjectChars or the time budget runs out.
    static bool isCustomSensitive(
        const QString &text,
        const QList<QPair<QString, QRegularExpression>> &patterns,
        int maxSubjectChars = 20000, qint64 budgetMs = 100);
    // Custom kinds ("custom:<first 16 chars of pattern>") matched inside the
    // bounded head within the shared budget; stops matching on timeout.
    static QStringList customSensitiveKinds(
        const QString &text,
        const QList<QPair<QString, QRegularExpression>> &patterns,
        int maxSubjectChars = 20000, qint64 budgetMs = 100);
    // Replaces custom pattern matches in *text with "••••" (in place via a
    // caller-supplied buffer) and appends matched custom kinds to kindsOut.
    // Returns false when the shared time budget ran out before every pattern
    // finished: the caller MUST NOT persist the buffer in that case (pass a
    // temporary and only commit it on true).
    static bool redactCustom(
        QString *text,
        const QList<QPair<QString, QRegularExpression>> &patterns,
        QStringList *kindsOut, qint64 budgetMs = 150);

    static constexpr qsizetype kMaxScanChars = 5 * 1024 * 1024; // 5 MiB subject bound

private:
    static bool luhnValid(const QString &digits);
};
