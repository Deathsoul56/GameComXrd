#include "FilesPage.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

#include "AppPaths.h"

namespace {

constexpr int kBiosRow = 3;

}

FilesPage::FilesPage(const AppSettings& settings, QWidget* parent)
    : QWidget(parent)
{
    m_rows = {{{"Console memory (SRAM)", "saves", true, true},
               {"Save states", "states", true, true},
               {"Screenshots", "screenshots", true, true},
               {"BIOS", "bios", false, false}}};

    auto* group = new QGroupBox("Data Locations", this);
    auto* grid = new QGridLayout(group);
    grid->setColumnStretch(2, 1);
    int rowIndex = 0;
    for (Row& row : m_rows) {
        row.location = new QComboBox(group);
        row.location->setObjectName(QString("folderLocation%1").arg(rowIndex));
        row.location->addItem("Data Folder", static_cast<int>(FileLocation::DataFolder));
        if (row.allowRomFolder)
            row.location->addItem("Game Folder", static_cast<int>(FileLocation::RomFolder));
        row.location->addItem("Custom Folder", static_cast<int>(FileLocation::Custom));
        row.path = new QLineEdit(group);
        row.path->setObjectName(QString("folderPath%1").arg(rowIndex));
        row.path->setReadOnly(true);
        row.button = new QPushButton(group);
        row.button->setObjectName(QString("folderButton%1").arg(rowIndex));
        grid->addWidget(new QLabel(row.label, group), rowIndex, 0);
        grid->addWidget(row.location, rowIndex, 1);
        grid->addWidget(row.path, rowIndex, 2);
        grid->addWidget(row.button, rowIndex, 3);
        connect(row.location, &QComboBox::currentIndexChanged, this, [this, &row] { refreshRow(row); });
        connect(row.button, &QPushButton::clicked, this, [this, &row] { buttonClicked(row); });
        ++rowIndex;
    }

    m_biosStatus = new QLabel(group);
    m_biosStatus->setObjectName("biosStatus");
    auto* install = new QPushButton("Install boot.rom...", group);
    install->setToolTip("Copies a BIOS dump you own into the BIOS folder as boot.rom. The BIOS is not distributed with GameComXrd.");
    connect(install, &QPushButton::clicked, this, &FilesPage::installBios);
    grid->addWidget(new QLabel("BIOS status", group), rowIndex, 0);
    grid->addWidget(m_biosStatus, rowIndex, 1, 1, 2);
    grid->addWidget(install, rowIndex, 3);

    auto* library = new QGroupBox("Library Folders", this);
    m_libraryFolders = new QListWidget(library);
    m_libraryFolders->setObjectName("libraryFolders");
    m_libraryFolders->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_libraryFolders->setToolTip("The folders (and their subfolders) searched for games on the Library page. Games are only read, never changed.");
    auto* addFolder = new QPushButton("Add Folder...", library);
    auto* removeFolder = new QPushButton("Remove Selected", library);
    removeFolder->setObjectName("removeLibraryFolder");
    connect(addFolder, &QPushButton::clicked, this, &FilesPage::addLibraryFolder);
    connect(removeFolder, &QPushButton::clicked, this, [this] { qDeleteAll(m_libraryFolders->selectedItems()); });
    auto* libraryButtons = new QHBoxLayout;
    libraryButtons->addWidget(addFolder);
    libraryButtons->addWidget(removeFolder);
    libraryButtons->addStretch(1);
    auto* libraryLayout = new QVBoxLayout(library);
    libraryLayout->addWidget(m_libraryFolders);
    libraryLayout->addLayout(libraryButtons);

    auto* hint = new QLabel("Console memory, states and screenshots go in a \"Game.com\" folder inside the folder chosen. Data Folder is next to the "
                            "program (or GAMECOMXRD_DATA_DIR). Game Folder puts the files beside each game instead. Changes apply the next "
                            "time a game opens.",
                            this);
    hint->setWordWrap(true);
    hint->setEnabled(false);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(group);
    layout->addWidget(hint);
    layout->addWidget(library, 1);

    setValues(settings);
}

void FilesPage::setValues(const AppSettings& s)
{
    const FolderSetting* folders[] = {&s.sramFolder, &s.stateFolder, &s.screenshotFolder, &s.biosFolder};
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        Row& row = m_rows[i];
        row.custom = folders[i]->custom;
        const int index = row.location->findData(static_cast<int>(folders[i]->location));
        row.location->setCurrentIndex(std::max(0, index));
        refreshRow(row);
    }
    refreshBiosStatus();
    m_libraryFolders->clear();
    m_libraryFolders->addItems(s.libraryFolders);
}

void FilesPage::applyTo(AppSettings& s) const
{
    FolderSetting* folders[] = {&s.sramFolder, &s.stateFolder, &s.screenshotFolder, &s.biosFolder};
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        const Row& row = m_rows[i];
        folders[i]->location = static_cast<FileLocation>(row.location->currentData().toInt());
        folders[i]->custom = row.custom;
    }
    s.libraryFolders.clear();
    for (int i = 0; i < m_libraryFolders->count(); ++i)
        s.libraryFolders << m_libraryFolders->item(i)->text();
}

bool FilesPage::addLibraryFolderPath(const QString& folder)
{
    if (folder.isEmpty() || !m_libraryFolders->findItems(folder, Qt::MatchFixedString).isEmpty())
        return false;
    m_libraryFolders->addItem(folder);
    return true;
}

QString FilesPage::biosFolder() const
{
    const Row& row = m_rows[kBiosRow];
    if (static_cast<FileLocation>(row.location->currentData().toInt()) == FileLocation::Custom && !row.custom.isEmpty())
        return row.custom;
    return AppPaths::dataRoot() + "/bios";
}

void FilesPage::refreshBiosStatus()
{
    if (!m_biosStatus)
        return;
    const bool found = QFileInfo::exists(biosFolder() + "/boot.rom");
    m_biosStatus->setText(found ? "boot.rom found \u2713" : "boot.rom not found \u2717");
}

void FilesPage::installBios()
{
    const QString file = QFileDialog::getOpenFileName(this, "BIOS dump", QString(), "BIOS (*.rom *.bin);;All files (*)");
    if (file.isEmpty())
        return;
    const QString folder = biosFolder();
    const QString target = folder + "/boot.rom";
    if (QFileInfo::exists(target)
        && QMessageBox::question(this, "GameComXrd", "A boot.rom is already there. Replace it?") != QMessageBox::Yes)
        return;
    QDir().mkpath(folder);
    QFile::remove(target);
    if (!QFile::copy(file, target))
        QMessageBox::warning(this, "GameComXrd", "Cannot copy the file to " + QDir::toNativeSeparators(target));
    refreshBiosStatus();
}

void FilesPage::addLibraryFolder()
{
    addLibraryFolderPath(QFileDialog::getExistingDirectory(this, "Choose a game folder"));
}

void FilesPage::refreshRow(Row& row)
{
    const QString system = row.perSystem ? "/Game.com" : QString();
    switch (static_cast<FileLocation>(row.location->currentData().toInt())) {
    case FileLocation::DataFolder:
        row.path->setText(QDir::toNativeSeparators(AppPaths::dataRoot() + "/" + row.subfolder + system));
        row.button->setText("Open Folder...");
        break;
    case FileLocation::RomFolder:
        row.path->setText("Next to each game");
        row.button->setText("Open Folder...");
        break;
    case FileLocation::Custom:
        row.path->setText(row.custom.isEmpty() ? QString() : QDir::toNativeSeparators(row.custom + system));
        row.button->setText("Browse...");
        break;
    }
    row.button->setEnabled(static_cast<FileLocation>(row.location->currentData().toInt()) != FileLocation::RomFolder);
    refreshBiosStatus();
}

void FilesPage::buttonClicked(Row& row)
{
    if (static_cast<FileLocation>(row.location->currentData().toInt()) == FileLocation::Custom) {
        const QString folder = QFileDialog::getExistingDirectory(this, "Select a Folder", row.custom);
        if (!folder.isEmpty()) {
            row.custom = folder;
            refreshRow(row);
        }
        return;
    }
    const QString folder = AppPaths::dataRoot() + "/" + row.subfolder + (row.perSystem ? "/Game.com" : QString());
    QDir().mkpath(folder);
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}
