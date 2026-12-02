#pragma once

#include <QAbstractTableModel>
#include <QPointer>
#include <QSortFilterProxyModel>
#include <QThread>
#include <QWidget>
#include <atomic>
#include <vector>

#include "Library.h"

class QLabel;
class QLineEdit;
class QStackedWidget;
class QTableView;
class QShowEvent;

// One row per game; the statistics are looked up by game id so that they follow a game around.
class LibraryModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { FileTitle, TitleColumn, Size, TimePlayed, LastPlayed, ColumnCount };
    enum Role { PathRole = Qt::UserRole + 1, SortRole };

    using QAbstractTableModel::QAbstractTableModel;

    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(m_entries.size()); }
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : ColumnCount; }
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

    void setEntries(std::vector<LibraryEntry> entries, const QMap<QString, LibraryStats>& stats);
    void setStats(const QMap<QString, LibraryStats>& stats);
    const LibraryEntry* entryAt(int row) const { return row >= 0 && row < int(m_entries.size()) ? &m_entries[std::size_t(row)] : nullptr; }

private:
    std::vector<LibraryEntry> m_entries;
    QMap<QString, LibraryStats> m_stats;
};

class LibraryProxy : public QSortFilterProxyModel {
    Q_OBJECT
public:
    explicit LibraryProxy(QObject* parent = nullptr);
    void setFilter(const QString& text);

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override;

private:
    QString m_text;
};

// The first thing shown while no game is open: the games found in the library folders, with search, sorting, play
// time and last played. The folders are scanned on a thread of their own; the games are only read.
class LibraryPage : public QWidget {
    Q_OBJECT
public:
    explicit LibraryPage(QWidget* parent = nullptr);
    ~LibraryPage() override;

    // Scans again when the list changed (or `force`).
    void setFolders(const QStringList& folders, bool force = false);
    // Adds the time of a play session to the game and saves it, whether or not the game is in the library.
    void recordSession(const QString& gameId, qint64 durationMs);
    // Scans the folders again (F5).
    void refresh() { setFolders(m_folders, true); }
    // Gives the keyboard to the list, so that typing searches it.
    void focusList();

signals:
    void gameActivated(const QString& path);
    void folderChosen(const QString& folder);
    void message(const QString& text);

private:
    void rescan();
    void scanFinished(const LibraryScan& scan, int generation);
    void stopScan();
    void showEmpty(bool empty);
    void updateFilter();
    void activate(const QModelIndex& proxyIndex);
    void showContextMenu(const QPoint& position);
    void chooseFolder();
    void saveData();
    void showEvent(QShowEvent* event) override;

    LibraryModel* m_model;
    LibraryProxy* m_proxy;
    QLabel* m_title;
    QLineEdit* m_search;
    QStackedWidget* m_stack;
    QLabel* m_emptyHint;
    QTableView* m_table;

    LibraryData m_data;
    QStringList m_folders;
    QString m_loadError; // reported with the first scan, when something can listen
    QPointer<QThread> m_thread; // deletes itself when it finishes, so a plain pointer would dangle
    std::atomic<bool> m_cancel{false};
    int m_generation = 0;
    bool m_scanning = false;
};
