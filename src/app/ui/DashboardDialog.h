#pragma once

#include "DashboardStats.h"

#include <QDialog>
#include <QPair>
#include <QString>
#include <QVector>
#include <QWidget>

class IClipboardStorage;
class QLabel;
class QListWidget;
class QScrollArea;

// P2-A usage dashboard: read-only local aggregates over the existing history
// indexes. Aggregates only — entry text is never rendered; sensitive entries
// are counted with an explicit "content hidden" label, never previewed. All
// charts are custom QWidget/QPainter (no QtCharts dependency, no bundled
// assets): QPalette colors, tr() strings, keyboard-focusable with accessible
// names. Honors "Reduce motion" by construction (no animation in this dialog).
class DashboardBarChart : public QWidget {
    Q_OBJECT
public:
    explicit DashboardBarChart(QWidget *parent = nullptr);

    void setBars(const QVector<QPair<QString, int>> &bars, int todayIndex = -1);
    int barCount() const { return m_bars.size(); }
    int barValue(int index) const;
    QString barAccessibleName(int index) const;
    int focusedBar() const { return m_focusedBar; }
    void setFocusedBar(int index);
    // Read-backs for verification (and for tests to pin the painted state).
    int todayBar() const { return m_todayBar; }
    int hoveredBar() const { return m_hoveredBar; }
    QRect barRect(int index) const;

protected:
    void paintEvent(QPaintEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    friend class DashboardBarAccessible;
    friend class DashboardBarChartAccessible;
    int barIndexAt(const QPoint &pos) const;
    void announceFocus() const;

    QVector<QPair<QString, int>> m_bars;
    int m_focusedBar = -1;
    int m_todayBar = -1; // bar that is actually today (day chart only)
    int m_hoveredBar = -1;
};

// The dashboard content itself, shared by the standalone dialog below and the
// Settings ▸ Usage page: summary + day/type/size charts + top-apps list (or
// the empty state on an empty history), with its own Refresh control.
class DashboardPanel : public QWidget {
    Q_OBJECT
public:
    explicit DashboardPanel(IClipboardStorage *storage, QWidget *parent = nullptr);

    // Re-collects from storage and rebuilds (snapshot at construction plus
    // this on demand — storage may change while the host stays open).
    void refresh();

    const DashboardStats &stats() const { return m_stats; }
    // Test seams: the charts and the top-apps list behind their sections.
    DashboardBarChart *dayChart() const { return m_dayChart; }
    DashboardBarChart *typeChart() const { return m_typeChart; }
    DashboardBarChart *sizeChart() const { return m_sizeChart; }
    QListWidget *topAppsList() const { return m_topApps; }

    // Section titles (translated here so tests pin the user-facing language in
    // one place without depending on widget lookup).
    static QString activityTitle();
    static QString typeTitle();
    static QString topAppsTitle();
    static QString sizeTitle();
    static QString sizeBucketLabel(int index);
    static QString typeLabel(int contentType);

private:
    void rebuild();

    IClipboardStorage *m_storage = nullptr;
    DashboardStats m_stats;
    QLabel *m_summary = nullptr;
    QWidget *m_content = nullptr;
    QScrollArea *m_scroll = nullptr;
    QWidget *m_emptyState = nullptr;
    DashboardBarChart *m_dayChart = nullptr;
    DashboardBarChart *m_typeChart = nullptr;
    DashboardBarChart *m_sizeChart = nullptr;
    QListWidget *m_topApps = nullptr;
};

class DashboardDialog : public QDialog {
    Q_OBJECT
public:
    explicit DashboardDialog(IClipboardStorage *storage, QWidget *parent = nullptr);

    const DashboardStats &stats() const;
    // Test seams, forwarded to the shared panel.
    DashboardBarChart *dayChart() const;
    DashboardBarChart *typeChart() const;
    DashboardBarChart *sizeChart() const;
    QListWidget *topAppsList() const;

private:
    DashboardPanel *m_panel = nullptr;
};
