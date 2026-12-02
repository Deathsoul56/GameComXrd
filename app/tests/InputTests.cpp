#include <QJsonArray>
#include <QtTest>
#include <SDL3/SDL.h>

#include "InputBinding.h"
#include "InputConfig.h"
#include "InputManager.h"
#include "Shortcuts.h"
#include "SystemInfo.h"

namespace {

// Detaches the virtual device even when a check fails halfway through a test.
class VirtualJoystick {
public:
    VirtualJoystick(int axes, int buttons, int hats)
    {
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_UNKNOWN;
        desc.naxes = static_cast<Uint16>(axes);
        desc.nbuttons = static_cast<Uint16>(buttons);
        desc.nhats = static_cast<Uint16>(hats);
        desc.name = "GameComXrd test device";
        m_id = SDL_AttachVirtualJoystick(&desc);
        if (m_id)
            m_handle = SDL_OpenJoystick(m_id);
    }
    ~VirtualJoystick()
    {
        if (m_handle)
            SDL_CloseJoystick(m_handle);
        if (m_id)
            SDL_DetachVirtualJoystick(m_id);
    }
    VirtualJoystick(const VirtualJoystick&) = delete;
    VirtualJoystick& operator=(const VirtualJoystick&) = delete;
    explicit operator bool() const { return m_handle != nullptr; }
    operator SDL_Joystick*() const { return m_handle; }

private:
    SDL_JoystickID m_id = 0;
    SDL_Joystick* m_handle = nullptr;
};

std::size_t idx(PadButton button) { return static_cast<std::size_t>(button); }

}

class InputTests : public QObject {
    Q_OBJECT

private slots:
    // Physical controllers would make the device counts depend on the machine.
    void initTestCase()
    {
        for (const char* hint : {"SDL_XINPUT_ENABLED", "SDL_JOYSTICK_RAWINPUT", "SDL_JOYSTICK_HIDAPI", "SDL_JOYSTICK_WGI", "SDL_JOYSTICK_DIRECTINPUT"})
            SDL_SetHint(hint, "0");
    }

    void theConsoleHasTwelveButtonsAndFourTurboRows()
    {
        QCOMPARE(inputGroupDef(InputGroup::GameCom).actions.size(), size_t(16));
        QCOMPARE(kConsoleButtonCount, size_t(12));
        QVERIFY(isTurbo(PadButton::TurboA));
        QVERIFY(!isTurbo(PadButton::Power));
        QCOMPARE(turboTarget(PadButton::TurboA), PadButton::A);
        QCOMPARE(turboTarget(PadButton::TurboD), PadButton::D);
        QCOMPARE(InputConfig::kPlayers, 1);
        QCOMPARE(systemDef(System::GameCom).inputGroup, InputGroup::GameCom);
    }

    void defaultsBindTheKeyboardOnlyAndEveryConsoleButton()
    {
        const InputConfig config = InputConfig::defaults();
        for (std::size_t i = 0; i < kConsoleButtonCount; ++i) {
            const auto& row = config.bindings(InputGroup::GameCom, 0, static_cast<PadButton>(i));
            QVERIFY2(row[0].isNone(), "slot 0 is left for a gamepad");
            QCOMPARE(row[1].type, InputBinding::Type::Key);
        }
        QCOMPARE(config.bindings(InputGroup::GameCom, 0, PadButton::A)[1], InputBinding::key(Qt::Key_Z, 'Z'));
        QVERIFY(config.bindings(InputGroup::GameCom, 0, PadButton::TurboA)[1].isNone());
    }

    void defaultKeysAreUnique()
    {
        const InputConfig config = InputConfig::defaults();
        QSet<int> keys;
        for (const InputAction& action : inputGroupDef(InputGroup::GameCom).actions) {
            const InputBinding& binding = config.bindings(InputGroup::GameCom, 0, action.button)[1];
            if (binding.isNone())
                continue;
            QVERIFY2(!keys.contains(binding.code), qPrintable(action.label));
            keys.insert(binding.code);
        }
    }

    void assigningAKeyTakesItFromTheOldOwner()
    {
        InputConfig config = InputConfig::defaults();
        const auto displaced = config.assign(InputGroup::GameCom, 0, PadButton::B, 2, InputBinding::key(Qt::Key_Z, 'Z'));
        QVERIFY(displaced.has_value());
        QCOMPARE(displaced->button, PadButton::A);
        QVERIFY(config.bindings(InputGroup::GameCom, 0, PadButton::A)[1].isNone());
        QCOMPARE(config.bindings(InputGroup::GameCom, 0, PadButton::B)[2], InputBinding::key(Qt::Key_Z, 'Z'));
        // Rebinding the same input to the same action is not a conflict.
        QVERIFY(!config.assign(InputGroup::GameCom, 0, PadButton::B, 2, InputBinding::key(Qt::Key_Z, 'Z')).has_value());
    }

    void clearingAndResetting()
    {
        InputConfig config = InputConfig::defaults();
        config.clearSlot(InputGroup::GameCom, 0, PadButton::A, 1);
        QVERIFY(config.bindings(InputGroup::GameCom, 0, PadButton::A)[1].isNone());
        config.resetGroup(InputGroup::GameCom);
        QVERIFY(config == InputConfig::defaults());
        config.clearPlayer(InputGroup::GameCom, 0);
        for (const InputAction& action : inputGroupDef(InputGroup::GameCom).actions)
            for (const InputBinding& binding : config.bindings(InputGroup::GameCom, 0, action.button))
                QVERIFY(binding.isNone());
    }

    void theConfigurationSurvivesJson()
    {
        InputConfig config = InputConfig::defaults();
        config.assign(InputGroup::GameCom, 0, PadButton::Menu, 0, InputBinding::joyButton(7));
        config.assign(InputGroup::GameCom, 0, PadButton::Sound, 3, InputBinding::joyHat(0, InputBinding::kHatUp));
        config.assign(InputGroup::GameCom, 0, PadButton::D, 0, InputBinding::joyAxis(2, -1));
        config.setDevice(0, "Some Pad");
        QString error;
        const InputConfig back = InputConfig::fromJson(config.toJson(), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(back == config);

        QJsonObject wrong = config.toJson();
        wrong["version"] = 42;
        QVERIFY(InputConfig::fromJson(wrong, &error) == InputConfig::defaults());
        QVERIFY(!error.isEmpty());
    }

    void shortcutDefaultsAreConsistent()
    {
        const ShortcutMap map = ShortcutMap::defaults();
        QCOMPARE(static_cast<int>(allShortcuts().size()), kShortcutCount);
        for (std::size_t i = 0; i < allShortcuts().size(); ++i)
            QCOMPARE(static_cast<std::size_t>(allShortcuts()[i].id), i); // the table is indexed by the enum
        QCOMPARE(map.matchKey(Qt::Key_P, 0), std::vector<ShortcutAction>{ShortcutAction::PauseContinue});
        QCOMPARE(map.matchKey(Qt::Key_R, Qt::ControlModifier), std::vector<ShortcutAction>{ShortcutAction::Reset});
        QVERIFY(map.matchKey(Qt::Key_R, 0).empty()); // modifiers match exactly
        QVERIFY(shortcutDef(ShortcutAction::FastForward).hold);
        QCOMPARE(quickSaveAction(3), static_cast<ShortcutAction>(static_cast<int>(ShortcutAction::QuickSave0) + 3));
    }

    void noShortcutClashesWithAGameKey()
    {
        const ShortcutMap map = ShortcutMap::defaults();
        const InputConfig config = InputConfig::defaults();
        for (const InputAction& action : inputGroupDef(InputGroup::GameCom).actions) {
            const InputBinding& binding = config.bindings(InputGroup::GameCom, 0, action.button)[1];
            if (binding.isNone())
                continue;
            QVERIFY2(map.matchKey(binding.code, 0).empty(), qPrintable(action.label));
        }
    }

    void shortcutsSurviveJsonAndKeepDefaultsForMissingActions()
    {
        ShortcutMap map = ShortcutMap::defaults();
        map.clearAction(ShortcutAction::Quit);
        map.set(ShortcutAction::Screenshot, 1, InputBinding::joyButton(9));
        const ShortcutMap back = ShortcutMap::fromJson(map.toJson());
        QVERIFY(back == map);
        QVERIFY(ShortcutMap::fromJson({}) == ShortcutMap::defaults());
        QCOMPARE(map.usesOf(InputBinding::key(Qt::Key_P, 0, 0)), 1);
    }

    void aVirtualGamepadDrivesThePad()
    {
        InputManager manager;
        VirtualJoystick device(2, 8, 1);
        QVERIFY2(device, SDL_GetError());
        QCOMPARE(manager.controllerNames().size(), 1);

        InputConfig config = InputConfig::defaults();
        config.assign(InputGroup::GameCom, 0, PadButton::A, 0, InputBinding::joyButton(2));
        config.assign(InputGroup::GameCom, 0, PadButton::Up, 0, InputBinding::joyHat(0, InputBinding::kHatUp));
        config.assign(InputGroup::GameCom, 0, PadButton::Right, 0, InputBinding::joyAxis(1, +1));
        manager.setConfig(config);

        auto state = manager.poll(InputGroup::GameCom, true)[0];
        QVERIFY(!state[idx(PadButton::A)]);

        SDL_SetJoystickVirtualButton(device, 2, true);
        SDL_SetJoystickVirtualHat(device, 0, SDL_HAT_UP);
        SDL_SetJoystickVirtualAxis(device, 1, 30000);
        state = manager.poll(InputGroup::GameCom, true)[0];
        QVERIFY(state[idx(PadButton::A)]);
        QVERIFY(state[idx(PadButton::Up)]);
        QVERIFY(state[idx(PadButton::Right)]);
        QVERIFY(!state[idx(PadButton::B)]);

        // An inactive window ignores the pad unless background gamepads are allowed.
        state = manager.poll(InputGroup::GameCom, false)[0];
        QVERIFY(!state[idx(PadButton::A)]);
        state = manager.poll(InputGroup::GameCom, false, true)[0];
        QVERIFY(state[idx(PadButton::A)]);

        SDL_SetJoystickVirtualButton(device, 2, false);
        SDL_SetJoystickVirtualHat(device, 0, SDL_HAT_CENTERED);
        SDL_SetJoystickVirtualAxis(device, 1, 0);
        state = manager.poll(InputGroup::GameCom, true)[0];
        QVERIFY(!state[idx(PadButton::A)] && !state[idx(PadButton::Up)] && !state[idx(PadButton::Right)]);
    }

    void turboRowsHoldTheirOwnBindings()
    {
        InputManager manager;
        VirtualJoystick device(1, 4, 0);
        QVERIFY2(device, SDL_GetError());
        InputConfig config = InputConfig::defaults();
        config.assign(InputGroup::GameCom, 0, PadButton::TurboB, 0, InputBinding::joyButton(1));
        manager.setConfig(config);
        SDL_SetJoystickVirtualButton(device, 1, true);
        const auto state = manager.poll(InputGroup::GameCom, true)[0];
        QVERIFY(state[idx(PadButton::TurboB)]);
        QVERIFY(!state[idx(PadButton::B)]); // the frontend, not the manager, turns turbo into presses
        SDL_SetJoystickVirtualButton(device, 1, false);
    }

    void keysWithoutAWindowsCodeComeFromQtEvents()
    {
        // Keys with a Windows virtual key are polled from the system; others (and other platforms) use Qt's events.
        InputManager manager;
        InputConfig config = InputConfig::defaults();
        config.assign(InputGroup::GameCom, 0, PadButton::B, 0, InputBinding::key(Qt::Key_F7, 0));
        manager.setConfig(config);
        QVERIFY(!manager.poll(InputGroup::GameCom, true)[0][idx(PadButton::B)]);
        manager.setKeyDown(Qt::Key_F7, true);
        QVERIFY(manager.poll(InputGroup::GameCom, true)[0][idx(PadButton::B)]);
        QVERIFY(!manager.poll(InputGroup::GameCom, false)[0][idx(PadButton::B)]); // typing elsewhere never reaches the game
        manager.clearKeys();
        QVERIFY(!manager.poll(InputGroup::GameCom, true)[0][idx(PadButton::B)]);
    }};

QTEST_APPLESS_MAIN(InputTests)
#include "InputTests.moc"
