#pragma once

#include <QString>
#include <QWidget>
#include <array>

#include "AppSettings.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

// Options > Files: where saves, states, screenshots and the BIOS live, each one a choice of the data folder next to
// the program, the folder of the game, or a folder of the user's; and the folders searched by the library.
class FilesPage : public QWidget {
    Q_OBJECT
public:
    explicit FilesPage(const AppSettings& settings, QWidget* parent = nullptr);

    void setValues(const AppSettings& settings);
    void applyTo(AppSettings& settings) const;
    void restoreDefaults() { setValues(AppSettings()); }

    // Adds a folder to the library list unless it is already there; what the Add Folder button does after its dialog.
    bool addLibraryFolderPath(const QString& folder);

private:
    struct Row {
        Row() = default;
        Row(QString label_, QString subfolder_, bool perSystem_, bool allowRomFolder_)
            : label(std::move(label_)), subfolder(std::move(subfolder_)), perSystem(perSystem_), allowRomFolder(allowRomFolder_) {}
        QString label;
        QString subfolder; // under the data folder
        bool perSystem = false; // the files go in a "Game.com" folder inside the chosen one, as AppPaths does
        bool allowRomFolder = false;
        QComboBox* location = nullptr;
        QLineEdit* path = nullptr;
        QPushButton* button = nullptr;
        QString custom;
    };

    void addLibraryFolder();
    void installBios();
    QString biosFolder() const;
    void refreshBiosStatus();
    void refreshRow(Row& row);
    void buttonClicked(Row& row);

    std::array<Row, 4> m_rows;
    QListWidget* m_libraryFolders = nullptr;
    QLabel* m_biosStatus = nullptr;
};
