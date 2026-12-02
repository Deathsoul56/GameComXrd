#pragma once

#include <QByteArray>
#include <QMap>
#include <QString>
#include <QStringList>
#include <atomic>
#include <functional>
#include <vector>

// The 9-character name in a cartridge header, from the first bytes of a dump (at least kCartHeadBytes of them when the
// file has that many). Empty when the dump has no "TigerDMGC" header. Dumps come padded with the 256 KB the BIOS owns
// (header at 0x40005) or not (header at 0x5).
constexpr int kCartHeadBytes = 0x40000 + 0x11 + 9;
QString cartridgeTitle(const QByteArray& head);

// A game found in the library folders. The game files are only read, never changed or moved.
struct LibraryEntry {
    QString path;
    QString id; // GameSaves::fingerprint(): the same game keeps it when the file is moved or renamed
    QString name; // the file name without extension
    QString title; // the name inside the game (its header), when it has one
    qint64 size = 0; // of the game; for a zip, of the dump inside
    qint64 mtimeMs = 0;
    QStringList duplicates; // other files with the same content; they are not listed separately
};

// What is remembered about a file between scans, so that a rescan does not open every game again. `game` is false
// for a file that turned out not to be one (for instance a zip with something else inside).
struct LibraryCachedFile {
    QString path;
    qint64 size = 0;
    qint64 mtimeMs = 0;
    QString id;
    bool game = false;
    QString title;
    qint64 contentSize = 0; // the dump inside a zip, when that is what the game takes
};

struct LibraryStats {
    qint64 playtimeMs = 0;
    qint64 lastPlayedMs = 0; // 0 = never
};

// The part of the library that has to survive restarts: the play statistics, kept by game id so that they outlive a
// game being moved, removed from a folder for a while or found in two places, and the scan cache.
class LibraryData {
public:
    QMap<QString, LibraryStats> stats;
    QMap<QString, LibraryCachedFile> files; // by canonical path

    // A missing file is an empty library. An unreadable one is too, with `error` set; it is then kept as
    // `<file>.bad` the first time something is saved over it.
    static LibraryData load(const QString& path, QString* error = nullptr);
    bool save(const QString& path, QString* error = nullptr);

    void addSession(const QString& id, qint64 durationMs, qint64 playedAtMs);

private:
    bool m_unreadable = false;
};

struct LibraryScan {
    std::vector<LibraryEntry> entries; // sorted by path
    QMap<QString, LibraryCachedFile> files;
    QStringList missingFolders; // configured folders that do not exist (or are not folders)
    int duplicateFiles = 0;
    bool cancelled = false;
};

// Looks through the folders and their subfolders for games. A file reached twice (nested or repeated folders,
// links) counts once, and files with the same content are listed once with the others in `duplicates`.
// `progress` receives how many files were examined so far.
LibraryScan scanLibrary(const QStringList& folders, const QMap<QString, LibraryCachedFile>& cache,
                        const std::atomic<bool>* cancel = nullptr, const std::function<void(int)>& progress = {});
