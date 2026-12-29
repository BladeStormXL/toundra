// The scale of each screen came with Windows 10.
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <map>
#include <string>
#include <vector>
#include <windows.h>
#include <shellscalingapi.h>
#include "engine/graphics/device/Screens.h"

namespace {

std::string ToUtf8(const wchar_t* text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);

    if (size <= 1) {
        return {};
    }

    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), size, nullptr, nullptr);
    result.pop_back();
    return result;
}

/// The names the screens give of themselves, by the name the system asks for.
std::map<std::string, std::string> ModelNames() {
    std::map<std::string, std::string> names;
    UINT32 pathCount = 0;
    UINT32 modeCount = 0;

    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS) {
        return names;
    }

    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);

    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) != ERROR_SUCCESS) {
        return names;
    }

    paths.resize(pathCount);

    for (const DISPLAYCONFIG_PATH_INFO& path : paths) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source = {};
        source.header = { DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(source), path.sourceInfo.adapterId, path.sourceInfo.id };
        DISPLAYCONFIG_TARGET_DEVICE_NAME target = {};
        target.header = { DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(target), path.targetInfo.adapterId, path.targetInfo.id };

        if (DisplayConfigGetDeviceInfo(&source.header) == ERROR_SUCCESS && DisplayConfigGetDeviceInfo(&target.header) == ERROR_SUCCESS && target.monitorFriendlyDeviceName[0]) {
            // Two screens that show the same picture are one for the desktop: the first gives the name.
            names.try_emplace(ToUtf8(source.viewGdiDeviceName), ToUtf8(target.monitorFriendlyDeviceName));
        }
    }

    return names;
}

/// The screen that begins at a place of the desktop.
Screens::Screen ReadScreen(const POINT& corner, const wchar_t* device, bool isMain) {
    Screens::Screen screen;
    screen.device = ToUtf8(device);
    screen.isMain = isMain;
    MONITORINFO info = {};
    info.cbSize = sizeof(info);
    const HMONITOR monitor = MonitorFromPoint(corner, MONITOR_DEFAULTTOPRIMARY);

    if (GetMonitorInfoW(monitor, &info)) {
        screen.area = info.rcMonitor;
        screen.workArea = info.rcWork;
    }

    UINT dpiX = 0;
    UINT dpiY = 0;

    if (SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) && dpiX) {
        screen.dpi = dpiX;
    }

    DISPLAY_DEVICEW model = {};
    model.cb = sizeof(model);
    screen.name = EnumDisplayDevicesW(device, 0, &model, 0) && model.DeviceString[0] ? ToUtf8(model.DeviceString) : screen.device;
    return screen;
}

} // namespace

std::vector<Screens::Screen> Screens::List() {
    std::vector<Screen> screens;
    DISPLAY_DEVICEW device = {};
    device.cb = sizeof(device);

    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &device, 0); i++) {
        DEVMODEW mode = {};
        mode.dmSize = sizeof(mode);

        if ((device.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) && EnumDisplaySettingsW(device.DeviceName, ENUM_CURRENT_SETTINGS, &mode)) {
            screens.push_back(ReadScreen({ mode.dmPosition.x, mode.dmPosition.y }, device.DeviceName, (device.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) != 0));
        }
    }

    if (screens.empty()) {
        Screen screen;
        screen.area = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
        screen.workArea = screen.area;
        screen.isMain = true;
        return { screen };
    }

    // The system lists them in no promised order. "DISPLAY10" comes after "DISPLAY9".
    std::ranges::sort(screens, [](const Screen& a, const Screen& b) {
        if (a.isMain != b.isMain) {
            return a.isMain;
        }

        return a.device.size() != b.device.size() ? a.device.size() < b.device.size() : a.device < b.device;
    });

    const std::map<std::string, std::string> models = ModelNames();

    for (Screen& screen : screens) {
        if (const auto model = models.find(screen.device); model != models.end()) {
            screen.name = model->second;
        }
    }

    return screens;
}

bool Screens::Exists(uint32_t number) {
    return number < List().size();
}

Screens::Screen Screens::Find(uint32_t number) {
    const std::vector<Screen> screens = List();
    return screens[number < screens.size() ? number : 0];
}

uint32_t Screens::RefreshRate(HWND window) {
    MONITORINFOEXW monitor = {};
    monitor.cbSize = sizeof(monitor);
    DEVMODEW mode = {};
    mode.dmSize = sizeof(mode);
    const bool isKnown = GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor) && EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode);
    // 0 and 1 stand for the rate of the hardware, whatever that is.
    return isKnown && mode.dmDisplayFrequency > 1 ? mode.dmDisplayFrequency : 0;
}
