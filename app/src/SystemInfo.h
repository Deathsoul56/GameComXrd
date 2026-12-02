#pragma once

#include <QString>
#include <QStringList>
#include <optional>
#include <vector>

#include "PadButton.h"

// The Game.com is the only system. The type stays an enum so that folders, settings and the library keep one place to
// say "which console", and so a future second target needs no rewrite of the callers.
enum class System { GameCom };

enum class InputGroup { GameCom };

struct SystemDef {
    System id;
    QString folder;
    QStringList extensions;
    InputGroup inputGroup;
};

struct InputAction {
    PadButton button;
    QString label;
};

struct InputGroupDef {
    InputGroup id;
    QString key; // stable identifier used in the configuration file
    std::vector<InputAction> actions;
};

const std::vector<SystemDef>& allSystems();
const SystemDef& systemDef(System id);
// A cartridge dump by extension (.bin, .tgc, or a .zip holding one).
std::optional<System> systemForFile(const QString& path);
QString romFileDialogFilter();

const std::vector<InputGroupDef>& allInputGroups();
const InputGroupDef& inputGroupDef(InputGroup id);
QString inputGroupTitle(InputGroup id);
