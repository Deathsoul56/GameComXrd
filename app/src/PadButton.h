#pragma once

#include <cstddef>

// Game.com buttons as the frontend sees them. The Turbo entries are not buttons of the console: each one holds the
// bindings that auto-fire the button it names.
enum class PadButton { Up, Down, Left, Right, A, B, C, D, Menu, Sound, Pause, Power, TurboA, TurboB, TurboC, TurboD };

constexpr std::size_t kPadButtonCount = 16;
constexpr std::size_t kConsoleButtonCount = 12; // the buttons before the Turbo entries

constexpr bool isTurbo(PadButton button) { return static_cast<std::size_t>(button) >= kConsoleButtonCount; }
// The button a Turbo entry auto-fires (TurboA is A, TurboB is B, ...).
constexpr PadButton turboTarget(PadButton turbo) { return static_cast<PadButton>(static_cast<int>(turbo) - 8); }
