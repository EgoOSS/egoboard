#pragma once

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

    static constexpr qsizetype kMaxScanChars = 5 * 1024 * 1024; // 5 MiB subject bound

private:
    static bool luhnValid(const QString &digits);
};
