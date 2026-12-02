#include "SystemInfo.h"

#include <QFileInfo>

#include "ZipRead.h"

namespace {

bool isCartridgeExtension(const QString& ext)
{
    return ext == "bin" || ext == "tgc";
}

}

const std::vector<SystemDef>& allSystems()
{
    static const std::vector<SystemDef> systems = {
        {System::GameCom, "Game.com", {"bin", "tgc"}, InputGroup::GameCom},
    };
    return systems;
}

const std::vector<InputGroupDef>& allInputGroups()
{
    static const std::vector<InputGroupDef> groups = {
        {InputGroup::GameCom,
         "gamecom",
         {{PadButton::Up, "Up"},
          {PadButton::Down, "Down"},
          {PadButton::Left, "Left"},
          {PadButton::Right, "Right"},
          {PadButton::A, "A"},
          {PadButton::B, "B"},
          {PadButton::C, "C"},
          {PadButton::D, "D"},
          {PadButton::Menu, "Menu"},
          {PadButton::Sound, "Sound"},
          {PadButton::Pause, "Pause"},
          {PadButton::Power, "Power"},
          {PadButton::TurboA, "Turbo A"},
          {PadButton::TurboB, "Turbo B"},
          {PadButton::TurboC, "Turbo C"},
          {PadButton::TurboD, "Turbo D"}}},
    };
    return groups;
}

const InputGroupDef& inputGroupDef(InputGroup id)
{
    for (const InputGroupDef& def : allInputGroups())
        if (def.id == id)
            return def;
    return allInputGroups().front();
}

QString inputGroupTitle(InputGroup)
{
    return "Game.com";
}

const SystemDef& systemDef(System id)
{
    for (const SystemDef& def : allSystems())
        if (def.id == id)
            return def;
    return allSystems().front();
}

std::optional<System> systemForFile(const QString& path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    if (isCartridgeExtension(ext))
        return System::GameCom;
    if (ext != "zip")
        return std::nullopt;
    for (const ZipEntry& entry : zipEntries(path))
        if (isCartridgeExtension(QFileInfo(entry.name).suffix().toLower()))
            return System::GameCom;
    return std::nullopt;
}

QString romFileDialogFilter()
{
    return "Game.com cartridges (*.bin *.tgc *.zip);;All files (*)";
}
