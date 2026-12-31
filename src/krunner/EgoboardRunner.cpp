#include "EgoboardRunner.h"

#include <KLocalizedString>
#include <KPluginFactory>
#include <KRunner/Action>
#include <KRunner/QueryMatch>
#include <KRunner/RunnerContext>

#ifdef EGOBOARD_HAVE_KSERVICE
#include <KIO/ApplicationLauncherJob>
#include <KService>
#endif

#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QIcon>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>

#include <memory>

K_PLUGIN_CLASS_WITH_JSON(EgoboardRunner, "egoboardrunner.json")

namespace {
constexpr int kMaxMatches = 8;
constexpr int kServerPreviewChars = 200; // legacy Search() rows
// One lookup per keystroke must give up quickly: a hung Egoboard stops
// feeding matches instead of holding the query open forever.
constexpr int kQueryTimeoutMs = 5000;
constexpr auto kService = "org.egoboard.Egoboard";
constexpr auto kPath = "/org/egoboard/Egoboard";
constexpr auto kIface = "org.egoboard.Egoboard"; // read interface
// Control (write) interface: Paste/Copy/Pin/Delete live here. The split lets
// the service restrict automation callers (KRunner qualifies) instead of
// accepting any same-UID process.
constexpr auto kControlIface = "org.egoboard.Egoboard.Control";
}

EgoboardRunner::EgoboardRunner(QObject *parent, const KPluginMetaData &metaData)
    : KRunner::AbstractRunner(parent, metaData)
{
    addSyntax(KRunner::RunnerSyntax(QStringLiteral("eb :q:"), QStringLiteral("Search Egoboard clipboard history")));
    setTriggerWords({QStringLiteral("eb ")});
    setMinLetterCount(1);
}

QString EgoboardRunner::iconForType(const QString &typeId)
{
    if (typeId == QLatin1String("image"))
        return QStringLiteral("image-x-generic");
    if (typeId == QLatin1String("files"))
        return QStringLiteral("folder");
    if (typeId == QLatin1String("html"))
        return QStringLiteral("text-html");
    return QStringLiteral("edit-paste");
}

QString EgoboardRunner::actionIcon(RunnerActions::Kind kind)
{
    switch (kind) {
    case RunnerActions::Kind::Copy:
        return QStringLiteral("edit-copy");
    case RunnerActions::Kind::Pin:
    case RunnerActions::Kind::Unpin:
        return QStringLiteral("bookmark-new");
    case RunnerActions::Kind::Delete:
        return QStringLiteral("edit-delete");
    case RunnerActions::Kind::Paste:
        break;
    }
    return QStringLiteral("edit-paste");
}

QString EgoboardRunner::actionLabel(RunnerActions::Kind kind, bool pinned)
{
    switch (kind) {
    case RunnerActions::Kind::Copy:
        return i18n("Copy");
    case RunnerActions::Kind::Pin:
        return i18n("Pin");
    case RunnerActions::Kind::Unpin:
        return i18n("Unpin");
    case RunnerActions::Kind::Delete:
        return i18n("Delete");
    case RunnerActions::Kind::Paste:
        break;
    }
    Q_UNUSED(pinned)
    return i18n("Paste");
}

QString EgoboardRunner::subtextFor(const EntryRow &row)
{
    QStringList parts;
    const QString summary = row.summary();
    if (!summary.isEmpty())
        parts << summary;
    if (row.pinned)
        parts << i18n("pinned");
    parts << i18n("Egoboard #%1", row.id);
    return parts.join(QStringLiteral(" · "));
}

QString EgoboardRunner::categoryLabel(const QString &category)
{
    if (category == QLatin1String("images"))
        return i18n("Images");
    if (category == QLatin1String("files"))
        return i18n("Files");
    return i18n("Text");
}

void EgoboardRunner::match(KRunner::RunnerContext &context)
{
    const QString query = context.query();
    if (!query.startsWith(QStringLiteral("eb "), Qt::CaseInsensitive))
        return;
    const QString needle = query.mid(3).trimmed();
    // KRunner calls match() on a transient worker thread where timers and
    // D-Bus watchers cannot live safely; queue the lookup to this object's
    // thread. The context copy shares the live query, so matches added when
    // the reply arrives land on it — and are dropped once KRunner moves on.
    QMetaObject::invokeMethod(
        this, [this, needle, context] { startSearch(needle, context); },
        Qt::QueuedConnection);
}

void EgoboardRunner::startSearch(const QString &needle,
                                 const KRunner::RunnerContext &context)
{
    auto state = std::make_shared<QueryState>(context);
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, this, [state, timer] {
        state->abandoned = true; // stop waiting: no stale matches after this
        timer->deleteLater();
    });
    timer->start(kQueryTimeoutMs);
    callSearchDetailed(needle, state);
}

void EgoboardRunner::callSearchDetailed(const QString &needle,
                                        std::shared_ptr<QueryState> state)
{
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QString::fromLatin1(kService), QString::fromLatin1(kPath),
        QString::fromLatin1(kIface), QStringLiteral("SearchDetailed"));
    msg.setArguments({needle, kMaxMatches});
    auto *watcher =
        new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, watcher, needle, state](QDBusPendingCall *call) {
                watcher->deleteLater();
                if (state->abandoned)
                    return;
                const QDBusPendingReply<QStringList> reply = *call;
                if (reply.isError()) {
                    if (reply.error().type() == QDBusError::ServiceUnknown) {
                        addLaunchMatch(state->context);
                        return;
                    }
                    // An older running instance only knows Search(); fall
                    // back so the runner keeps working after an upgrade that
                    // has not restarted the application yet.
                    callSearchLegacy(needle, state);
                    return;
                }
                addRows(reply.value(), needle, state->context);
            });
}

void EgoboardRunner::callSearchLegacy(const QString &needle,
                                      std::shared_ptr<QueryState> state)
{
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QString::fromLatin1(kService), QString::fromLatin1(kPath),
        QString::fromLatin1(kIface), QStringLiteral("Search"));
    msg.setArguments({needle, kMaxMatches});
    auto *watcher =
        new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, watcher, needle, state](QDBusPendingCall *call) {
                watcher->deleteLater();
                if (state->abandoned)
                    return;
                const QDBusPendingReply<QStringList> reply = *call;
                if (reply.isError()) {
                    if (reply.error().type() == QDBusError::ServiceUnknown)
                        addLaunchMatch(state->context);
                    return;
                }
                QStringList rows;
                for (const QString &row : reply.value()) {
                    const int tab = row.indexOf(QLatin1Char('\t'));
                    if (tab < 0)
                        continue;
                    EntryRow entry; // id + preview only; the rest stays unknown
                    entry.id = row.left(tab).toLongLong();
                    entry.preview = row.mid(tab + 1).left(kServerPreviewChars);
                    if (entry.isValid())
                        rows.append(entry.encode());
                }
                addRows(rows, needle, state->context);
            });
}

void EgoboardRunner::addRows(const QStringList &rows, const QString &needle,
                             KRunner::RunnerContext &context)
{
    if (!context.isValid())
        return; // the query moved on while Egoboard was answering
    int shown = 0;
    for (const QString &row : rows) {
        const EntryRow entry = EntryRow::decode(row);
        if (!entry.isValid() || entry.preview.isEmpty())
            continue;
        ++shown;

        KRunner::QueryMatch m(this);
        m.setText(entry.preview);
        m.setMultiLine(true);
        m.setSubtext(subtextFor(entry));
        m.setIconName(iconForType(entry.type));
        m.setData(QString::number(entry.id));
        // Result categories by content type (text first — the common case),
        // so images and file copies group under their own headers.
        m.setMatchCategory(categoryLabel(entry.matchCategory()));
        m.setCategoryRelevance(entry.matchCategory() == QLatin1String("text")
                                   ? KRunner::QueryMatch::CategoryRelevance::High
                                   : KRunner::QueryMatch::CategoryRelevance::Moderate);
        // Pinned entries are what the user deliberately kept: rank them up.
        m.setRelevance(entry.pinned ? 0.95 : 0.9);
        // Pin and Unpin are one kind in the menu, chosen by the entry's state.
        const RunnerActions::Kind pinKind =
            entry.pinned ? RunnerActions::Kind::Unpin : RunnerActions::Kind::Pin;
        const QVector<RunnerActions::Kind> kinds = {RunnerActions::Kind::Paste,
                                                    RunnerActions::Kind::Copy, pinKind,
                                                    RunnerActions::Kind::Delete};
        QList<KRunner::Action> actions;
        actions.reserve(kinds.size());
        for (RunnerActions::Kind kind : kinds) {
            actions.append(KRunner::Action(RunnerActions::id(kind), actionIcon(kind),
                                           actionLabel(kind, entry.pinned)));
        }
        m.setActions(actions);
        context.addMatch(m);
    }
    if (shown == 0) {
        KRunner::QueryMatch m(this);
        m.setText(needle.isEmpty() ? i18n("No clipboard history yet")
                                   : i18n("No matches for \"%1\"", needle));
        m.setIconName(QStringLiteral("edit-paste"));
        m.setData(QString());
        context.addMatch(m);
    }
}

void EgoboardRunner::addLaunchMatch(KRunner::RunnerContext &context)
{
    if (!context.isValid())
        return;
    KRunner::QueryMatch m(this);
    m.setText(i18n("Start Egoboard"));
    m.setSubtext(i18n("Egoboard is not running"));
    m.setIconName(QStringLiteral("edit-paste"));
    m.setData(QStringLiteral("__launch__"));
    context.addMatch(m);
}

void EgoboardRunner::run(const KRunner::RunnerContext &context, const KRunner::QueryMatch &match)
{
    Q_UNUSED(context)
    const QString data = match.data().toString();
    if (data == QLatin1String("__launch__")) {
#ifdef EGOBOARD_HAVE_KSERVICE
        // The desktop entry knows where the app lives; AppImage installs are
        // not necessarily on PATH (and their Exec line carries the mount path).
        if (const KService::Ptr service =
                KService::serviceByDesktopName(QStringLiteral("org.egoboard.Egoboard"))) {
            auto *job = new KIO::ApplicationLauncherJob(service, this);
            job->start();
            return;
        }
#endif
        const QString executable = QStandardPaths::findExecutable(QStringLiteral("egoboard"));
        if (!executable.isEmpty()) {
            QProcess::startDetached(executable, {});
            return;
        }
        // No bare-name fallback: startDetached would re-resolve through PATH
        // (the same lookup that just failed), so a same-UID plant named
        // "egoboard" in a user-writable PATH directory would be launched.
        // With no service entry and no PATH hit there is nothing trusted to
        // start.
        return;
    }
    if (data.isEmpty())
        return;
    bool ok = false;
    const qint64 id = data.toLongLong(&ok);
    if (!ok)
        return;

    // The selected action (KRunner passes its id back); the plain Enter match
    // pastes, which is also the fallback for an id we do not know.
    const RunnerActions::Kind kind = RunnerActions::kindForId(match.selectedAction().id());
    const QString method = RunnerActions::dbusMethod(kind);
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QString::fromLatin1(kService), QString::fromLatin1(kPath),
        QString::fromLatin1(kControlIface), method);
    if (method == QLatin1String("Pin"))
        msg.setArguments({QVariant::fromValue(id), RunnerActions::pinnedFlag(kind)});
    else
        msg.setArguments({QVariant::fromValue(id)});
    // Fire-and-forget: activation must not block KRunner's thread either.
    // An older running instance only knows the legacy single interface (the
    // write methods on org.egoboard.Egoboard); retry there on UnknownMethod.
    auto *watcher = new QDBusPendingCallWatcher(
        QDBusConnection::sessionBus().asyncCall(msg), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [msg](QDBusPendingCallWatcher *w) {
                w->deleteLater();
                const QDBusPendingReply<> reply = *w;
                if (reply.isError()
                    && reply.error().type() == QDBusError::UnknownMethod) {
                    QDBusMessage legacy = QDBusMessage::createMethodCall(
                        QString::fromLatin1(kService), QString::fromLatin1(kPath),
                        QString::fromLatin1(kIface), msg.member());
                    legacy.setArguments(msg.arguments());
                    QDBusConnection::sessionBus().asyncCall(legacy);
                }
            });
}

#include "EgoboardRunner.moc"
