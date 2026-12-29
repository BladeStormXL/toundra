#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <windows.h>

/**
 * The screens of the desktop, as the settings number them: 0 is the main one, the others follow in the order of the system.
 */
namespace Screens {
    struct Screen {
        /// The name the system asks for, "\\.\DISPLAY1".
        std::string device;
        /// The name of the model for the player, in UTF-8.
        std::string name;
        RECT area = {};
        /// Without the bar of the desktop.
        RECT workArea = {};
        /// 96 for a scale of 100 %.
        uint32_t dpi = 96;
        bool isMain = false;
    };

    /// Asks the system: not for every frame. Never empty: without an answer there is one screen, of the size the system gives.
    std::vector<Screen> List();
    /// Whether there is a screen of a number.
    bool Exists(uint32_t number);
    /// The screen of a number, the main one when there is none.
    Screen Find(uint32_t number);
    /// How often a second the screen a window is on is drawn, in whole numbers as the system says it; 0 when it does not.
    uint32_t RefreshRate(HWND window);
}
