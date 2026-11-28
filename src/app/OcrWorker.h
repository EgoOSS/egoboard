#pragma once

#include <QObject>
#include <QImage>
#include <QPointer>

#include <atomic>
#include <memory>

class IClipboardStorage;
class SettingsManager;

// Local-only OCR via the system `tesseract` binary (no network).
// Runs in a thread-pool worker, emits recognized text, and never blocks the GUI.
class OcrWorker : public QObject {
    Q_OBJECT
public:
    explicit OcrWorker(IClipboardStorage *storage, QObject *parent = nullptr);
    // Language (-l) and output cap used for queued jobs. Apply before recognize().
    void setLanguage(const QString &lang);
    void setMaxChars(int maxChars);

    // Upper bound on queued + running jobs: one `tesseract` process per
    // image is spawned, so an unbounded burst (rapid multi-image copy)
    // would fork unbounded processes. Beyond the bound, recognize() fails
    // the job immediately instead of queueing it forever.
    static constexpr int kMaxQueuedJobs = 8;
    // Jobs currently queued or running (atomic; safe to poll from tests).
    int pendingJobs() const
    {
        return m_pendingCounter ? m_pendingCounter->load(std::memory_order_relaxed) : 0;
    }

    // True when `tesseract` is found in PATH and can be executed.
    static bool isAvailable();
    // Sanitizes the `-l` language argument (traineddata names only, so a
    // config/import value cannot reach the process argv as a path).
    // Returns "eng" for anything that fails validation.
    static QString sanitizeLanguage(const QString &lang);
    // Queue an image for OCR. Results arrive via recognized()/failed().
    void recognize(qint64 entryId, const QImage &image);
    void recognize(qint64 entryId, const QByteArray &pngData);

signals:
    void recognized(qint64 entryId, QString text);
    void failed(qint64 entryId, QString reason);

private:
    IClipboardStorage *m_storage = nullptr;
    // Shared so in-flight pool jobs can decrement after this worker was
    // destroyed (the QPointer guard already nulls the signal hop).
    std::shared_ptr<std::atomic<int>> m_pendingCounter =
        std::make_shared<std::atomic<int>>(0);
protected:
    // Read by the pool lambda only after the queued setter has run on this
    // object's thread — no locking needed.
    QString m_language = QStringLiteral("eng");
    int m_maxChars = 8192; // matches SettingsManager's default
};
