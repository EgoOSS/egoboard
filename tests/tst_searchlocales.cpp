#include <QtTest>

#include "SearchEngine.h"
#include "StorageManager.h"

#include <QRandomGenerator>
#include <QSqlQuery>
#include <QTemporaryDir>

// P10-34 evidence matrix: does find-as-typed honour each script's own rules on
// the shipped FTS5 tokenizer (unicode61)? The assertions state the *desired*
// contract. A cell the tokenizer cannot meet today carries QEXPECT_FAIL with the
// gap that owns it, so a future fix turns it into an unexpected pass (XPASS) and
// this matrix, docs/p10-34-lexical-search.md and ROADMAP P10-34 move together.
class TestSearchLocales : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void turkishDotlessI();
    void germanSharpS();
    void japaneseRunAndWidth();
    void cleanupTestCase();

private:
    qint64 insert(const QByteArray &hash, const QString &text);
    bool matches(const QString &query, qint64 id) const;
    QTemporaryDir m_dir;
    StorageManager *m_storage = nullptr;
};

void TestSearchLocales::init()
{
    delete m_storage;
    m_storage = new StorageManager(m_dir.filePath(
        QStringLiteral("locales-%1.db").arg(QRandomGenerator::global()->generate64())));
    if (!SearchEngine::isFtsAvailable(m_storage->database()))
        QSKIP("FTS5 is not available; the LIKE fallback is not the subject here");

    // The matrix must say which tokenizer it measured, so the recorded evidence
    // cannot silently belong to another SQLite build.
    static bool reported = false;
    if (!reported) {
        reported = true;
        QSqlQuery q(m_storage->database());
        if (q.exec(QStringLiteral("SELECT sqlite_version()")) && q.next())
            qInfo("P10-34 sqlite_version=%s", qPrintable(q.value(0).toString()));
        if (q.exec(QStringLiteral(
                       "SELECT sql FROM sqlite_master WHERE name='entries_fts'"))
            && q.next())
            qInfo("P10-34 entries_fts: %s", qPrintable(q.value(0).toString()));
    }
}

void TestSearchLocales::cleanupTestCase()
{
    delete m_storage; // final fixture; without this LSAN flags it at exit
    m_storage = nullptr;
}

qint64 TestSearchLocales::insert(const QByteArray &hash, const QString &text)
{
    ClipboardRecord record;
    record.hash = hash;
    record.type = ContentType::Text;
    record.textData = text;
    record.preview = text;
    record.timestamp = 1000;
    const qint64 id = m_storage->insertOrUpdate(record);
    Q_ASSERT(id > 0);
    return id;
}

bool TestSearchLocales::matches(const QString &query, qint64 id) const
{
    FilterSpec filter;
    filter.searchText = query;
    const auto page = m_storage->fetchPage(filter, {}, 50);
    for (const ClipboardRecord &record : page) {
        if (record.id == id)
            return true;
    }
    qInfo("P10-34 no match: query=%s id=%lld (page %lld)",
          qPrintable(query), static_cast<long long>(id),
          static_cast<long long>(page.size()));
    return false;
}

void TestSearchLocales::turkishDotlessI()
{
    // tr-TR: "IŞIK" and "ışık" are the same word. unicode61 folds the uppercase
    // I to ASCII "i" but keeps the lowercase dotless "ı" as its own letter, so
    // one word becomes two tokens and the two spellings never meet.
    const qint64 caps = insert(QByteArrayLiteral("tr-caps"), QStringLiteral("IŞIK"));
    const qint64 lower = insert(QByteArrayLiteral("tr-lower"), QStringLiteral("ışık"));
    qInfo("P10-34 tr-TR: \"IŞIK\" vs \"ışık\" -> caps=%d lower=%d",
          int(matches(QStringLiteral("ışık"), caps)),
          int(matches(QStringLiteral("ışık"), lower)));

    // Same spelling in, same spelling out: this works today.
    QVERIFY(matches(QStringLiteral("ışık"), lower));
    QVERIFY(matches(QStringLiteral("IŞIK"), caps));

    // Case-insensitivity across the dotted/dotless pair: the query-side
    // variant layer offers both spellings for any term carrying i/ı, so the two
    // spellings meet without an index change.
    QVERIFY(matches(QStringLiteral("isik"), lower));
    QVERIFY(matches(QStringLiteral("ışık"), caps));

    // The diacritic folds that do work are pinned here so a tokenizer change
    // cannot regress them.
    QVERIFY(matches(QStringLiteral("istanbul"), insert(QByteArrayLiteral("tr-istanbul"),
                                                      QStringLiteral("İstanbul"))));
    QVERIFY(matches(QStringLiteral("sirket"), insert(QByteArrayLiteral("tr-sirket"),
                                                    QStringLiteral("Şirket"))));
    QVERIFY(matches(QStringLiteral("SIRKET"), insert(QByteArrayLiteral("tr-sirket-caps"),
                                                     QStringLiteral("şirket"))));
}

void TestSearchLocales::germanSharpS()
{
    // de-DE: "Straße" and "STRASSE" are the same word. unicode61 keeps ß, so the
    // ß and ss spellings never meet, in either direction.
    const qint64 sharp = insert(QByteArrayLiteral("de-sharp"), QStringLiteral("Straße"));
    const qint64 doubleS = insert(QByteArrayLiteral("de-ss"), QStringLiteral("STRASSE"));
    qInfo("P10-34 de-DE: \"Straße\"/\"STRASSE\" -> strasse=%d straße=%d",
          int(matches(QStringLiteral("strasse"), sharp)),
          int(matches(QStringLiteral("straße"), doubleS)));

    QVERIFY(matches(QStringLiteral("straße"), sharp));
    QVERIFY(matches(QStringLiteral("strasse"), doubleS));

    // The query-side variant layer offers ß/ss for any term carrying either.
    QVERIFY(matches(QStringLiteral("strasse"), sharp));
    QVERIFY(matches(QStringLiteral("straße"), doubleS));

    // Umlaut folding already works and stays pinned.
    QVERIFY(matches(QStringLiteral("uber"), insert(QByteArrayLiteral("de-uber"),
                                                  QStringLiteral("Über"))));
    QVERIFY(matches(QStringLiteral("grosse"), insert(QByteArrayLiteral("de-grosse"),
                                                    QStringLiteral("Grosse"))));
}

void TestSearchLocales::japaneseRunAndWidth()
{
    // ja-JP: a run of CJK characters is one token. A query matches only as a
    // prefix of that run, so mid-run words and full-width/half-width variants
    // are invisible.
    const qint64 city = insert(QByteArrayLiteral("ja-city"), QStringLiteral("東京都"));
    const qint64 tower = insert(QByteArrayLiteral("ja-tower"), QStringLiteral("東京タワー"));
    qInfo("P10-34 ja-JP: 東京=%d 京都=%d タワー=%d",
          int(matches(QStringLiteral("東京"), city)),
          int(matches(QStringLiteral("京都"), city)),
          int(matches(QStringLiteral("タワー"), tower)));

    QVERIFY(matches(QStringLiteral("東京"), city)); // prefix of the run
    QEXPECT_FAIL("", "P10-34 gap: a CJK run is one token, so mid-run words miss", Continue);
    QVERIFY(matches(QStringLiteral("京都"), city));
    QEXPECT_FAIL("", "P10-34 gap: a CJK run is one token, so tail words miss", Continue);
    QVERIFY(matches(QStringLiteral("タワー"), tower));

    // Full-width/half-width: the query-side width variant folds "abc" to
    // "ＡＢＣ" (the CJK run gaps above stay open on a tokenizer).
    const qint64 fullWidth = insert(QByteArrayLiteral("ja-wide"), QStringLiteral("ＡＢＣ"));
    QVERIFY(matches(QStringLiteral("abc"), fullWidth));
    QVERIFY(matches(QStringLiteral("ＡＢＣ"), insert(QByteArrayLiteral("ja-half"),
                                                    QStringLiteral("abc"))));
}

QTEST_GUILESS_MAIN(TestSearchLocales)
#include "tst_searchlocales.moc"
