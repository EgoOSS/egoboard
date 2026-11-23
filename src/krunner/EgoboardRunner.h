#pragma once

#include <KRunner/AbstractRunner>

#include <memory>

#include "EntryRow.h"
#include "RunnerActions.h"

class EgoboardRunner : public KRunner::AbstractRunner {
    Q_OBJECT
public:
    EgoboardRunner(QObject *parent, const KPluginMetaData &metaData);

    void match(KRunner::RunnerContext &context) override;
    void run(const KRunner::RunnerContext &context, const KRunner::QueryMatch &match) override;

    // Icon for a content type id from EntryRow ("text", "html", "image", "files").
    static QString iconForType(const QString &typeId);
    // Icon and label of a per-match action in the KRunner action menu.
    static QString actionIcon(RunnerActions::Kind kind);
    static QString actionLabel(RunnerActions::Kind kind, bool pinned);
    // "Firefox · text · pinned" — what KRunner shows under the preview.
    static QString subtextFor(const EntryRow &row);
    // Display label for a matchCategory() id ("text" | "images" | "files").
    static QString categoryLabel(const QString &category);

private:
    // KRunner calls match()/run() on a transient worker thread, so the D-Bus
    // lookup is queued to this object's thread and runs as async calls with a
    // hard timeout — a hung or absent Egoboard can never block KRunner's
    // results (the old per-call blocking D-Bus could stall a keystroke for
    // the full 25 s default timeout).
    struct QueryState {
        explicit QueryState(const KRunner::RunnerContext &ctx) : context(ctx) {}
        KRunner::RunnerContext context; // shares the live query with KRunner
        bool abandoned = false;         // set when the timeout stops waiting
    };
    void startSearch(const QString &needle, const KRunner::RunnerContext &context);
    void callSearchDetailed(const QString &needle, std::shared_ptr<QueryState> state);
    void callSearchLegacy(const QString &needle, std::shared_ptr<QueryState> state);
    void addRows(const QStringList &rows, const QString &needle,
                 KRunner::RunnerContext &context);
    void addLaunchMatch(KRunner::RunnerContext &context);
};
