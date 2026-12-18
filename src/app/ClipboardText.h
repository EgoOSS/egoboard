#pragma once

#include <QMimeData>
#include <QString>
#include <QTextDocument>

namespace ClipboardText {

// Bound GUI-thread HTML parsing for suspicious text/plain payloads.
constexpr int kHtmlFlavorCompareLimit = 64 * 1024;

inline QString plainText(const QMimeData *mimeData)
{
    if (!mimeData)
        return {};

    const QString plain = mimeData->text();
    const QString candidate = plain.trimmed();
    if (!mimeData->hasHtml() || candidate.isEmpty()
        || !candidate.startsWith(QLatin1Char('<'))
        || plain.size() > kHtmlFlavorCompareLimit) {
        return plain;
    }

    const QString html = mimeData->html();
    if (html.size() > kHtmlFlavorCompareLimit)
        return plain;

    QTextDocument plainDocument;
    plainDocument.setHtml(plain);
    QTextDocument htmlDocument;
    htmlDocument.setHtml(html);

    const QString plainVisible = plainDocument.toPlainText();
    const QString htmlVisible = htmlDocument.toPlainText();
    if (!plainVisible.trimmed().isEmpty()
        && plainVisible.simplified() == htmlVisible.simplified()) {
        // Some sources put their HTML fragment in text/plain too. Only
        // replace it when both flavors render to the same visible text.
        return htmlVisible;
    }
    return plain;
}

} // namespace ClipboardText
