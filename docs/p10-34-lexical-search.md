# P10-34 — scoped proposal review: lexical search truth for non-ASCII scripts

Status: **scoped, first step delivered (2026-12-13)**. The proposal stays out of
the Open-work queue until the decision below is revisited; only the evidence
matrix shipped.

## 1. Scope and bounds

**Objective.** Find-as-typed honors each script's own rules: Turkish
dotted/dotless i, German ß/ss, CJK word boundaries, locale-aware sort. Lexical
correctness only — semantic search stays behind the never-line.

**In bounds:** the FTS5 tokenizer choice, the query builder in
`SearchEngine`, the FTS index definition in `DatabaseSchema`, and the
evidence that gates all three.

**Out of bounds:** a different search backend, remote or model-assisted
ranking, any network access at build or run time, and any change to stored
entry bytes or paste payloads.

## 2. Constraint audit

| Constraint | Result |
| --- | --- |
| `egoboard_core` stays QtCore+Sql only | Holds: the matrix is a core-only ctest binary. |
| No bundled content, no downloads | Holds: no tokenizer or dictionary is shipped; the evidence run is offline. |
| Additive, data-safe migration | Holds: nothing migrated. An index rebuild is derived-data only. |
| Parameterized SQL | Holds: the matrix goes through `StorageManager::fetchPage`. |
| Performance is a feature | Open: a tokenizer change needs its own `--bench=100000` FTS leg. |

## 3. Method

`tests/tst_searchlocales.cpp` inserts one entry per cell, searches it through
the shipped path (`FilterSpec.searchText` → `SearchEngine::buildFtsQuery` →
`entries_fts`), and prints `sqlite_version` plus the live `entries_fts` DDL, so
the evidence names the exact build it measured. Each assertion states the
*desired* contract. A cell the current tokenizer cannot meet carries
`QEXPECT_FAIL` with the gap that owns it.

Why `QEXPECT_FAIL` and not a skipped or inverted assertion: when a fix lands,
the cell turns into an unexpected pass (XPASS) and Qt fails the test. That
forces the matrix, this document and the ROADMAP row to move together, so the
record cannot drift into a claim nobody re-checked.

## 4. Evidence (2026-12-13)

Environment: SQLite 3.54.1 (system), Qt 6.12.1, `tokenize='unicode61'`, offline.
Run: `ctest --test-dir build -R '^tst_searchlocales$' --output-on-failure`.

| Locale | Stored | Query | Result | Verdict |
| --- | --- | --- | --- | --- |
| tr-TR | `İstanbul` | `istanbul` | match | pass (İ → i, diacritic removed) |
| tr-TR | `Şirket` | `sirket` | match | pass (Ş → s) |
| tr-TR | `şirket` | `SIRKET` | match | pass (I → i) |
| tr-TR | `ışık` | `ışık` | match | pass (same spelling) |
| tr-TR | `IŞIK` | `IŞIK` | match | pass (same spelling) |
| tr-TR | `ışık` | `isik` | **no match** | **gap**: dotless ı stays a separate token |
| tr-TR | `IŞIK` | `ışık` | **no match** | **gap**: uppercase I folds to i, stored ı does not |
| de-DE | `Über` | `uber` | match | pass (Ü → u) |
| de-DE | `Straße` | `straße` | match | pass (same spelling) |
| de-DE | `Straße` | `strasse` | **no match** | **gap**: ß is not folded to ss |
| de-DE | `STRASSE` | `straße` | **no match** | **gap**: ss is not folded to ß |
| ja-JP | `東京都` | `東京` | match | pass (prefix of the run) |
| ja-JP | `東京都` | `京都` | **no match** | **gap**: a CJK run is one token |
| ja-JP | `東京タワー` | `タワー` | **no match** | **gap**: no mid/tail matching |
| ja-JP | `ＡＢＣ` | `abc` | **no match** | **gap**: full-width not folded |

Summary: 8 of 15 cells pass, 7 fail. The tr-TR split is the most damaging one
for a Turkish user: the same word typed in caps and in lowercase produces two
tokens, so a search finds only the half of the history that matches the case it
was typed in. de-DE and ja-JP fail in narrower ways but for the same reason:
one tokenizer rule per script, applied to all scripts.

`remove_diacritics 2` was tested as a cheaper first knob: it changes none of
the seven cells. Locale-aware sort (`ORDER BY … COLLATE`) is not exercised —
the shipped sort modes are timestamp, usage and title, and none is a collation
surface yet.

## 5. Options

| Option | Effect | Cost / risk | Verdict |
| --- | --- | --- | --- |
| Keep `unicode61` | no change | the 7 gaps stay | status quo |
| `unicode61 remove_diacritics 2` | none (measured) | index rebuild for nothing | rejected |
| ICU tokenizer | tr/de segmentation, no ß↔ss | **not available**: SQLite is built without the ICU tokenizer extension (`no such tokenizer: icu`); shipping it means bundling ICU and a custom SQLite build | rejected for now |
| `trigram` tokenizer | mid-run CJK and ß cells improve | substring MATCH only for ≥3-char queries; changes prefix semantics for every script; index cost; full behavior change | defer, needs its own review |
| Query-side orthographic variants | generates `ı`/`i` and `ß`/`ss` alternatives per term in `buildFtsQuery` | no migration, no new dependency; widens recall for every query that contains those letters; must stay bounded and test-pinned | **recommended next slice** |
| Index-side normalization column | one canonical form for index and query | schema change plus rebuild; needs the migration review | defer |

## 6. Decision

1. **Do not change the tokenizer now.** Every candidate is either unavailable in
   this build (ICU), a behavior change far wider than the two scripts that need
   it (trigram), or costs a rebuild for no measured gain
   (`remove_diacritics 2`).
2. **Keep the matrix as a permanent gate.** It names the gaps instead of hiding
   them, and it fails if they silently change.
3. **Next slice: query-side orthographic variants** for `ı`/`i` and `ß`/`ss` in
   `SearchEngine::buildFtsQuery`, behind its own ROADMAP row. It needs no
   migration, no dependency and no schema change, and it turns the tr-TR and
   de-DE gaps into passes without touching the index.
4. **Any tokenizer change stays gated** on an FTS leg in `--bench=100000`, per
   the proposal's acceptance clause.

## 7. What this review did not settle

- **CJK segmentation.** Query-side variants cannot split a run; only a
  tokenizer (trigram or a segmenter) can. It stays open with the evidence above.
- **Locale-aware sort.** No shipped surface uses a collation yet. A locale-sort
  row is needed before this can be claimed.
- **Mixed-script entries** and emoji-only queries are not in the matrix.
- **Cost of variants on the query builder**: the next slice must prove the
  expression stays bounded (no combinatorial blow-up on `ssss` or repeated `i`)
  and that FTS query planning cost stays flat in the existing bench leg.
