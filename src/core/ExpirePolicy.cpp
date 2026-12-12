#include "ExpirePolicy.h"

#include <QRegularExpression>
#include <QRegularExpressionMatch>

#include <limits>

namespace {

// Content type field: "any" or a content-type tag (or a numeric enum value,
// for hand-written configs). Unknown names and numeric values outside the
// enum are invalid (kInvalidContentType), so a typo cannot widen a rule to all.
constexpr int kInvalidContentType = -2;

int parseContentType(const QString &field)
{
    const QString trimmed = field.trimmed();
    if (trimmed.isEmpty() || trimmed.compare(QStringLiteral("any"), Qt::CaseInsensitive) == 0)
        return -1;
    bool numeric = false;
    const int value = trimmed.toInt(&numeric);
    if (numeric)
        return (value >= 0 && value <= static_cast<int>(ContentType::Files)) ? value
                                                                             : kInvalidContentType;
    for (int type = 0; type <= static_cast<int>(ContentType::Files); ++type) {
        if (QString::fromLatin1(contentTypeTag(static_cast<ContentType>(type)))
                .compare(trimmed, Qt::CaseInsensitive) == 0)
            return type;
    }
    return kInvalidContentType;
}

QString contentTypeName(int type)
{
    if (type >= 0 && type <= static_cast<int>(ContentType::Files))
        return QString::fromLatin1(contentTypeTag(static_cast<ContentType>(type)));
    return type == -1 ? QStringLiteral("any") : QString::number(type);
}

// "86400", "24h", "90m", "30s" → seconds. Non-positive or unparseable → 0.
qint64 parseAgeSeconds(const QString &field)
{
    static const QRegularExpression re(
        QStringLiteral(R"(^\s*(\d+)\s*([smhd]?)\s*$)"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = re.match(field.trimmed());
    if (!match.hasMatch())
        return 0;
    bool ok = false;
    const qint64 amount = match.captured(1).toLongLong(&ok);
    if (!ok || amount <= 0)
        return 0;
    const QString unit = match.captured(2).toLower();
    const qint64 multiplier = unit == QStringLiteral("s") ? 1
                             : unit == QStringLiteral("m") ? 60
                             : unit == QStringLiteral("h") ? 3600
                             : unit == QStringLiteral("d") ? 86400
                                                           : 1;
    const qint64 maxAgeSeconds = std::numeric_limits<qint64>::max() / 1000;
    if (amount > maxAgeSeconds / multiplier)
        return 0;
    return amount * multiplier;
}

} // namespace

QString ExpireRule::toString() const
{
    return QStringLiteral("%1|%2|%3|%4")
        .arg(contentTypeName(contentType), sourceAppWildcard)
        .arg(ageSeconds)
        .arg(keepPinned ? 1 : 0);
}

ExpireRule ExpireRule::fromString(const QString &encoded)
{
    ExpireRule rule;
    const QStringList parts = encoded.split(QLatin1Char('|'));
    if (parts.size() != 4)
        return rule;
    const QString keepPinnedField = parts.at(3).trimmed().toLower();
    static const QStringList kTruthy{QStringLiteral("1"), QStringLiteral("true"),
                                    QStringLiteral("yes"), QStringLiteral("on")};
    static const QStringList kFalsy{QStringLiteral("0"), QStringLiteral("false"),
                                   QStringLiteral("no"), QStringLiteral("off")};
    if (!kTruthy.contains(keepPinnedField) && !kFalsy.contains(keepPinnedField))
        return rule; // malformed keepPinned: reject the whole rule
    rule.contentType = parseContentType(parts.at(0));
    rule.sourceAppWildcard = parts.at(1);
    rule.ageSeconds = parseAgeSeconds(parts.at(2));
    rule.keepPinned = kTruthy.contains(keepPinnedField);
    return rule;
}

QStringList encodeRules(const QList<ExpireRule> &rules)
{
    QStringList encoded;
    encoded.reserve(rules.size());
    for (const ExpireRule &rule : rules)
        encoded.append(rule.toString());
    return encoded;
}

QList<ExpireRule> decodeRules(const QStringList &encoded)
{
    QList<ExpireRule> rules;
    rules.reserve(encoded.size());
    for (const QString &item : encoded) {
        const ExpireRule rule = ExpireRule::fromString(item);
        if (rule.isValid())
            rules.append(rule);
    }
    return rules;
}
