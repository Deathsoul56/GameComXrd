#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QtTest>
#include <zlib.h>

#include "AppPaths.h"
#include "Library.h"
#include "LibraryPage.h"

namespace {

void writeFile(const QString& path, const QByteArray& bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(path));
    file.write(bytes);
}

// A fake dump: `size` bytes of `fill` (so that different fills are different games), with the header of a cartridge.
// Unpadded dumps have "TigerDMGC" at 0x5, the ones padded with the BIOS area at 0x40005; the title is 0x11 after the
// start of the header.
QByteArray cartridge(const QByteArray& title, char fill, int size = 32 * 1024, bool padded = false)
{
    QByteArray image(size, fill);
    const int start = padded ? 0x40000 : 0;
    image.replace(start + 5, 9, "TigerDMGC");
    QByteArray field = title.leftJustified(9, ' ', true);
    image.replace(start + 0x11, 9, field);
    return image;
}

void put16(QByteArray& out, quint16 v) { out.append(char(v & 0xFF)).append(char(v >> 8)); }
void put32(QByteArray& out, quint32 v) { put16(out, quint16(v & 0xFFFF)); put16(out, quint16(v >> 16)); }

QByteArray deflated(const QByteArray& data)
{
    z_stream stream{};
    deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    QByteArray out(int(deflateBound(&stream, uLong(data.size()))), 0);
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.constData()));
    stream.avail_in = uInt(data.size());
    stream.next_out = reinterpret_cast<Bytef*>(out.data());
    stream.avail_out = uInt(out.size());
    deflate(&stream, Z_FINISH);
    out.truncate(int(stream.total_out));
    deflateEnd(&stream);
    return out;
}

struct ZipFile {
    QString name;
    QByteArray data;
    bool deflate = false;
};

QByteArray makeZip(const QList<ZipFile>& files)
{
    QByteArray out, central;
    for (const ZipFile& file : files) {
        const QByteArray stored = file.deflate ? deflated(file.data) : file.data;
        const quint32 crc = quint32(crc32(0, reinterpret_cast<const Bytef*>(file.data.constData()), uInt(file.data.size())));
        const QByteArray name = file.name.toUtf8();
        const quint16 method = file.deflate ? 8 : 0;
        const quint32 offset = quint32(out.size());
        out.append("PK\x03\x04", 4);
        put16(out, 20); put16(out, 0); put16(out, method); put16(out, 0); put16(out, 0x21);
        put32(out, crc); put32(out, quint32(stored.size())); put32(out, quint32(file.data.size()));
        put16(out, quint16(name.size())); put16(out, 0);
        out.append(name).append(stored);

        central.append("PK\x01\x02", 4);
        put16(central, 20); put16(central, 20); put16(central, 0); put16(central, method); put16(central, 0); put16(central, 0x21);
        put32(central, crc); put32(central, quint32(stored.size())); put32(central, quint32(file.data.size()));
        put16(central, quint16(name.size())); put16(central, 0); put16(central, 0); put16(central, 0); put16(central, 0);
        put32(central, 0); put32(central, offset);
        central.append(name);
    }
    const quint32 centralOffset = quint32(out.size());
    out.append(central);
    out.append("PK\x05\x06", 4);
    put16(out, 0); put16(out, 0); put16(out, quint16(files.size())); put16(out, quint16(files.size()));
    put32(out, quint32(central.size())); put32(out, centralOffset); put16(out, 0);
    return out;
}

QStringList names(const LibraryScan& scan)
{
    QStringList list;
    for (const LibraryEntry& entry : scan.entries)
        list << entry.name;
    return list;
}

QString nameAt(QTableView* table, int row, int column = LibraryModel::FileTitle)
{
    return table->model()->index(row, column).data().toString();
}

}

class LibraryTests : public QObject {
    Q_OBJECT

    QTemporaryDir* m_data = nullptr; // GAMECOMXRD_DATA_DIR of the test: where library.json goes

private slots:
    void init()
    {
        m_data = new QTemporaryDir;
        qputenv("GAMECOMXRD_DATA_DIR", m_data->path().toLocal8Bit());
    }

    void cleanup()
    {
        delete m_data;
        m_data = nullptr;
    }

    // ---- the header ----

    void titleOfAnUnpaddedDump()
    {
        QCOMPARE(cartridgeTitle(cartridge("Sonic", 'a')), QString("Sonic"));
        QCOMPARE(cartridgeTitle(cartridge("NINECHARS", 'a')), QString("NINECHARS"));
    }

    void titleOfADumpPaddedWithTheBios()
    {
        QCOMPARE(cartridgeTitle(cartridge("Lights Out", 'b', 2 * 1024 * 1024, true).left(kCartHeadBytes)), QString("Lights Ou"));
        QCOMPARE(cartridgeTitle(cartridge("Wheel", 'b', 2 * 1024 * 1024, true)), QString("Wheel"));
    }

    void titleSkipsTrailingSpacesAndNonPrintableBytes()
    {
        QByteArray image = cartridge("AB", 'c');
        image.replace(0x11 + 2, 7, QByteArray("\x00\x01\xFF\x80  \x7F", 7));
        QCOMPARE(cartridgeTitle(image), QString("AB"));
        image.replace(0x11, 9, QByteArray("\x01" "A B\x00" "C\x00\x00\x00", 9)); // inside the name they stay, as spaces
        QCOMPARE(cartridgeTitle(image), QString(" A B C"));
    }

    void noTitleWithoutTheSignature()
    {
        QByteArray image(32 * 1024, 'x');
        QVERIFY(cartridgeTitle(image).isEmpty());
        image.replace(5, 9, "TigerDMGX");
        QVERIFY(cartridgeTitle(image).isEmpty());
        QVERIFY(cartridgeTitle(QByteArray()).isEmpty());
        QVERIFY(cartridgeTitle(QByteArray("TigerDMGC")).isEmpty());
        // Signature at 0x5 but a file too short to hold the title.
        QByteArray tiny(0x10, 0);
        tiny.replace(5, 9, "TigerDMGC");
        QVERIFY(cartridgeTitle(tiny).isEmpty());
    }

    void thePaddedLayoutWinsOverTheUnpaddedOne()
    {
        QByteArray image = cartridge("padded", 'd', 0x50000, true);
        image.replace(5, 9, "TigerDMGC");
        image.replace(0x11, 9, "unpadded ");
        QCOMPARE(cartridgeTitle(image), QString("padded"));
    }

    // ---- scanning ----

    void findsGamesInSubfoldersAndIgnoresOtherFiles()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("Sonic.bin"), cartridge("SONIC", 's'));
        writeFile(dir.filePath("deep/er/Lights Out.tgc"), cartridge("LIGHTSOUT", 'l'));
        writeFile(dir.filePath("Wheel.bin"), cartridge("WHEEL", 'w', 2 * 1024 * 1024, true));
        writeFile(dir.filePath("readme.txt"), "no");
        writeFile(dir.filePath("cover.png"), "no");
        writeFile(dir.filePath("game.md"), "a Sega game is not one of ours");
        const LibraryScan scan = scanLibrary({dir.path()}, {});
        QCOMPARE(names(scan), QStringList({"Lights Out", "Sonic", "Wheel"}));
        QCOMPARE(scan.entries[0].title, QString("LIGHTSOUT"));
        QCOMPARE(scan.entries[1].title, QString("SONIC"));
        QCOMPARE(scan.entries[2].title, QString("WHEEL"));
        QCOMPARE(scan.entries[1].size, qint64(32 * 1024));
        QCOMPARE(scan.entries[2].size, qint64(2 * 1024 * 1024));
        QVERIFY(!scan.entries[1].id.isEmpty());
        QVERIFY(scan.missingFolders.isEmpty());
        QVERIFY(!scan.cancelled);
    }

    void aDumpWithoutHeaderIsStillListedWithoutTitle()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("Mystery.bin"), QByteArray(1000, 'm'));
        const LibraryScan scan = scanLibrary({dir.path()}, {});
        QCOMPARE(names(scan), QStringList({"Mystery"}));
        QVERIFY(scan.entries[0].title.isEmpty());
    }

    void gamesInsideZipsAreListed()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("Stored.zip"), makeZip({{"inside.bin", cartridge("STORED", 'a')}}));
        writeFile(dir.filePath("Deflated.zip"), makeZip({{"readme.txt", "hello"}, {"sub/game.tgc", cartridge("DEFLATED", 'b', 2 * 1024 * 1024, true), true}}));
        writeFile(dir.filePath("Notes.zip"), makeZip({{"notes.txt", "only text"}}));
        writeFile(dir.filePath("Broken.zip"), "this is not a zip");
        const LibraryScan scan = scanLibrary({dir.path()}, {});
        QCOMPARE(names(scan), QStringList({"Deflated", "Stored"}));
        QCOMPARE(scan.entries[0].title, QString("DEFLATED"));
        QCOMPARE(scan.entries[0].size, qint64(2 * 1024 * 1024)); // the dump, not the compressed file
        QCOMPARE(scan.entries[1].title, QString("STORED"));
        QCOMPARE(scan.entries[1].size, qint64(32 * 1024));
        // The zips that hold no game are remembered, so that they are not opened again.
        QCOMPARE(scan.files.size(), 4);
        QVERIFY(!scan.files.value(QFileInfo(dir.filePath("Notes.zip")).canonicalFilePath()).game);
        QVERIFY(!scan.files.value(QFileInfo(dir.filePath("Broken.zip")).canonicalFilePath()).game);
    }

    void aFileReachedTwiceCountsOnce()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("games/Sonic.bin"), cartridge("SONIC", 's'));
        const LibraryScan scan = scanLibrary({dir.path(), dir.filePath("games"), dir.filePath("games/../games"), dir.path()}, {});
        QCOMPARE(scan.entries.size(), size_t(1));
        QVERIFY(scan.entries[0].duplicates.isEmpty());
        QCOMPARE(scan.duplicateFiles, 0);
    }

    void sameContentIsOneEntryWithTheOtherPathsListed()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("a/Sonic.bin"), cartridge("SONIC", 's'));
        writeFile(dir.filePath("b/Sonic copy.bin"), cartridge("SONIC", 's'));
        writeFile(dir.filePath("b/Other.bin"), cartridge("OTHER", 'o'));
        const LibraryScan scan = scanLibrary({dir.path()}, {});
        QCOMPARE(scan.entries.size(), size_t(2));
        QCOMPARE(scan.duplicateFiles, 1);
        QCOMPARE(scan.entries[0].name, QString("Sonic"));
        QCOMPARE(scan.entries[0].duplicates.size(), 1);
        QVERIFY(scan.entries[0].duplicates[0].endsWith("Sonic copy.bin"));
        QCOMPARE(scan.entries[1].name, QString("Other"));
    }

    void duplicatesAreFoundAcrossFolders()
    {
        QTemporaryDir one, two;
        writeFile(one.filePath("Wheel.bin"), cartridge("WHEEL", 'w'));
        writeFile(two.filePath("Wheel.tgc"), cartridge("WHEEL", 'w'));
        const LibraryScan scan = scanLibrary({one.path(), two.path()}, {});
        QCOMPARE(scan.entries.size(), size_t(1));
        QCOMPARE(scan.duplicateFiles, 1);
        QCOMPARE(scan.entries[0].duplicates.size(), 1);
    }

    void gamesThatDifferOnlyInTheMiddleOfALargeDumpAreStillCounted()
    {
        // The fingerprint is the size plus the start and end of the file; the same start and end are the same game.
        QTemporaryDir dir;
        QByteArray a = cartridge("SAME", 'a', 3 * 1024 * 1024);
        QByteArray b = a;
        b[1536 * 1024] = 'z';
        writeFile(dir.filePath("a.bin"), a);
        writeFile(dir.filePath("b.bin"), b);
        QCOMPARE(scanLibrary({dir.path()}, {}).entries.size(), size_t(1));
    }

    void aMissingFolderIsReportedAndTheRestIsScanned()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("Sonic.bin"), cartridge("SONIC", 's'));
        writeFile(dir.filePath("file.txt"), "not a folder");
        const LibraryScan scan = scanLibrary({dir.filePath("gone"), dir.filePath("file.txt"), dir.path()}, {});
        QCOMPARE(scan.missingFolders.size(), 2);
        QCOMPARE(scan.entries.size(), size_t(1));
    }

    void noFoldersIsAnEmptyScan()
    {
        const LibraryScan scan = scanLibrary({}, {});
        QVERIFY(scan.entries.empty());
        QVERIFY(scan.files.isEmpty());
        QVERIFY(scan.missingFolders.isEmpty());
    }

    void theCacheIsUsedUntilTheFileChanges()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("Sonic.bin");
        writeFile(path, cartridge("FIRST", 'f'));
        LibraryScan first = scanLibrary({dir.path()}, {});
        QCOMPARE(first.entries.size(), size_t(1));

        // A poisoned id and title in the cache come back as they are while size and time match.
        QMap<QString, LibraryCachedFile> cache = first.files;
        cache.begin().value().id = "cached-id";
        cache.begin().value().title = "CACHED";
        const LibraryScan again = scanLibrary({dir.path()}, cache);
        QCOMPARE(again.entries[0].id, QString("cached-id"));
        QCOMPARE(again.entries[0].title, QString("CACHED"));

        writeFile(path, cartridge("SECOND", 'g', 40 * 1024));
        const LibraryScan changed = scanLibrary({dir.path()}, cache);
        QVERIFY(changed.entries[0].id != "cached-id");
        QVERIFY(changed.entries[0].id != first.entries[0].id);
        QCOMPARE(changed.entries[0].title, QString("SECOND"));
    }

    void removedGamesLeaveTheNextScan()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("Sonic.bin"), cartridge("SONIC", 's'));
        writeFile(dir.filePath("Wheel.bin"), cartridge("WHEEL", 'w'));
        const LibraryScan first = scanLibrary({dir.path()}, {});
        QVERIFY(QFile::remove(dir.filePath("Wheel.bin")));
        const LibraryScan second = scanLibrary({dir.path()}, first.files);
        QCOMPARE(names(second), QStringList({"Sonic"}));
        QCOMPARE(second.files.size(), 1);
    }

    void aCancelledScanSaysSo()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("Sonic.bin"), cartridge("SONIC", 's'));
        const std::atomic<bool> cancel{true};
        QVERIFY(scanLibrary({dir.path()}, {}, &cancel).cancelled);
    }

    void progressIsReported()
    {
        QTemporaryDir dir;
        for (int i = 0; i < 20; ++i)
            writeFile(dir.filePath(QString("g%1.bin").arg(i)), cartridge("G", char('a' + i)));
        int last = 0;
        scanLibrary({dir.path()}, {}, nullptr, [&](int examined) { last = examined; });
        QCOMPARE(last, 20);
    }

    void gamesAreNeverChanged()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("Sonic.bin");
        writeFile(path, cartridge("SONIC", 's'));
        const QDateTime before = QFileInfo(path).lastModified();
        scanLibrary({dir.path()}, {});
        QCOMPARE(QFileInfo(path).lastModified(), before);
        QCOMPARE(QFileInfo(path).size(), qint64(32 * 1024));
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files).size(), 1);
    }

    // ---- what is kept between runs ----

    void statisticsAndCacheSurviveARestart()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("config/library.json");
        LibraryData data;
        data.addSession("game-a", 90000, 1000);
        data.addSession("game-a", 30000, 5000);
        data.addSession("game-a", 1000, 2000); // an older session does not move the last played time back
        data.addSession("", 1000, 2000); // no id, no record
        data.addSession("game-b", -5, 2000);
        LibraryCachedFile cached;
        cached.path = "C:/x/Sonic.bin";
        cached.size = 5;
        cached.mtimeMs = 77;
        cached.id = "game-a";
        cached.game = true;
        cached.title = "SONIC";
        cached.contentSize = 1234;
        data.files[cached.path] = cached;
        LibraryCachedFile notGame;
        notGame.path = "C:/x/notes.zip";
        data.files[notGame.path] = notGame;
        QString error;
        QVERIFY2(data.save(file, &error), qPrintable(error));

        const LibraryData loaded = LibraryData::load(file, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(loaded.stats.size(), 1);
        QCOMPARE(loaded.stats["game-a"].playtimeMs, qint64(121000));
        QCOMPARE(loaded.stats["game-a"].lastPlayedMs, qint64(5000));
        QCOMPARE(loaded.files.size(), 2);
        const LibraryCachedFile back = loaded.files["C:/x/Sonic.bin"];
        QCOMPARE(back.id, QString("game-a"));
        QCOMPARE(back.title, QString("SONIC"));
        QCOMPARE(back.size, qint64(5));
        QCOMPARE(back.mtimeMs, qint64(77));
        QCOMPARE(back.contentSize, qint64(1234));
        QVERIFY(back.game);
        QVERIFY(!loaded.files["C:/x/notes.zip"].game);
    }

    void aCacheFromAnotherScanVersionIsDroppedButTheStatisticsStay()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("library.json");
        writeFile(file, "{\"version\":1,\"scan_version\":0,\"stats\":{\"g\":{\"playtime_ms\":5,\"last_played_ms\":6}},"
                        "\"files\":[{\"path\":\"C:/x.bin\",\"size\":1,\"id\":\"i\",\"game\":true}]}");
        QString error;
        const LibraryData loaded = LibraryData::load(file, &error);
        QVERIFY(error.isEmpty());
        QVERIFY(loaded.files.isEmpty());
        QCOMPARE(loaded.stats["g"].playtimeMs, qint64(5));
    }

    void anUnreadableFileIsKeptBeforeItIsReplaced()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("library.json");
        writeFile(file, "{ this is not json");
        QString error;
        LibraryData data = LibraryData::load(file, &error);
        QVERIFY(!error.isEmpty());
        QVERIFY(data.stats.isEmpty());
        data.addSession("g", 1, 1);
        QVERIFY(data.save(file, &error));
        QFile bad(file + ".bad");
        QVERIFY(bad.open(QIODevice::ReadOnly));
        QCOMPARE(bad.readAll(), QByteArray("{ this is not json"));
        QCOMPARE(LibraryData::load(file).stats.size(), 1);
    }

    void aFileOfTheWrongKindIsUnreadableToo()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("library.json");
        for (const QByteArray& content : {QByteArray("[1,2,3]"), QByteArray("{\"version\":99}"), QByteArray("{}"), QByteArray()}) {
            writeFile(file, content);
            QString error;
            const LibraryData data = LibraryData::load(file, &error);
            QVERIFY2(!error.isEmpty(), content.constData());
            QVERIFY(data.stats.isEmpty() && data.files.isEmpty());
        }
    }

    void aMissingFileIsAnEmptyLibraryWithoutError()
    {
        QTemporaryDir dir;
        QString error;
        const LibraryData data = LibraryData::load(dir.filePath("none.json"), &error);
        QVERIFY(error.isEmpty());
        QVERIFY(data.stats.isEmpty() && data.files.isEmpty());
    }

    void savingToAnImpossiblePlaceFailsWithAMessage()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("blocker"), "a file where a folder should be");
        LibraryData data;
        QString error;
        QVERIFY(!data.save(dir.filePath("blocker/library.json"), &error));
        QVERIFY(!error.isEmpty());
    }

    // ---- the page ----

    void theEmptyPageAsksForAFolder()
    {
        LibraryPage page;
        page.resize(900, 500);
        page.show();
        auto* stack = page.findChild<QStackedWidget*>();
        QVERIFY(stack);
        QCOMPARE(stack->currentIndex(), 0);
        QVERIFY(!page.findChild<QLineEdit*>("librarySearch")->isEnabled());
        QCOMPARE(page.findChild<QLabel*>("libraryTitle")->text(), QString("Welcome to GameComXrd"));
        QVERIFY(page.findChild<QLabel*>("libraryEmptyHint")->text().contains(".bin"));

        QSignalSpy message(&page, &LibraryPage::message);
        page.setFolders({});
        QCOMPARE(stack->currentIndex(), 0);
        QCOMPARE(message.size(), 0); // nothing to say about no folders

        QSignalSpy folder(&page, &LibraryPage::folderChosen);
        QVERIFY(page.findChild<QPushButton*>("libraryAddFolder"));
        QVERIFY(folder.isValid());
    }

    void thePageListsTheGamesOfItsFolders()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("b Wheel.bin"), cartridge("WHEEL", 'w', 64 * 1024));
        writeFile(dir.filePath("a Sonic.tgc"), cartridge("SONIC", 's', 32 * 1024));
        writeFile(dir.filePath("sub/c Lights.zip"), makeZip({{"l.bin", cartridge("LIGHTS", 'l', 128 * 1024), true}}));
        writeFile(dir.filePath("sub/dup of Sonic.bin"), cartridge("SONIC", 's', 32 * 1024));

        LibraryPage page;
        page.resize(1000, 500);
        QSignalSpy message(&page, &LibraryPage::message);
        page.setFolders({dir.path()});
        page.show();
        auto* table = page.findChild<QTableView*>("gameTable");
        auto* stack = page.findChild<QStackedWidget*>();
        QTRY_COMPARE(table->model()->rowCount(), 3);
        QCOMPARE(stack->currentWidget(), table);
        QVERIFY(page.findChild<QLineEdit*>("librarySearch")->isEnabled());
        QCOMPARE(page.findChild<QLabel*>("libraryTitle")->text(), QString("Library"));

        QCOMPARE(table->model()->columnCount(), int(LibraryModel::ColumnCount));
        QStringList headers;
        for (int i = 0; i < table->model()->columnCount(); ++i)
            headers << table->model()->headerData(i, Qt::Horizontal).toString();
        QCOMPARE(headers, QStringList({"File Title", "Title", "Size", "Time Played", "Last Played"}));

        // Sorted by file title at first.
        QCOMPARE(nameAt(table, 0), QString("a Sonic.tgc"));
        QCOMPARE(nameAt(table, 1), QString("b Wheel.bin"));
        QCOMPARE(nameAt(table, 2), QString("c Lights.zip"));
        QCOMPARE(nameAt(table, 0, LibraryModel::TitleColumn), QString("SONIC"));
        QCOMPARE(nameAt(table, 0, LibraryModel::Size), QString("32.0 KB"));
        QCOMPARE(nameAt(table, 2, LibraryModel::Size), QString("128.0 KB"));
        QCOMPARE(nameAt(table, 0, LibraryModel::TimePlayed), QString("Never"));
        QCOMPARE(nameAt(table, 0, LibraryModel::LastPlayed), QString("Never"));
        QVERIFY(table->model()->index(0, 0).data(Qt::ToolTipRole).toString().contains("Also found at"));

        QVERIFY(!message.isEmpty());
        QCOMPARE(message.last().at(0).toString(), QString("Library: 3 games (1 copies not listed)"));

        // The scan is cached in library.json.
        const LibraryData stored = LibraryData::load(AppPaths::libraryPath());
        QCOMPARE(stored.files.size(), 4);
    }

    void searchFiltersByNameAndTitle()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("Sonic.bin"), cartridge("HEDGEHOG", 's'));
        writeFile(dir.filePath("Wheel.bin"), cartridge("WHEEL", 'w'));
        writeFile(dir.filePath("Lights.bin"), cartridge("OUT", 'l'));
        LibraryPage page;
        page.resize(900, 500);
        page.setFolders({dir.path()});
        page.show();
        auto* table = page.findChild<QTableView*>("gameTable");
        auto* search = page.findChild<QLineEdit*>("librarySearch");
        QTRY_COMPARE(table->model()->rowCount(), 3);

        search->setText("whe");
        QCOMPARE(table->model()->rowCount(), 1);
        QCOMPARE(nameAt(table, 0), QString("Wheel.bin"));
        search->setText("  HEDGE ");
        QCOMPARE(table->model()->rowCount(), 1);
        QCOMPARE(nameAt(table, 0), QString("Sonic.bin"));
        search->setText("nothing");
        QCOMPARE(table->model()->rowCount(), 0);
        search->clear();
        QCOMPARE(table->model()->rowCount(), 3);
    }

    void sortingByEveryColumn()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("a.bin"), cartridge("ZZZ", 'a', 64 * 1024));
        writeFile(dir.filePath("b.bin"), cartridge("AAA", 'b', 32 * 1024));
        writeFile(dir.filePath("c.bin"), cartridge("MMM", 'c', 128 * 1024));
        LibraryPage page;
        page.resize(900, 500);
        page.setFolders({dir.path()});
        page.show();
        auto* table = page.findChild<QTableView*>("gameTable");
        QTRY_COMPARE(table->model()->rowCount(), 3);

        table->sortByColumn(LibraryModel::TitleColumn, Qt::AscendingOrder);
        QCOMPARE(nameAt(table, 0), QString("b.bin"));
        QCOMPARE(nameAt(table, 2), QString("a.bin"));
        table->sortByColumn(LibraryModel::Size, Qt::DescendingOrder);
        QCOMPARE(nameAt(table, 0), QString("c.bin"));
        QCOMPARE(nameAt(table, 2), QString("b.bin"));
        table->sortByColumn(LibraryModel::FileTitle, Qt::DescendingOrder);
        QCOMPARE(nameAt(table, 0), QString("c.bin"));

        // Play time and last played sort by the numbers, not by the words.
        page.recordSession(LibraryData::load(AppPaths::libraryPath()).files.value(QFileInfo(dir.filePath("a.bin")).canonicalFilePath()).id, 5 * 60 * 1000);
        page.recordSession(LibraryData::load(AppPaths::libraryPath()).files.value(QFileInfo(dir.filePath("b.bin")).canonicalFilePath()).id, 90 * 1000);
        page.recordSession(LibraryData::load(AppPaths::libraryPath()).files.value(QFileInfo(dir.filePath("c.bin")).canonicalFilePath()).id, 70 * 60 * 1000);
        table->sortByColumn(LibraryModel::TimePlayed, Qt::DescendingOrder);
        QCOMPARE(nameAt(table, 0), QString("c.bin"));
        QCOMPARE(nameAt(table, 1), QString("a.bin"));
        QCOMPARE(nameAt(table, 2), QString("b.bin"));
    }

    void playTimeAndLastPlayedAreKeptByGameId()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("Sonic.bin"), cartridge("SONIC", 's'));
        const QString path = QFileInfo(dir.filePath("Sonic.bin")).canonicalFilePath();
        QString id;
        {
            LibraryPage page;
            page.resize(900, 500);
            page.setFolders({dir.path()});
            page.show();
            auto* table = page.findChild<QTableView*>("gameTable");
            QTRY_COMPARE(table->model()->rowCount(), 1);
            id = LibraryData::load(AppPaths::libraryPath()).files.value(path).id;
            QVERIFY(!id.isEmpty());

            page.recordSession(id, 20 * 1000);
            QCOMPARE(nameAt(table, 0, LibraryModel::TimePlayed), QString("20 second(s)"));
            page.recordSession(id, 3 * 60 * 1000);
            QCOMPARE(nameAt(table, 0, LibraryModel::TimePlayed), QString("3 minute(s)"));
            page.recordSession(id, 2 * 3600 * 1000 + 5 * 60 * 1000);
            QCOMPARE(nameAt(table, 0, LibraryModel::TimePlayed), QString("2 hour(s) 8 minute(s)"));
            QCOMPARE(nameAt(table, 0, LibraryModel::LastPlayed), QDateTime::currentDateTime().toString("dd-MM-yyyy"));
            page.recordSession("a game that is not in the library", 1000);
            page.recordSession(id, -1); // nonsense is ignored
            QCOMPARE(nameAt(table, 0, LibraryModel::TimePlayed), QString("2 hour(s) 8 minute(s)"));
        }
        const LibraryData stored = LibraryData::load(AppPaths::libraryPath());
        QCOMPARE(stored.stats.value(id).playtimeMs, qint64(20000 + 180000 + 7500000));
        QVERIFY(stored.stats.value(id).lastPlayedMs > 0);
        QCOMPARE(stored.stats.value("a game that is not in the library").playtimeMs, qint64(1000));

        // A new run, with the game moved and renamed: the statistics follow the content.
        QVERIFY(QFile::rename(dir.filePath("Sonic.bin"), dir.filePath("Renamed.tgc")));
        LibraryPage again;
        again.resize(900, 500);
        again.setFolders({dir.path()});
        again.show();
        auto* table = again.findChild<QTableView*>("gameTable");
        QTRY_COMPARE(table->model()->rowCount(), 1);
        QCOMPARE(nameAt(table, 0), QString("Renamed.tgc"));
        QCOMPARE(nameAt(table, 0, LibraryModel::TimePlayed), QString("2 hour(s) 8 minute(s)"));
    }

    void aSecondScanUsesTheCache()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("Sonic.bin"), cartridge("SONIC", 's'));
        LibraryPage page;
        page.resize(900, 500);
        page.setFolders({dir.path()});
        page.show();
        auto* table = page.findChild<QTableView*>("gameTable");
        QTRY_COMPARE(table->model()->rowCount(), 1);

        // The file has a poisoned title in library.json; a rescan of the unchanged folder trusts it.
        LibraryData stored = LibraryData::load(AppPaths::libraryPath());
        QCOMPARE(stored.files.size(), 1);
        stored.files.begin().value().title = "FROM CACHE";
        QVERIFY(stored.save(AppPaths::libraryPath()));
        LibraryPage second;
        second.resize(900, 500);
        second.setFolders({dir.path()});
        second.show();
        auto* table2 = second.findChild<QTableView*>("gameTable");
        QTRY_COMPARE(table2->model()->rowCount(), 1);
        QCOMPARE(nameAt(table2, 0, LibraryModel::TitleColumn), QString("FROM CACHE"));
    }

    void refreshPicksUpNewFilesAndDropsRemovedOnes()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("Sonic.bin"), cartridge("SONIC", 's'));
        LibraryPage page;
        page.resize(900, 500);
        page.setFolders({dir.path()});
        page.show();
        auto* table = page.findChild<QTableView*>("gameTable");
        QTRY_COMPARE(table->model()->rowCount(), 1);

        writeFile(dir.filePath("Wheel.bin"), cartridge("WHEEL", 'w'));
        page.setFolders({dir.path()}); // same list: nothing happens
        QCOMPARE(table->model()->rowCount(), 1);
        page.refresh();
        QTRY_COMPARE(table->model()->rowCount(), 2);

        QVERIFY(QFile::remove(dir.filePath("Sonic.bin")));
        QVERIFY(QFile::remove(dir.filePath("Wheel.bin")));
        page.refresh();
        QTRY_COMPARE(page.findChild<QStackedWidget*>()->currentIndex(), 0);
        QCOMPARE(table->model()->rowCount(), 0);
        QCOMPARE(page.findChild<QLabel*>("libraryTitle")->text(), QString("Welcome to GameComXrd"));
    }

    void changingTheFolderListScansAgain()
    {
        QTemporaryDir one, two;
        writeFile(one.filePath("Sonic.bin"), cartridge("SONIC", 's'));
        writeFile(two.filePath("Wheel.bin"), cartridge("WHEEL", 'w'));
        LibraryPage page;
        page.resize(900, 500);
        page.setFolders({one.path()});
        page.show();
        auto* table = page.findChild<QTableView*>("gameTable");
        QTRY_COMPARE(table->model()->rowCount(), 1);
        page.setFolders({one.path(), two.path()});
        QTRY_COMPARE(table->model()->rowCount(), 2);
        page.setFolders({two.path()});
        QTRY_COMPARE(table->model()->rowCount(), 1);
        QCOMPARE(nameAt(table, 0), QString("Wheel.bin"));
    }

    void aMissingFolderIsReportedByThePage()
    {
        QTemporaryDir dir;
        LibraryPage page;
        QSignalSpy message(&page, &LibraryPage::message);
        page.setFolders({dir.filePath("not there")});
        QTRY_VERIFY(!message.isEmpty());
        QVERIFY(message.last().at(0).toString().startsWith("Library folder not found: "));
        QCOMPARE(page.findChild<QStackedWidget*>()->currentIndex(), 0);
        QVERIFY(page.findChild<QLabel*>("libraryEmptyHint")->text().contains("No games were found"));
    }

    void aCorruptLibraryFileIsReportedKeptAndRebuilt()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("Sonic.bin"), cartridge("SONIC", 's'));
        writeFile(AppPaths::libraryPath(), "{ garbage");
        LibraryPage page;
        page.resize(900, 500);
        QSignalSpy message(&page, &LibraryPage::message);
        page.setFolders({dir.path()});
        page.show();
        auto* table = page.findChild<QTableView*>("gameTable");
        QTRY_COMPARE(table->model()->rowCount(), 1);
        QVERIFY(!message.isEmpty());
        QVERIFY(message.first().at(0).toString().contains("could not be read"));
        QFile bad(AppPaths::libraryPath() + ".bad");
        QVERIFY(bad.open(QIODevice::ReadOnly));
        QCOMPARE(bad.readAll(), QByteArray("{ garbage"));
        QString error;
        const LibraryData rebuilt = LibraryData::load(AppPaths::libraryPath(), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(rebuilt.files.size(), 1);
    }

    void activatingAGameSendsItsPath()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("a Sonic.bin"), cartridge("SONIC", 's'));
        writeFile(dir.filePath("b Wheel.bin"), cartridge("WHEEL", 'w'));
        LibraryPage page;
        page.resize(900, 500);
        page.setFolders({dir.path()});
        page.show();
        auto* table = page.findChild<QTableView*>("gameTable");
        QTRY_COMPARE(table->model()->rowCount(), 2);
        QSignalSpy activated(&page, &LibraryPage::gameActivated);

        // Enter opens the current game...
        table->setFocus();
        table->setCurrentIndex(table->model()->index(1, 0));
        QTest::keyClick(table, Qt::Key_Return);
        QCOMPARE(activated.size(), 1);
        QVERIFY(activated.last().at(0).toString().endsWith("b Wheel.bin"));
        QCOMPARE(activated.last().at(0).toString(), QFileInfo(dir.filePath("b Wheel.bin")).canonicalFilePath());

        // ...and so does a double click, on any column of the row.
        const QModelIndex row0 = table->model()->index(0, LibraryModel::Size);
        QTest::mouseClick(table->viewport(), Qt::LeftButton, {}, table->visualRect(row0).center());
        QTest::mouseDClick(table->viewport(), Qt::LeftButton, {}, table->visualRect(row0).center());
        QTRY_COMPARE(activated.size(), 2);
        QVERIFY(activated.last().at(0).toString().endsWith("a Sonic.bin"));

        // Nothing is sent when no row is current.
        table->setCurrentIndex({});
        QTest::keyClick(table, Qt::Key_Return);
        QCOMPARE(activated.size(), 2);
    }

    void typingSelectsTheGameThatStartsWithTheLetters()
    {
        QTemporaryDir dir;
        for (const char* name : {"Alpha one.bin", "Alpha two.bin", "Beta.bin", "Gamma.bin"})
            writeFile(dir.filePath(name), cartridge(name, name[7]));
        LibraryPage page;
        page.resize(900, 500);
        page.setFolders({dir.path()});
        page.show();
        auto* table = page.findChild<QTableView*>("gameTable");
        QTRY_COMPARE(table->model()->rowCount(), 4);
        table->setFocus();

        QTest::keyClicks(table, "g");
        QCOMPARE(nameAt(table, table->currentIndex().row()), QString("Gamma.bin"));
        QTest::qWait(1100);
        QTest::keyClicks(table, "b");
        QCOMPARE(nameAt(table, table->currentIndex().row()), QString("Beta.bin"));
        QTest::qWait(1100); // a new word
        QTest::keyClicks(table, "alpha t");
        QCOMPARE(nameAt(table, table->currentIndex().row()), QString("Alpha two.bin"));
        QTest::qWait(1100);
        QTest::keyClicks(table, "z"); // nothing starts with it: the selection stays
        QCOMPARE(nameAt(table, table->currentIndex().row()), QString("Alpha two.bin"));
    }

    void focusListGivesTheKeyboardToTheTable()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("Sonic.bin"), cartridge("SONIC", 's'));
        LibraryPage page;
        page.resize(900, 500);
        page.setFolders({dir.path()});
        page.show();
        QVERIFY(QTest::qWaitForWindowActive(&page));
        auto* table = page.findChild<QTableView*>("gameTable");
        QTRY_COMPARE(table->model()->rowCount(), 1);
        page.findChild<QLineEdit*>("librarySearch")->setFocus();
        page.findChild<QLineEdit*>("librarySearch")->clearFocus();
        page.focusList();
        QTRY_VERIFY(table->hasFocus());
    }

    void destroyingThePageDuringAScanIsSafe()
    {
        QTemporaryDir dir;
        for (int i = 0; i < 40; ++i)
            writeFile(dir.filePath(QString("g%1.bin").arg(i)), cartridge("G", char('A' + i), 256 * 1024));
        for (int round = 0; round < 3; ++round) {
            LibraryPage page;
            page.setFolders({dir.path()});
            page.refresh();
        }
        QTest::qWait(100);
    }

    void theColumnsShareTheWidthOfTheWindow()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("Sonic.bin"), cartridge("SONIC", 's'));
        LibraryPage page;
        page.resize(1000, 400);
        page.setFolders({dir.path()});
        page.show();
        auto* table = page.findChild<QTableView*>("gameTable");
        QTRY_COMPARE(table->model()->rowCount(), 1);
        for (const int width : {1000, 700, 2000, 1000}) {
            page.resize(width, 400);
            QTest::qWait(50);
            int total = 0;
            for (int column = 0; column < LibraryModel::ColumnCount; ++column)
                total += table->columnWidth(column);
            QVERIFY2(total <= table->viewport()->width(), qPrintable(QString("%1 columns in %2 at window width %3").arg(total).arg(table->viewport()->width()).arg(width)));
            QCOMPARE(table->horizontalScrollBar()->maximum(), 0);
        }
    }

    void thePageRendersAndCanBeGrabbed()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("Sonic Jam.bin"), cartridge("SONIC JAM", 's', 512 * 1024));
        writeFile(dir.filePath("Lights Out.tgc"), cartridge("LIGHTS OUT", 'l', 2 * 1024 * 1024, true));
        writeFile(dir.filePath("Wheel of Fortune.zip"), makeZip({{"wheel.bin", cartridge("WHEEL", 'w', 256 * 1024), true}}));
        LibraryPage page;
        page.resize(1000, 400);
        page.setFolders({dir.path()});
        page.show();
        auto* table = page.findChild<QTableView*>("gameTable");
        QTRY_COMPARE(table->model()->rowCount(), 3);
        QImage picture = page.grab().toImage();
        QVERIFY(!picture.isNull());
        QCOMPARE(picture.size(), page.size());
        bool varied = false;
        for (int x = 0; x < picture.width() && !varied; x += 7)
            for (int y = 0; y < picture.height() && !varied; y += 5)
                varied = picture.pixel(x, y) != picture.pixel(0, 0);
        QVERIFY(varied);
        const QString save = qEnvironmentVariable("GAMECOMXRD_TEST_PNG");
        if (!save.isEmpty())
            QVERIFY(picture.save(save));

        LibraryPage empty;
        empty.resize(800, 400);
        empty.show();
        const QString saveEmpty = qEnvironmentVariable("GAMECOMXRD_TEST_PNG_EMPTY");
        if (!saveEmpty.isEmpty())
            QVERIFY(empty.grab().save(saveEmpty));
    }
};

QTEST_MAIN(LibraryTests)
#include "LibraryTests.moc"
