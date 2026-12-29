#include <QtTest>

#include "DatabaseSchema.h"
#include "SearchEngine.h"
#include "StorageManager.h"

#include <QDate>
#include <QDateTime>
#include <QRandomGenerator>
#include <QSqlQuery>
#include <QTemporaryDir>


namespace {

// P10-34: every plain token also offers its full-width spelling, so pinned
// expressions carry both branches (letters/digits map to U+FF01..FF5E).
QString fullWidth(const QString &text)
{
    QString out;
    out.reserve(text.size());
    for (const QChar c : text) {
        const ushort u = c.unicode();
        if (u >= 0x21 && u <= 0x7E && c.isLetterOrNumber())
            out += QChar(u + 0xFEE0);
        else
            out += c;
    }
    return out;
}

QString quotedTerm(const QString &text)
{
    QString escaped = text;
    escaped.replace(QStringLiteral("\""), QStringLiteral("\"\""));
    return QStringLiteral("\"%1\"*").arg(escaped);
}

QString expectedTerm(const QString &token)
{
    return QStringLiteral("(%1 OR %2)")
        .arg(quotedTerm(token), quotedTerm(fullWidth(token)));
}

} // namespace

class TestSearchEngine : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void buildFtsQueryEmptyAndWhitespace();
    void buildFtsQuerySingleToken();
    void buildFtsQueryMultiToken();
    void buildFtsQueryPunctuationHandling();
    void buildFtsQueryQuoteEscaping();
    void buildFtsQueryTruncation();
    void buildFtsQueryOrthographicVariants();
    void likeEscapeRules();
    void likeFallbackHonorsOrthographicVariants();
    void ftsAvailabilityAndExecution();
    void ftsMatchesOcrText();
    void ftsTriggersOnUpdateAndDelete();
    void ftsUpdatesWhenOcrTextChanges();
    void combinesSearchWithMetadataFilters();
    void parsesFieldFilters();
    void parsesFreeTextPhrasesAndExclusions();
    void reportsUnusableFieldValues();
    void buildFtsQueryKeepsPhrases();
    void negatedTermsRoundTrip();
    void appliesExclusionsAndOcrFilter();
    void appliesSearchScope();
    void parsesBooleanOperators();
    void appliesOrAndNotEndToEnd();
    void parsesAndAppliesRegex();
    void normalizesFilterJsonLimits();
    void reportsInvalidRegexAsIncomplete();
    void cleanupTestCase();

private:
    QTemporaryDir m_dir;
    StorageManager *m_storage = nullptr;
};

void TestSearchEngine::init()
{
    delete m_storage;
    const QString path = m_dir.filePath(
        QStringLiteral("search-%1.db").arg(QRandomGenerator::global()->generate64()));
    m_storage = new StorageManager(path);
}

void TestSearchEngine::cleanupTestCase()
{
    delete m_storage; // final fixture; without this LSAN flags it at exit
    m_storage = nullptr;
}

void TestSearchEngine::buildFtsQueryEmptyAndWhitespace()
{
    QCOMPARE(SearchEngine::buildFtsQuery(QString()), QString());
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("")), QString());
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("   \t\n  ")), QString());
}

void TestSearchEngine::buildFtsQuerySingleToken()
{
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("hello")),
             expectedTerm(QStringLiteral("hello")));
    // "clipboard" carries an i, so it expands to its dotless alternative as
    // well as the full-width spelling (P10-34).
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("   clipboard  ")),
             QStringLiteral("(%1 OR %2 OR %3 OR %4)")
                 .arg(quotedTerm(QStringLiteral("clipboard")),
                      quotedTerm(QStringLiteral("clıpboard")),
                      quotedTerm(fullWidth(QStringLiteral("clipboard"))),
                      quotedTerm(fullWidth(QStringLiteral("clıpboard")))));
}

void TestSearchEngine::buildFtsQueryMultiToken()
{
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("hello world")),
             expectedTerm(QStringLiteral("hello")) + QStringLiteral(" AND ")
                 + expectedTerm(QStringLiteral("world")));
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("qt6   kde   wayland")),
             expectedTerm(QStringLiteral("qt6")) + QStringLiteral(" AND ")
                 + expectedTerm(QStringLiteral("kde")) + QStringLiteral(" AND ")
                 + expectedTerm(QStringLiteral("wayland")));
}

void TestSearchEngine::buildFtsQueryPunctuationHandling()
{
    // Strips leading/trailing punctuation from tokens
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("(hello), [world]!")),
             expectedTerm(QStringLiteral("hello")) + QStringLiteral(" AND ")
                 + expectedTerm(QStringLiteral("world")));

    // Tokens without any letter or digit are discarded entirely
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("... ;;; !!! ???")), QString());

    // Mix of punctuation and words
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("--- #tag1 @user2 ---")),
             expectedTerm(QStringLiteral("tag1")) + QStringLiteral(" AND ")
                 + expectedTerm(QStringLiteral("user2")));
}

void TestSearchEngine::buildFtsQueryQuoteEscaping()
{
    // Quotes inside a token are doubled for FTS5 string escaping
    const QString query = SearchEngine::buildFtsQuery(QStringLiteral("abc\"def"));
    QCOMPARE(query, expectedTerm(QStringLiteral("abc\"def")));
}

void TestSearchEngine::buildFtsQueryTruncation()
{
    // Tokens over 64 characters are capped at 64
    const QString longToken = QStringLiteral("a").repeated(100);
    const QString query = SearchEngine::buildFtsQuery(longToken);
    QCOMPARE(query, expectedTerm(QStringLiteral("a").repeated(64)));
}

void TestSearchEngine::buildFtsQueryOrthographicVariants()
{
    // P10-34: unicode61 keeps dotless ı apart from i and leaves ß unfolded, so
    // the query builder offers both spellings as OR-ed prefix terms inside one
    // parenthesized term (FTS5 binds AND tighter than OR).
    // Letter variants come first, then their full-width spellings, capped at
    // eight branches in total.
    const auto variants = [](const QStringList &list) {
        QStringList terms;
        terms.reserve(list.size());
        for (const QString &text : list)
            terms << quotedTerm(text);
        return QStringLiteral("(%1)").arg(terms.join(QStringLiteral(" OR ")));
    };
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("isik")),
             variants({QStringLiteral("isik"), QStringLiteral("isık"),
                       QStringLiteral("ısik"), QStringLiteral("ısık"),
                       fullWidth(QStringLiteral("isik")), fullWidth(QStringLiteral("isık")),
                       fullWidth(QStringLiteral("ısik")), fullWidth(QStringLiteral("ısık"))}));
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("straße")),
             variants({QStringLiteral("straße"), QStringLiteral("strasse"),
                       fullWidth(QStringLiteral("straße")), fullWidth(QStringLiteral("strasse"))}));
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("strasse")),
             variants({QStringLiteral("strasse"), QStringLiteral("straße"),
                       fullWidth(QStringLiteral("strasse")), fullWidth(QStringLiteral("straße"))}));
    // Full-width input folds back to half-width (ja-JP "ＡＢＣ" vs "abc").
    QVERIFY(SearchEngine::buildFtsQuery(QStringLiteral("ＡＢＣ"))
                .contains(quotedTerm(QStringLiteral("abc"))));

    // Bounded: repeated letters must not multiply the alternatives past the
    // cap (2^n spellings for 8 i's or 8 s's would otherwise explode).
    const QString manyI = SearchEngine::buildFtsQuery(QStringLiteral("iiiiiiii"));
    QVERIFY(manyI.count(QLatin1Char('*')) <= 8);
    QVERIFY(manyI.size() < 300);
    const QString manyS = SearchEngine::buildFtsQuery(QStringLiteral("ssssssss"));
    QVERIFY(manyS.count(QLatin1Char('*')) <= 8);
    QVERIFY(manyS.size() < 300);
}

void TestSearchEngine::likeEscapeRules()
{
    QCOMPARE(SearchEngine::likeEscape(QStringLiteral("normal text")), QStringLiteral("normal text"));
    QCOMPARE(SearchEngine::likeEscape(QStringLiteral("100% discount")), QStringLiteral("100\\% discount"));
    QCOMPARE(SearchEngine::likeEscape(QStringLiteral("user_name")), QStringLiteral("user\\_name"));
    QCOMPARE(SearchEngine::likeEscape(QStringLiteral("path\\to\\file")), QStringLiteral("path\\\\to\\\\file"));
    QCOMPARE(SearchEngine::likeEscape(QStringLiteral("%_\\")), QStringLiteral("\\%\\_\\\\"));
}

void TestSearchEngine::likeFallbackHonorsOrthographicVariants()
{
    const auto insert = [this](const char *hash, const QString &text) {
        ClipboardRecord record;
        record.hash = QByteArray(hash);
        record.type = ContentType::Text;
        record.textData = text;
        record.preview = text;
        record.timestamp = 1000;
        QVERIFY(m_storage->insertOrUpdate(record) > 0);
    };
    // LIKE does not fold diacritics the way unicode61 does, so the Turkish
    // fixture uses dotless ı without ş: the variant gap is ı/i, not ş/s.
    insert("like-dotless", QStringLiteral("ısık"));
    insert("like-sharp", QStringLiteral("Straße"));
    // Full-width lowercase: SQLite LIKE folds ASCII case only, so the
    // width twin of "abc" is "ａｂｃ", not "ＡＢＣ".
    insert("like-wide", QStringLiteral("ａｂｃ"));
    insert("like-plain", QStringLiteral("hello world"));

    // Drop FTS before the first text query so fetchPageSql takes the LIKE path.
    QSqlQuery drop(m_storage->database());
    QVERIFY(drop.exec(QStringLiteral("DROP TABLE IF EXISTS entries_fts")));
    QVERIFY(!SearchEngine::isFtsAvailable(m_storage->database()));

    const auto previewsFor = [this](const QString &query) {
        const FilterSpec filter = SearchEngine::parseQuery(query).filter;
        QStringList previews;
        for (const ClipboardRecord &record : m_storage->fetchPage(filter, {}, 50))
            previews << record.preview;
        return previews;
    };

    QVERIFY(previewsFor(QStringLiteral("isik")).contains(QStringLiteral("ısık")));
    QVERIFY(previewsFor(QStringLiteral("strasse")).contains(QStringLiteral("Straße")));
    QVERIFY(previewsFor(QStringLiteral("abc")).contains(QStringLiteral("ａｂｃ")));
    QVERIFY(previewsFor(QStringLiteral("hello")).contains(QStringLiteral("hello world")));

    const QStringList withoutSharp = previewsFor(QStringLiteral("hello OR Straße -strasse"));
    QVERIFY(withoutSharp.contains(QStringLiteral("hello world")));
    QVERIFY(!withoutSharp.contains(QStringLiteral("Straße")));

    QVERIFY(SearchEngine::orthographicVariants(QStringLiteral("iiiiiiii")).size() <= 8);
    QVERIFY(SearchEngine::orthographicVariants(QStringLiteral("ssssssss")).size() <= 8);
}

void TestSearchEngine::ftsAvailabilityAndExecution()
{
    QVERIFY(SearchEngine::isFtsAvailable(m_storage->database()));

    ClipboardRecord rec1;
    rec1.hash = QByteArrayLiteral("h1");
    rec1.type = ContentType::Text;
    rec1.textData = QStringLiteral("The quick brown fox jumps over the lazy dog");
    rec1.preview = QStringLiteral("The quick brown fox");
    rec1.timestamp = 1000;
    m_storage->insertOrUpdate(rec1);

    ClipboardRecord rec2;
    rec2.hash = QByteArrayLiteral("h2");
    rec2.type = ContentType::Text;
    rec2.textData = QStringLiteral("C++20 development with Qt 6 and KDE Frameworks");
    rec2.preview = QStringLiteral("C++20 development");
    rec2.timestamp = 2000;
    m_storage->insertOrUpdate(rec2);

    // Prefix search for "quick"
    FilterSpec f1;
    f1.searchText = QStringLiteral("qui");
    auto results1 = m_storage->fetchPage(f1, {}, 10);
    QCOMPARE(results1.size(), 1);
    QCOMPARE(results1.first().preview, QStringLiteral("The quick brown fox"));

    // Multi-term search
    FilterSpec f2;
    f2.searchText = QStringLiteral("qt frameworks");
    auto results2 = m_storage->fetchPage(f2, {}, 10);
    QCOMPARE(results2.size(), 1);
    QCOMPARE(results2.first().preview, QStringLiteral("C++20 development"));

    // No match
    FilterSpec f3;
    f3.searchText = QStringLiteral("nonexistentword123");
    auto results3 = m_storage->fetchPage(f3, {}, 10);
    QCOMPARE(results3.size(), 0);
}

void TestSearchEngine::ftsMatchesOcrText()
{
    ClipboardRecord image;
    image.hash = QByteArrayLiteral("img_ocr");
    image.type = ContentType::Image;
    image.blobData = QByteArrayLiteral("fakepngdata");
    image.hasBlob = true;
    image.preview = QStringLiteral("Screenshot 1");
    image.timestamp = 3000;
    const qint64 id = m_storage->insertOrUpdate(image);
    QVERIFY(id > 0);

    // Set OCR text
    QVERIFY(m_storage->setOcrText(id, QStringLiteral("Invoice #4092 Paid Successfully")));

    // Search query matching only the OCR text
    FilterSpec filter;
    filter.searchText = QStringLiteral("Invoice 4092");
    auto results = m_storage->fetchPage(filter, {}, 10);
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.first().id, id);
}

void TestSearchEngine::ftsTriggersOnUpdateAndDelete()
{
    ClipboardRecord rec;
    rec.hash = QByteArrayLiteral("touch_fts");
    rec.type = ContentType::Text;
    rec.textData = QStringLiteral("Original content alpha");
    rec.preview = QStringLiteral("Original content alpha");
    rec.timestamp = 1000;
    rec.sourceApp = QStringLiteral("app1");
    const qint64 id = m_storage->insertOrUpdate(rec);
    QVERIFY(id > 0);

    // Verify search matches
    FilterSpec f1;
    f1.searchText = QStringLiteral("alpha");
    QCOMPARE(m_storage->fetchPage(f1, {}, 10).size(), 1);

    // Touch via deduplication update with new sourceApp
    rec.timestamp = 2000;
    rec.sourceApp = QStringLiteral("app2");
    bool updated = false;
    m_storage->insertOrUpdate(rec, &updated);
    QVERIFY(updated);

    // Search still matches after update
    QCOMPARE(m_storage->fetchPage(f1, {}, 10).size(), 1);

    // Delete and verify FTS trigger deleted it
    QVERIFY(m_storage->remove(id));
    QCOMPARE(m_storage->fetchPage(f1, {}, 10).size(), 0);
}

void TestSearchEngine::ftsUpdatesWhenOcrTextChanges()
{
    ClipboardRecord image;
    image.hash = QByteArrayLiteral("ocr_update");
    image.type = ContentType::Image;
    image.blobData = QByteArrayLiteral("image");
    image.hasBlob = true;
    image.preview = QStringLiteral("Screenshot");
    image.timestamp = 1000;
    const qint64 id = m_storage->insertOrUpdate(image);
    QVERIFY(id > 0);

    QVERIFY(m_storage->setOcrText(id, QStringLiteral("initial recognized text")));
    FilterSpec initial;
    initial.searchText = QStringLiteral("initial");
    QCOMPARE(m_storage->fetchPage(initial, {}, 10).size(), 1);

    QVERIFY(m_storage->setOcrText(id, QStringLiteral("replacement recognized text")));
    QCOMPARE(m_storage->fetchPage(initial, {}, 10).size(), 0);
    FilterSpec replacement;
    replacement.searchText = QStringLiteral("replacement");
    QCOMPARE(m_storage->fetchPage(replacement, {}, 10).size(), 1);

    QVERIFY(m_storage->setOcrText(id, QString()));
    QCOMPARE(m_storage->fetchPage(replacement, {}, 10).size(), 0);
}

void TestSearchEngine::combinesSearchWithMetadataFilters()
{
    ClipboardRecord matching;
    matching.hash = QByteArrayLiteral("combined-match");
    matching.type = ContentType::Text;
    matching.textData = QStringLiteral("shared phrase");
    matching.preview = matching.textData;
    matching.timestamp = 2000;
    matching.sourceApp = QStringLiteral("terminal");
    matching.pinned = true;
    m_storage->insertOrUpdate(matching);

    ClipboardRecord wrongApp = matching;
    wrongApp.hash = QByteArrayLiteral("combined-wrong-app");
    wrongApp.sourceApp = QStringLiteral("browser");
    m_storage->insertOrUpdate(wrongApp);

    ClipboardRecord wrongPin = matching;
    wrongPin.hash = QByteArrayLiteral("combined-wrong-pin");
    wrongPin.pinned = false;
    m_storage->insertOrUpdate(wrongPin);

    FilterSpec filter;
    filter.searchText = QStringLiteral("shared");
    filter.sourceApp = QStringLiteral("terminal");
    filter.pinnedOnly = true;
    filter.fromMs = 2000;
    filter.toMs = 2000;
    const auto results = m_storage->fetchPage(filter, {}, 10);
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.first().hash, QByteArrayLiteral("combined-match"));
}

void TestSearchEngine::parsesFieldFilters()
{
    FilterSpec base;
    base.sortMode = FilterSpec::SortMode::MostUsed;
    const auto parsed = SearchEngine::parseQuery(
        QStringLiteral("app:firefox type:image tag:work tag:urgent pinned:yes has:ocr report"),
        base);

    QCOMPARE(parsed.filter.sourceApp, QStringLiteral("firefox"));
    QCOMPARE(parsed.filter.contentType, int(ContentType::Image));
    QCOMPARE(parsed.filter.tags,
             QStringList({QStringLiteral("work"), QStringLiteral("urgent")}));
    QVERIFY(parsed.filter.pinnedOnly);
    QVERIFY(parsed.filter.hasOcrOnly);
    QCOMPARE(parsed.filter.searchText, QStringLiteral("report"));
    QCOMPARE(parsed.filter.sortMode, FilterSpec::SortMode::MostUsed); // untouched base field
    QVERIFY(parsed.problems.isEmpty());
    QCOMPARE(parsed.applied.size(), 6);

    // Quoted field values keep their spaces; dates become bounds.
    const auto dated = SearchEngine::parseQuery(
        QStringLiteral("app:\"Visual Studio Code\" before:2024-01-31 after:7d"));
    QCOMPARE(dated.filter.sourceApp, QStringLiteral("Visual Studio Code"));
    // before: a date is the end of that day; after: a relative value is now - n.
    QCOMPARE(QDateTime::fromMSecsSinceEpoch(dated.filter.toMs).date(), QDate(2024, 1, 31));
    const qint64 sevenDaysAgo = QDateTime::currentMSecsSinceEpoch() - 7 * 24 * 60 * 60 * 1000;
    QVERIFY(qAbs(dated.filter.fromMs - sevenDaysAgo) < 60 * 1000);
    QCOMPARE(dated.filter.searchText, QString());

    // pinned:no clears a toolbar preset rather than being ignored.
    FilterSpec pinnedBase;
    pinnedBase.pinnedOnly = true;
    const auto unpinned = SearchEngine::parseQuery(QStringLiteral("pinned:no"), pinnedBase);
    QVERIFY(!unpinned.filter.pinnedOnly);
}

void TestSearchEngine::parsesFreeTextPhrasesAndExclusions()
{
    const auto parsed = SearchEngine::parseQuery(
        QStringLiteral("\"exact phrase\" invoice -draft -\"not wanted\" https://example.com"));
    QCOMPARE(parsed.text, QStringLiteral("\"exact phrase\" invoice https://example.com"));
    QCOMPARE(parsed.filter.searchText, parsed.text);
    QCOMPARE(parsed.filter.excludeText, QStringLiteral("draft \"not wanted\""));
    QVERIFY(parsed.problems.isEmpty());

    // A lone dash is ordinary text, not an exclusion.
    const auto dash = SearchEngine::parseQuery(QStringLiteral("-"));
    QCOMPARE(dash.text, QStringLiteral("-"));
    QCOMPARE(dash.filter.excludeText, QString());
}

void TestSearchEngine::reportsUnusableFieldValues()
{
    const auto parsed = SearchEngine::parseQuery(
        QStringLiteral("type:video pinned:maybe has:image before:nonsense keep"));
    QCOMPARE(parsed.filter.contentType, -1);
    QVERIFY(!parsed.filter.hasOcrOnly);
    QVERIFY(!parsed.filter.pinnedOnly);
    QCOMPARE(parsed.filter.toMs, qint64(0));
    QCOMPARE(parsed.problems.size(), 4);
    QCOMPARE(parsed.text, QStringLiteral("keep"));
}

void TestSearchEngine::buildFtsQueryKeepsPhrases()
{
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("\"one two\"")),
             expectedTerm(QStringLiteral("one two")));
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("alpha \"one two\" beta")),
             expectedTerm(QStringLiteral("alpha")) + QStringLiteral(" AND ")
                 + expectedTerm(QStringLiteral("one two")) + QStringLiteral(" AND ")
                 + expectedTerm(QStringLiteral("beta")));
    // Inner quotes are escaped, inner whitespace collapses; the phrase carries
    // an i, so both dotless/dotted spellings are offered (plus widths).
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("\"say \"hi\"  now\"")),
             QStringLiteral("(%1 OR %2 OR %3 OR %4)")
                 .arg(quotedTerm(QStringLiteral("say \"hi\" now")),
                      quotedTerm(QStringLiteral("say \"hı\" now")),
                      quotedTerm(fullWidth(QStringLiteral("say \"hi\" now"))),
                      quotedTerm(fullWidth(QStringLiteral("say \"hı\" now")))));
}

void TestSearchEngine::negatedTermsRoundTrip()
{
    // A saved search restores its non-widget fields through the search box;
    // negatedTerms() and parseQuery() must round-trip them.
    QCOMPARE(SearchEngine::negatedTerms(QStringLiteral("draft \"not now\"")),
             QStringLiteral("-draft -\"not now\""));

    const auto parsed = SearchEngine::parseQuery(
        QStringLiteral("report has:ocr /id-\\d+/ ")
        + SearchEngine::negatedTerms(QStringLiteral("draft \"not now\"")));
    QVERIFY(parsed.filter.hasOcrOnly);
    QCOMPARE(parsed.filter.regexText, QStringLiteral("id-\\d+"));
    QCOMPARE(parsed.filter.searchText, QStringLiteral("report"));
    QCOMPARE(parsed.filter.excludeText, QStringLiteral("draft \"not now\""));
    QCOMPARE(parsed.problems.size(), 0);
}

void TestSearchEngine::appliesExclusionsAndOcrFilter()
{
    ClipboardRecord keep;
    keep.hash = QByteArrayLiteral("keep");
    keep.type = ContentType::Text;
    keep.textData = QStringLiteral("invoice 42 paid");
    keep.preview = keep.textData;
    keep.timestamp = 1000;
    const qint64 keepId = m_storage->insertOrUpdate(keep);

    ClipboardRecord drop;
    drop.hash = QByteArrayLiteral("drop");
    drop.type = ContentType::Text;
    drop.textData = QStringLiteral("invoice 43 draft");
    drop.preview = drop.textData;
    drop.timestamp = 2000;
    m_storage->insertOrUpdate(drop);

    // An entry with no text at all must survive an exclusion (NULL NOT LIKE).
    ClipboardRecord image;
    image.hash = QByteArrayLiteral("image");
    image.type = ContentType::Image;
    image.blobData = QByteArrayLiteral("png");
    image.hasBlob = true;
    image.preview = QStringLiteral("Screenshot");
    image.timestamp = 3000;
    m_storage->insertOrUpdate(image);

    FilterSpec exclude;
    exclude.searchText = QStringLiteral("invoice");
    exclude.excludeText = QStringLiteral("draft");
    const auto excluded = m_storage->fetchPage(exclude, {}, 10);
    QCOMPARE(excluded.size(), 1);
    QCOMPARE(excluded.first().hash, QByteArrayLiteral("keep"));

    FilterSpec excludeOnly;
    excludeOnly.excludeText = QStringLiteral("draft");
    QCOMPARE(m_storage->fetchPage(excludeOnly, {}, 10).size(), 2);

    // Phrase search requires the words to be adjacent.
    FilterSpec phrase;
    phrase.searchText = QStringLiteral("\"42 paid\"");
    QCOMPARE(m_storage->fetchPage(phrase, {}, 10).size(), 1);
    FilterSpec notAdjacent;
    notAdjacent.searchText = QStringLiteral("\"paid 42\"");
    QCOMPARE(m_storage->fetchPage(notAdjacent, {}, 10).size(), 0);

    // has:ocr only matches entries carrying OCR text.
    FilterSpec ocr;
    ocr.hasOcrOnly = true;
    QCOMPARE(m_storage->fetchPage(ocr, {}, 10).size(), 0);
    QVERIFY(m_storage->setOcrText(keepId, QStringLiteral("recognized")));
    const auto withOcr = m_storage->fetchPage(ocr, {}, 10);
    QCOMPARE(withOcr.size(), 1);
    QCOMPARE(withOcr.first().id, keepId);
}

void TestSearchEngine::appliesSearchScope()
{
    // The query shape carries the FTS5 column filter.
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("a"), FilterSpec::SearchScope::Ocr),
             QStringLiteral("ocr_text : (%1)").arg(expectedTerm(QStringLiteral("a"))));
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("a"), FilterSpec::SearchScope::Preview),
             QStringLiteral("preview : (%1)").arg(expectedTerm(QStringLiteral("a"))));
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("a"), FilterSpec::SearchScope::FullText),
             QStringLiteral("text_data : (%1)").arg(expectedTerm(QStringLiteral("a"))));
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("a"), FilterSpec::SearchScope::All),
             expectedTerm(QStringLiteral("a")));

    ClipboardRecord inFullText;
    inFullText.hash = QByteArrayLiteral("scope-full");
    inFullText.type = ContentType::Text;
    inFullText.textData = QStringLiteral("needle only in the payload");
    inFullText.preview = QStringLiteral("payload entry");
    inFullText.timestamp = 1000;
    m_storage->insertOrUpdate(inFullText);

    ClipboardRecord inPreview;
    inPreview.hash = QByteArrayLiteral("scope-preview");
    inPreview.type = ContentType::Text;
    inPreview.preview = QStringLiteral("needle in preview");
    inPreview.textData = QStringLiteral("payload without the word");
    inPreview.timestamp = 2000;
    m_storage->insertOrUpdate(inPreview);

    ClipboardRecord inOcr;
    inOcr.hash = QByteArrayLiteral("scope-ocr");
    inOcr.type = ContentType::Image;
    inOcr.blobData = QByteArrayLiteral("png");
    inOcr.hasBlob = true;
    inOcr.preview = QStringLiteral("image entry");
    inOcr.timestamp = 3000;
    const qint64 ocrId = m_storage->insertOrUpdate(inOcr);
    QVERIFY(m_storage->setOcrText(ocrId, QStringLiteral("needle seen by OCR")));

    const auto count = [this](FilterSpec::SearchScope scope) {
        FilterSpec filter;
        filter.searchText = QStringLiteral("needle");
        filter.searchScope = scope;
        return m_storage->fetchPage(filter, {}, 10).size();
    };
    QCOMPARE(count(FilterSpec::SearchScope::All), 3);
    QCOMPARE(count(FilterSpec::SearchScope::Preview), 1);
    QCOMPARE(count(FilterSpec::SearchScope::FullText), 1);
    QCOMPARE(count(FilterSpec::SearchScope::Ocr), 1);

    // Field filters and the scope combine.
    FilterSpec combined;
    combined.searchText = QStringLiteral("needle");
    combined.searchScope = FilterSpec::SearchScope::Ocr;
    combined.hasOcrOnly = true;
    const auto ocrOnly = m_storage->fetchPage(combined, {}, 10);
    QCOMPARE(ocrOnly.size(), 1);
    QCOMPARE(ocrOnly.first().id, ocrId);
}

void TestSearchEngine::parsesBooleanOperators()
{
    // Uppercase OR separates alternatives; AND is implicit and binds tighter.
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("alpha OR beta")),
             expectedTerm(QStringLiteral("alpha")) + QStringLiteral(" OR ")
                 + expectedTerm(QStringLiteral("beta")));
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("a b OR c")),
             expectedTerm(QStringLiteral("a")) + QStringLiteral(" AND ")
                 + expectedTerm(QStringLiteral("b")) + QStringLiteral(" OR ")
                 + expectedTerm(QStringLiteral("c")));
    // Lowercase words stay terms, so searching for "or" still works.
    QCOMPARE(SearchEngine::buildFtsQuery(QStringLiteral("cats or dogs")),
             expectedTerm(QStringLiteral("cats")) + QStringLiteral(" AND ")
                 + expectedTerm(QStringLiteral("or")) + QStringLiteral(" AND ")
                 + expectedTerm(QStringLiteral("dogs")));

    const auto groups = SearchEngine::orGroups(QStringLiteral("a \"b c\" OR d"));
    QCOMPARE(groups.size(), 2);
    QCOMPARE(groups.at(0), QStringList({QStringLiteral("a"), QStringLiteral("b c")}));
    QCOMPARE(groups.at(1), QStringList({QStringLiteral("d")}));

    // Highlight terms drop operators and quoting.
    QCOMPARE(SearchEngine::textTerms(QStringLiteral("\"one two\" AND alpha OR beta")),
             QStringList({QStringLiteral("one two"), QStringLiteral("alpha"),
                          QStringLiteral("beta")}));

    // NOT (like a -prefix) turns the next term into an exclusion.
    const auto notQuery = SearchEngine::parseQuery(QStringLiteral("keep NOT draft"));
    QCOMPARE(notQuery.text, QStringLiteral("keep"));
    QCOMPARE(notQuery.filter.excludeText, QStringLiteral("draft"));
    QCOMPARE(notQuery.problems.size(), 0);
}

void TestSearchEngine::appliesOrAndNotEndToEnd()
{
    const auto insert = [this](const char *hash, const QString &text, qint64 timestamp) {
        ClipboardRecord record;
        record.hash = QByteArray(hash);
        record.type = ContentType::Text;
        record.textData = text;
        record.preview = text;
        record.timestamp = timestamp;
        return m_storage->insertOrUpdate(record);
    };
    insert("or-alpha", QStringLiteral("alpha only"), 1000);
    insert("or-beta", QStringLiteral("beta only"), 2000);
    insert("or-gamma", QStringLiteral("gamma only"), 3000);

    FilterSpec alternatives;
    alternatives.searchText = QStringLiteral("alpha OR beta");
    QCOMPARE(m_storage->fetchPage(alternatives, {}, 10).size(), 2);

    FilterSpec andTerms;
    andTerms.searchText = QStringLiteral("alpha AND beta");
    QCOMPARE(m_storage->fetchPage(andTerms, {}, 10).size(), 0);

    // The whole raw query goes through parseQuery, as the UI does: "NOT" becomes
    // an exclusion, so only the two non-alpha entries remain.
    const auto parsedExcluded = SearchEngine::parseQuery(QStringLiteral("only NOT alpha"));
    const auto withoutAlpha = m_storage->fetchPage(parsedExcluded.filter, {}, 10);
    QCOMPARE(withoutAlpha.size(), 2);
    for (const ClipboardRecord &record : withoutAlpha)
        QVERIFY(!record.preview.contains(QStringLiteral("alpha")));
}

void TestSearchEngine::parsesAndAppliesRegex()
{
    // Valid pattern: stored on the filter and reported as applied.
    const auto parsed = SearchEngine::parseQuery(QStringLiteral("/^id-\\d{4}$/ extra"));
    QCOMPARE(parsed.filter.regexText, QStringLiteral("^id-\\d{4}$"));
    QCOMPARE(parsed.text, QStringLiteral("extra"));
    QCOMPARE(parsed.problems.size(), 0);
    QCOMPARE(parsed.applied.size(), 1);

    // Invalid pattern: reported, never applied.
    const auto invalid = SearchEngine::parseQuery(QStringLiteral("/[unclosed/"));
    QVERIFY(invalid.filter.regexText.isEmpty());
    QCOMPARE(invalid.problems.size(), 1);

    // Only one pattern per search.
    const auto two = SearchEngine::parseQuery(QStringLiteral("/a/ /b/"));
    QCOMPARE(two.filter.regexText, QStringLiteral("a"));
    QCOMPARE(two.problems.size(), 1);

    // Ordinary paths do not become regexes.
    const auto path = SearchEngine::parseQuery(QStringLiteral("file /usr/bin/env"));
    QVERIFY(path.filter.regexText.isEmpty());
    QCOMPARE(path.text, QStringLiteral("file /usr/bin/env"));

    ClipboardRecord matching;
    matching.hash = QByteArrayLiteral("rx-match");
    matching.type = ContentType::Text;
    matching.textData = QStringLiteral("build id-1234 finished");
    matching.preview = QStringLiteral("build id-1234");
    matching.timestamp = 1000;
    const qint64 matchId = m_storage->insertOrUpdate(matching);

    ClipboardRecord other;
    other.hash = QByteArrayLiteral("rx-other");
    other.type = ContentType::Text;
    other.textData = QStringLiteral("build id-abcd finished");
    other.preview = QStringLiteral("build id-abcd");
    other.timestamp = 2000;
    m_storage->insertOrUpdate(other);

    FilterSpec regex;
    regex.regexText = QStringLiteral("id-\\d{4}");
    const auto hits = m_storage->fetchPage(regex, {}, 10);
    QCOMPARE(hits.size(), 1);
    QCOMPARE(hits.first().id, matchId);

    // Scope restricts the regex to one column: the preview holds "id-abcd".
    FilterSpec previewHits;
    previewHits.regexText = QStringLiteral("id-[a-z]{4}");
    previewHits.searchScope = FilterSpec::SearchScope::Preview;
    QCOMPARE(m_storage->fetchPage(previewHits, {}, 10).size(), 1);

    // Regex combines with a text query (both must match).
    FilterSpec combined;
    combined.regexText = QStringLiteral("id-\\d{4}");
    combined.searchText = QStringLiteral("build");
    QCOMPARE(m_storage->fetchPage(combined, {}, 10).size(), 1);
    FilterSpec contradicted = combined;
    contradicted.searchText = QStringLiteral("nonsense");
    QCOMPARE(m_storage->fetchPage(contradicted, {}, 10).size(), 0);

    // Paging reports hasMore when another match exists beyond the page.
    FilterSpec paged;
    paged.regexText = QStringLiteral("id-");
    bool hasMore = false;
    const auto first = m_storage->fetchPage(paged, {}, 1, &hasMore);
    QCOMPARE(first.size(), 1);
    QVERIFY(hasMore);
    const auto second = m_storage->fetchPage(paged, {}, 10, &hasMore);
    QCOMPARE(second.size(), 2);
    QVERIFY(!hasMore);
}

void TestSearchEngine::normalizesFilterJsonLimits()
{
    QJsonObject json;
    json.insert("searchText", "needle");
    QJsonArray tags;
    tags.append(QStringLiteral("  one  "));
    tags.append(QStringLiteral("one")); // duplicate, different case/spacing
    tags.append(QString(200, QLatin1Char('x'))); // overlong: dropped
    for (int i = 0; i < 40; ++i)
        tags.append(QStringLiteral("tag%1").arg(i));
    json.insert("tags", tags);
    json.insert("contentType", 99); // invalid: falls back to all
    json.insert("groupId", 0); // non-positive: dropped
    json.insert("fromMs", -5);
    json.insert("toMs", -7);

    const FilterSpec filter = FilterSpec::fromJson(json);
    QCOMPARE(filter.searchText, QStringLiteral("needle"));
    QCOMPARE(filter.contentType, -1);
    QVERIFY(!filter.groupId.has_value());
    QCOMPARE(filter.fromMs, qint64(0));
    QCOMPARE(filter.toMs, qint64(0));
    QCOMPARE(filter.tags.size(), 32); // tag cap
    QVERIFY(filter.tags.contains(QStringLiteral("one")));
    QVERIFY(!filter.tags.contains(QString(200, QLatin1Char('x'))));

    // Valid values survive normalization untouched.
    QJsonObject good;
    good.insert("contentType", int(ContentType::Image));
    good.insert("groupId", 42);
    good.insert("fromMs", 1000);
    good.insert("toMs", 2000);
    const FilterSpec goodFilter = FilterSpec::fromJson(good);
    QCOMPARE(goodFilter.contentType, int(ContentType::Image));
    QCOMPARE(goodFilter.groupId.value(), qint64(42));
    QCOMPARE(goodFilter.fromMs, qint64(1000));
    QCOMPARE(goodFilter.toMs, qint64(2000));
}

void TestSearchEngine::reportsInvalidRegexAsIncomplete()
{
    bool incomplete = false;
    bool hasMore = false;

    FilterSpec invalid;
    invalid.regexText = QStringLiteral("(");
    const auto page = m_storage->fetchPage(invalid, {}, 10, &hasMore, &incomplete);
    QVERIFY(page.isEmpty());
    QVERIFY(incomplete); // not a clean "no matches"
    QVERIFY(!hasMore);

    FilterSpec tooLong;
    tooLong.regexText = QString(201, QLatin1Char('a'));
    incomplete = false;
    QVERIFY(m_storage->fetchPage(tooLong, {}, 10, &hasMore, &incomplete).isEmpty());
    QVERIFY(incomplete);
}

QTEST_GUILESS_MAIN(TestSearchEngine)
#include "tst_searchengine.moc"
