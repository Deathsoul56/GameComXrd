#include "Library.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <algorithm>

#include "GameSaves.h"
#include "SystemInfo.h"
#include "ZipRead.h"

namespace {

constexpr int kFileVersion = 1;
// Bumped when the scan learns something new about a file, so that the cache from before is not trusted.
constexpr int kScanVersion = 1;

QStringList namePatterns()
{
    QStringList patterns = {"*.zip"};
    for (const SystemDef& def : allSystems())
        for (const QString& ext : def.extensions)
            patterns << "*." + ext;
    return patterns;
}

bool isCartridgeName(const QString& name)
{
    const QString ext = QFileInfo(name).suffix().toLower();
    return ext == "bin" || ext == "tgc";
}

bool hasSignatureAt(const QByteArray& data, qsizetype offset)
{
    return data.size() >= offset + 9 && data.mid(offset, 9) == "TigerDMGC";
}

// The start of the dump (the first cartridge of a zip) and how big the dump is; false when the file is not a game.
bool readDumpHead(const QString& path, QByteArray* head, qint64* dumpSize)
{
    if (QFileInfo(path).suffix().compare("zip", Qt::CaseInsensitive) == 0) {
        for (const ZipEntry& entry : zipEntries(path)) {
            if (!isCartridgeName(entry.name))
                continue;
            *head = zipReadHead(path, entry, kCartHeadBytes);
            *dumpSize = entry.size;
            return true;
        }
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    *head = file.read(kCartHeadBytes);
    *dumpSize = file.size();
    return true;
}

}

QString cartridgeTitle(const QByteArray& head)
{
    qsizetype start = 0;
    if (hasSignatureAt(head, 0x40005))
        start = 0x40000;
    else if (!hasSignatureAt(head, 0x5))
        return {};
    if (head.size() < start + 0x11 + 9)
        return {};
    QString title;
    for (int i = 0; i < 9; ++i) {
        const quint8 c = quint8(head[start + 0x11 + i]);
        title += c >= 32 && c < 127 ? QChar(c) : QChar(' ');
    }
    while (title.endsWith(' '))
        title.chop(1);
    return title;
}

LibraryData LibraryData::load(const QString& path, QString* error)
{
    LibraryData data;
    QFile file(path);
    if (!file.exists())
        return data;
    QJsonParseError parseError;
    const QJsonDocument document = file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll(), &parseError) : QJsonDocument();
    if (!document.isObject() || document.object().value("version").toInt() != kFileVersion) {
        data.m_unreadable = true;
        if (error)
            *error = QString("The library file %1 could not be read; a new one will be started.").arg(QDir::toNativeSeparators(path));
        return data;
    }
    const QJsonObject root = document.object();
    const QJsonObject stats = root.value("stats").toObject();
    for (auto it = stats.begin(); it != stats.end(); ++it) {
        const QJsonObject entry = it.value().toObject();
        data.stats[it.key()] = {qint64(entry.value("playtime_ms").toDouble()), qint64(entry.value("last_played_ms").toDouble())};
    }
    for (const QJsonValue value : root.value("scan_version").toInt() == kScanVersion ? root.value("files").toArray() : QJsonArray()) {
        const QJsonObject entry = value.toObject();
        LibraryCachedFile cached;
        cached.path = entry.value("path").toString();
        cached.size = qint64(entry.value("size").toDouble());
        cached.mtimeMs = qint64(entry.value("mtime_ms").toDouble());
        cached.id = entry.value("id").toString();
        cached.game = entry.value("game").toBool();
        cached.title = entry.value("title").toString();
        cached.contentSize = qint64(entry.value("content_size").toDouble());
        if (!cached.path.isEmpty())
            data.files[cached.path] = cached;
    }
    return data;
}

bool LibraryData::save(const QString& path, QString* error)
{
    if (m_unreadable) {
        QFile::remove(path + ".bad");
        QFile::copy(path, path + ".bad");
        m_unreadable = false;
    }
    QJsonObject statsJson;
    for (auto it = stats.begin(); it != stats.end(); ++it)
        statsJson[it.key()] = QJsonObject{{"playtime_ms", double(it->playtimeMs)}, {"last_played_ms", double(it->lastPlayedMs)}};
    QJsonArray filesJson;
    for (const LibraryCachedFile& cached : files)
        filesJson.append(QJsonObject{{"path", cached.path}, {"size", double(cached.size)}, {"mtime_ms", double(cached.mtimeMs)},
                                     {"id", cached.id}, {"game", cached.game}, {"title", cached.title},
                                     {"content_size", double(cached.contentSize)}});

    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = QString("Cannot write %1: %2").arg(QDir::toNativeSeparators(path), file.errorString());
        return false;
    }
    file.write(QJsonDocument(QJsonObject{{"version", kFileVersion}, {"scan_version", kScanVersion}, {"stats", statsJson}, {"files", filesJson}}).toJson(QJsonDocument::Compact));
    if (!file.commit()) {
        if (error)
            *error = QString("Cannot write %1: %2").arg(QDir::toNativeSeparators(path), file.errorString());
        return false;
    }
    return true;
}

void LibraryData::addSession(const QString& id, qint64 durationMs, qint64 playedAtMs)
{
    if (id.isEmpty() || durationMs < 0)
        return;
    LibraryStats& entry = stats[id];
    entry.playtimeMs += durationMs;
    entry.lastPlayedMs = std::max(entry.lastPlayedMs, playedAtMs);
}

LibraryScan scanLibrary(const QStringList& folders, const QMap<QString, LibraryCachedFile>& cache, const std::atomic<bool>* cancel,
                        const std::function<void(int)>& progress)
{
    LibraryScan scan;
    const auto stop = [&] { return cancel && cancel->load(std::memory_order_relaxed); };

    // Every candidate file once, by canonical path.
    QSet<QString> seenFolders;
    QMap<QString, QFileInfo> candidates;
    const QStringList patterns = namePatterns();
    for (const QString& folder : folders) {
        const QFileInfo info(folder);
        const QString canonicalFolder = info.canonicalFilePath();
        if (!info.isDir() || canonicalFolder.isEmpty()) {
            scan.missingFolders << folder;
            continue;
        }
        if (seenFolders.contains(canonicalFolder))
            continue;
        seenFolders.insert(canonicalFolder);
        QDirIterator it(canonicalFolder, patterns, QDir::Files | QDir::Readable, QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
        while (it.hasNext()) {
            if (stop()) {
                scan.cancelled = true;
                return scan;
            }
            it.next();
            const QString canonical = it.fileInfo().canonicalFilePath();
            if (!canonical.isEmpty() && !candidates.contains(canonical))
                candidates.insert(canonical, it.fileInfo());
        }
    }

    std::vector<LibraryEntry> found;
    int examined = 0;
    for (auto it = candidates.begin(); it != candidates.end(); ++it) {
        if (stop()) {
            scan.cancelled = true;
            return scan;
        }
        if (progress && ++examined % 16 == 0)
            progress(examined);

        const QFileInfo& info = it.value();
        LibraryCachedFile cached = cache.value(it.key());
        const qint64 mtimeMs = info.lastModified().toMSecsSinceEpoch();
        if (cached.path != it.key() || cached.size != info.size() || cached.mtimeMs != mtimeMs) {
            cached = LibraryCachedFile();
            cached.path = it.key();
            cached.size = info.size();
            cached.mtimeMs = mtimeMs;
            QByteArray head;
            qint64 dumpSize = 0;
            if (readDumpHead(it.key(), &head, &dumpSize)) {
                cached.id = GameSaves::fingerprint(it.key());
                if (!cached.id.isEmpty()) {
                    cached.game = true;
                    cached.title = cartridgeTitle(head);
                    cached.contentSize = dumpSize;
                }
            }
        }
        scan.files.insert(it.key(), cached);
        if (!cached.game)
            continue;
        LibraryEntry entry;
        entry.path = it.key();
        entry.id = cached.id;
        entry.name = info.completeBaseName();
        entry.title = cached.title;
        entry.size = cached.contentSize > 0 ? cached.contentSize : cached.size;
        entry.mtimeMs = cached.mtimeMs;
        found.push_back(std::move(entry));
    }
    if (progress)
        progress(examined);

    std::sort(found.begin(), found.end(), [](const LibraryEntry& a, const LibraryEntry& b) { return a.path.compare(b.path, Qt::CaseInsensitive) < 0; });
    QMap<QString, std::size_t> firstById;
    for (const LibraryEntry& entry : found) {
        const auto same = firstById.constFind(entry.id);
        if (same == firstById.constEnd()) {
            firstById.insert(entry.id, scan.entries.size());
            scan.entries.push_back(entry);
        } else {
            scan.entries[*same].duplicates << entry.path;
            ++scan.duplicateFiles;
        }
    }
    return scan;
}
