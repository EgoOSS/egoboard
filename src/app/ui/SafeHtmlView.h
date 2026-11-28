#pragma once

#include <QTextBrowser>
#include <QTextDocument>
#include <QUrl>
#include <QVariant>

/**
 * @brief Read-only view for untrusted clipboard HTML.
 *
 * Copied HTML may point at local files (<img src="file:///…">, CSS url()).
 * Only inline data: images are loaded; every other resource is refused and
 * links never navigate on their own (anchorClicked is left to the caller).
 */
class SafeHtmlView : public QTextBrowser {
public:
    explicit SafeHtmlView(QWidget *parent = nullptr)
        : QTextBrowser(parent)
    {
        setOpenLinks(false);
        setOpenExternalLinks(false);
        setSearchPaths({});
    }

protected:
    QVariant loadResource(int type, const QUrl &name) override
    {
        if (type == QTextDocument::ImageResource && name.scheme() == QLatin1String("data"))
            return QTextBrowser::loadResource(type, name);
        return {};
    }
};
