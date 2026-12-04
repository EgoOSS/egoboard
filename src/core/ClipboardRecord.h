#pragma once

#include "ContentType.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QMetaType>
#include <QString>

// One clipboard history entry. Instances fetched for the list view carry only
// the summary fields (textData/blobData empty, hasBlob tells whether the
// payload exists); fetchFull() fills the payload.
struct ClipboardRecord {
    qint64 id = 0;
    qint64 timestamp = 0; // ms since epoch
    ContentType type = ContentType::Text;
    QByteArray hash; // sha256 hex, used for deduplication
    QString textData; // plain text / html / JSON array of paths
    QByteArray blobData; // PNG bytes for images
    bool hasBlob = false;
    QString preview;
    qint64 sizeBytes = 0;
    bool pinned = false;
    bool sensitive = false;
    int useCount = 0;
    QString sourceApp;
    QString sourceWindow;
    QString ocrText;

    bool isValid() const { return id != 0; }

    // Content hash for deduplication: SHA-256 over contentTypeTag(type) +
    // '\0' + payload bytes, hex-encoded. The payload is the UTF-8 textData
    // (Text / RichText / Files) or the blobData PNG bytes (Image) — the exact
    // byte sequence every capture path hashes. This is the single hash
    // definition shared by ClipboardWatcher, WlrDataControlHelper and the
    // self-write capture gate, so the paths can never drift apart.
    static QByteArray hashPayload(ContentType type, const QByteArray &payload);

    // The hash this record will carry once stored — also the hash a capture
    // path recomputes when this record's content round-trips through the
    // clipboard (used to predict self-write suppression).
    QByteArray computeHash() const;
};

inline QByteArray ClipboardRecord::hashPayload(ContentType type, const QByteArray &payload)
{
    const QByteArray seed = QByteArray(contentTypeTag(type)) + '\0';
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(seed);
    hash.addData(payload);
    return hash.result().toHex();
}

inline QByteArray ClipboardRecord::computeHash() const
{
    return hashPayload(type, type == ContentType::Image ? blobData : textData.toUtf8());
}

Q_DECLARE_METATYPE(ClipboardRecord)
