#pragma once
#include <functional>
#include <string>

// Host debug side panel drawn next to the game picture (F1 toggles; REO_DEBUG_PANEL=0
// disables it). The provider appends game-specific lines (each ending in a newline);
// it runs on the presentation thread once per host frame.
void ps2SetDebugPanelProvider(std::function<void(std::string &)> provider);
