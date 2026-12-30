#include "DesignTokens.h"

#include <QString>

#include <QAtomicInteger>

namespace {
// Runtime chrome state. Written by the appearance apply path on the GUI thread
// and read by painters and layout code; the atomics keep the accessors valid
// from any thread that measures a row off the GUI thread.
struct Chrome {
    QAtomicInteger<int> density{static_cast<int>(DesignTokens::Density::Comfortable)};
    QAtomicInteger<int> radius{4};
};

Chrome &chrome()
{
    static Chrome state;
    return state;
}
} // namespace

namespace DesignTokens {

Density densityFromString(const QString &density)
{
    if (density == QLatin1String("compact"))
        return Density::Compact;
    if (density == QLatin1String("spacious"))
        return Density::Spacious;
    return Density::Comfortable;
}

void setDensity(Density value)
{
    chrome().density.storeRelaxed(static_cast<int>(value));
}

Density density()
{
    return static_cast<Density>(chrome().density.loadRelaxed());
}

void setCornerRadius(int px)
{
    chrome().radius.storeRelaxed(qBound(0, px, 12));
}

int cornerRadius()
{
    return chrome().radius.loadRelaxed();
}

int radiusS()
{
    return qMax(0, cornerRadius() - 2);
}

int radiusM()
{
    return qMax(0, cornerRadius() - 1);
}

int radiusL()
{
    return cornerRadius();
}

int radiusXl()
{
    return radiusL();
}

int searchRadius()
{
    return radiusL();
}

// Per-density chrome on the 4 px grid. Comfortable is the KDE-native default:
// an 8 px window margin and 12 px page margins, where the roomy 20-24 px
// values used to push the content away from the window edge.
int shellMargin()
{
    switch (density()) {
    case Density::Compact:
        return SpaceXs;
    case Density::Spacious:
        return SpaceL;
    default:
        return SpaceS;
    }
}

int shellSectionGap()
{
    return shellMargin();
}

int windowMargin()
{
    return shellMargin();
}

int sectionSpacing()
{
    return shellMargin();
}

int pageMargin()
{
    switch (density()) {
    case Density::Compact:
        return SpaceS;
    case Density::Spacious:
        return SpaceL;
    default:
        return SpaceM;
    }
}

int pageSpacing()
{
    return pageMargin();
}

int cardPadding()
{
    return pageMargin();
}

int searchFieldHeight()
{
    switch (density()) {
    case Density::Compact:
        return 32;
    case Density::Spacious:
        return 40;
    default:
        return 34;
    }
}

int commandBarHeight()
{
    switch (density()) {
    case Density::Compact:
        return 28;
    case Density::Spacious:
        return 36;
    default:
        return 32;
    }
}

int sidebarRowHeight()
{
    return commandBarHeight();
}

} // namespace DesignTokens
