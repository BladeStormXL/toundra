#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include "game/app/console/ConsoleDevice.h"
#include "game/app/console/ConsoleDetect.h"
#include "game/app/console/HardwareChoice.h"
#include "engine/base/CmdLine.h"
#include "engine/console/ConsoleCommand.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/GraphicsQuality.h"
#include "engine/console/IConsole.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/Screens.h"
#include "engine/graphics/device/gpu-resources/Types.h"
#include "engine/graphics/device/CGxFormat.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/device/vulkan/Notice.h"
#include "engine/graphics/device/vulkan/ShaderSetup.h"
#include "engine/platform/Gui.h"
#include "engine/platform/Input.h"
#include "engine/platform/StartWindow.h"
#include "engine/platform/System.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/storm/storm.h"
#include "game/app/Client.h"
#include "game/app/ClientStorage.h"
#include "game/app/Hardware.h"
#include "game/data/Tables.h"
#include "game/data/records/Startup_StringsRec.h"
#include "game/data/records/VideoHardwareRec.h"
#include "game/ui/framework/GameUI.h"

static int32_t s_consoleGxOverrideSet[GxOverrides_Last];

DefaultSettings s_defaults;

Hardware s_hardware;

static uint32_t s_consoleGxOverrideVal[GxOverrides_Last];

char s_windowTitle[256];

static CGxDevice* s_device;

static bool s_hardwareDetected;

static bool s_hwChanged;

static bool s_hwDetect;

static bool s_isFirstStart;

static int32_t s_defaultsApplied;

static int32_t s_consoleAccessEnabled;

static CVar* s_cvGxAdapter;

static void RegisterScreenAndCard();

CGxFormat s_requestedFormat;

static TSGrowableArray<void (*)(OPTION_PAGE)> s_defaultCallbacks;

CGxFormat s_desktopFormat(true, { 800, 600 }, CGxFormat::Fmt_ArgbX888, CGxFormat::Fmt_Ds24X, 60, 1, false, true, true, 0);

CGxFormat s_fallbackFormat(false, { 640, 480 }, CGxFormat::Fmt_Rgb565, CGxFormat::Fmt_Ds160, 60, 1, false, true, true, 0);

CGxFormat s_lastGoodFormat;

static const uint32_t s_formatToBpp[] = { 16, 32, 32, 32 };

int32_t ConsoleDeviceExists() {
    return s_device != nullptr;
}

BOOL IsConsoleEnabled() {
    return s_consoleAccessEnabled;
}

void ConsoleGxOverride(const char* list) {
    while (*list) {
        char key[256];
        char value[256];
        SStrTokenize(&list, key, sizeof(key), " ,", nullptr);
        SStrTokenize(&list, value, sizeof(value), " ;", nullptr);

        if (!key[0] || !value[0]) {
            continue;
        }

        uint32_t override = atol(key);
        uint32_t overrideValue = atol(value);

        if (override >= GxOverrides_Last) {
            continue;
        }

        if (override == GxOverride_PixelShader) {
            switch (overrideValue) {
                case CONSOLE_PIXEL_SHADER_PROFILE::CONSOLE_PROFILE_PS_1_1:
                case CONSOLE_PIXEL_SHADER_PROFILE::CONSOLE_PROFILE_PS_1_2:
                case CONSOLE_PIXEL_SHADER_PROFILE::CONSOLE_PROFILE_PS_1_3:
                    overrideValue = 1;
                    break;

                case CONSOLE_PIXEL_SHADER_PROFILE::CONSOLE_PROFILE_PS_1_4:
                    overrideValue = 2;
                    break;

                case CONSOLE_PIXEL_SHADER_PROFILE::CONSOLE_PROFILE_PS_2_0:
                    overrideValue = 3;
                    break;

                // The other profiles were OpenGL's: the device keeps the one it found.
                default:
                    continue;
            }
        }

        s_consoleGxOverrideSet[override] = 1;
        s_consoleGxOverrideVal[override] = overrideValue;
    }
}

Hardware* ConsoleGetHardware() {
    return s_hardwareDetected ? &s_hardware : nullptr;
}

int32_t ConsoleDeviceHardwareChanged() {
    return s_hwDetect || s_hwChanged;
}

DefaultSettings* ConsoleDeviceGetDefaultSettings() {
    return &s_defaults;
}

void ConsoleDeviceDestroy() {
    s_cvVideoOptionsVersion->Update();
    GxDevDestroy(s_device);
    s_device = nullptr;
    GxVk::CloseShaders();
    GxLogClose();
}

/// The smallest size of a window or a screen.
static constexpr C2iVector LEAST_RESOLUTION = { 640, 480 };

std::vector<C2iVector> FindResolutions(uint32_t monitor) {
    TSGrowableArray<CGxMonitorMode> modes;
    GxAdapterMonitorModes(modes, monitor);
    std::vector<C2iVector> sizes;

    for (uint32_t i = 0; i < modes.Count(); i++) {
        sizes.push_back(modes[i].size);
    }

    CGxMonitorMode desktop;
    const bool isDesktopKnown = GxAdapterDesktopMode(desktop, monitor);
    std::vector<C2iVector> resolutions = HardwareChoice::OfferedSizes(sizes, isDesktopKnown ? desktop.size : C2iVector{ 0, 0 });

    if (resolutions.empty()) {
        resolutions = { { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1152, 864 }, { 1280, 960 }, { 1280, 1024 }, { 1600, 1200 } };
    }

    return resolutions;
}

/// The largest size of a window, which may go over several screens.
static C2iVector FindMostWindowSize(uint32_t monitor) {
    C2iVector most = GxAdapterScreensSize();

    for (const C2iVector& resolution : FindResolutions(monitor)) {
        most = { std::max(most.x, resolution.x), std::max(most.y, resolution.y) };
    }

    return most;
}

/**
 * Brings a format to what its screen can show. Full screen, or in a window larger than all the screens together, a size the screen
 * does not have gives way to the desktop's own size and rate, and where the desktop is not known, to the largest of the
 * usual sizes below it that the screen has. A refresh rate the screen does not have at that size gives way to the
 * nearest one it has there, and where it has none to the desktop's.
 */
void ValidateFormatMonitor(CGxFormat& fmt) {
    static const std::array<C2iVector, 7> s_usualSizes = { {
        { 1600, 1200 },
        { 1280, 1024 },
        { 1280, 960 },
        { 1152, 864 },
        { 1024, 768 },
        { 800, 600 },
        { 640, 480 },
    } };

    STORM_ASSERT(static_cast<uint32_t>(fmt.colorFormat) < ARRSIZE(s_formatToBpp));
    const uint32_t bpp = s_formatToBpp[fmt.colorFormat];

    TSGrowableArray<CGxMonitorMode> modes;
    GxAdapterMonitorModes(modes, fmt.monitor);

    const auto screenHasSize = [&modes](const C2iVector& size) {
        for (uint32_t i = 0; i < modes.Count(); i++) {
            if (size.x == modes[i].size.x && size.y == modes[i].size.y) {
                return true;
            }
        }

        return false;
    };

    CGxMonitorMode desktop;
    desktop.size.x = 0;
    desktop.size.y = 0;
    const bool desktopKnown = GxAdapterDesktopMode(desktop, fmt.monitor);

    const C2iVector mostWindow = FindMostWindowSize(fmt.monitor);

    if (!fmt.window || !desktopKnown || mostWindow.x < fmt.size.x || mostWindow.y < fmt.size.y) {
        C2iVector size = fmt.size;
        auto usual = s_usualSizes.begin();

        if (desktopKnown && screenHasSize(desktop.size) && !screenHasSize(size)) {
            // A size kept from another screen: the usual sizes are of another shape than most screens of today.
            GxLog("ValidateFormatMonitor(): the screen has no size %d x %d, set to the desktop's %d x %d", size.x, size.y, desktop.size.x, desktop.size.y);
            size = desktop.size;
            fmt.refreshRate = desktop.refreshRate;
        }

        while (!screenHasSize(size)) {
            usual = std::find_if(usual, s_usualSizes.end(), [&size](const C2iVector& smaller) { return smaller.x < size.x && smaller.y < size.y; });

            if (usual == s_usualSizes.end()) {
                size = fmt.size;
                break;
            }

            size = *usual;
        }

        fmt.size = size;
    }

    std::vector<uint32_t> rates;

    for (uint32_t i = 0; i < modes.Count(); i++) {
        const CGxMonitorMode& mode = modes[i];

        if (fmt.size.x == mode.size.x && fmt.size.y == mode.size.y && bpp == mode.bpp) {
            rates.push_back(mode.refreshRate);
        }
    }

    if (std::find(rates.begin(), rates.end(), fmt.refreshRate) != rates.end()) {
        return;
    }

    uint32_t refreshRate = HardwareChoice::NearestRefreshRate(rates, fmt.refreshRate);

    if (!refreshRate) {
        // A window may have a size that is none of the screen's: it is shown at the rate of the desktop.
        refreshRate = desktopKnown && desktop.refreshRate ? desktop.refreshRate : 60;
        GxLog("ValidateFormatMonitor(): the screen has no refresh rate for %d x %d", fmt.size.x, fmt.size.y);
    }

    GxLog("ValidateFormatMonitor(): invalid refresh rate %d, set to %d", fmt.refreshRate, refreshRate);
    fmt.refreshRate = refreshRate;
}

void ConsoleDeviceDefaults(OPTION_PAGE page) {
    ConsoleDetectSetDefaults(s_defaults, s_hardware);

    if (page == OPTION_PAGE_0) {
        s_requestedFormat = *s_defaults.format;
        SetGxCVars(s_requestedFormat);
        CCGxRestart(nullptr, nullptr);
    }

    for (uint32_t i = 0; i < s_defaultCallbacks.Count(); i++) {
        s_defaultCallbacks[i](page);
    }
}

void AddConsoleDeviceDefaultCallback(void (*callback)(OPTION_PAGE page)) {
    s_defaultCallbacks.New(callback);

    if (s_defaultsApplied) {
        for (uint32_t page = OPTION_PAGE_0; page < NUM_OPTION_PAGES; page++) {
            callback(static_cast<OPTION_PAGE>(page));
        }
    }
}

void RemoveConsoleDeviceDefaultCallback(void (*callback)(OPTION_PAGE page)) {
    uint32_t count = s_defaultCallbacks.Count();

    for (uint32_t i = 0; i < count; i++) {
        if (s_defaultCallbacks[i] == callback) {
            s_defaultCallbacks[i] = s_defaultCallbacks[--count];
            s_defaultCallbacks.SetCount(count);
        }
    }
}

void ConsoleDeviceInitialize(const char* title, bool unused2, bool unused3) {
    GxLogOpen();

    const char* locale = CVar::Lookup("locale")->m_stringValue.m_str;
    RegisterScreenAndCard();

    // (port) Before the detection of the hardware, whose own message does not say what is missing, and before the search
    // for a format, which opens a window for each one it tries.
    if (!GxVk::CheckGpu(locale)) {
        GxLogClose();
        exit(0);
    }

    // Every start that came as far as the device has left the line.
    s_isFirstStart = !CVar::Lookup("hwDetect");
    s_cvHwDetect = CVar::Register("hwDetect", "do hardware detection", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    ConsoleDetectDetectHardware(s_hardware, s_hwChanged);
    s_hardwareDetected = true;

    if (CmdLineGetBool(static_cast<CMDOPT>(CMD_HW_DETECT)) || s_cvHwDetect->m_intValue) {
        s_hwDetect = true;
        s_cvHwDetect->Set("0", true, false, false, true);
    } else {
        s_hwDetect = false;
    }

    s_consoleAccessEnabled = CmdLineGetBool(static_cast<CMDOPT>(CMD_CONSOLE));

#ifdef TOUNDRA_DEBUG_FEATURES
    // Debug feature: the console is always available, without the -console argument.
    s_consoleAccessEnabled = 1;
#endif

    ConsoleDetectSetDefaultsFormat(s_defaults, s_hardware);
    RegisterGxCVars();
    ConsoleCommandRegister("gxRestart", CCGxRestart, CATEGORY_GRAPHICS, nullptr);

    ValidateFormatMonitor(s_fallbackFormat);

    CGxMonitorMode desktop;
    desktop.size.x = 0;
    desktop.size.y = 0;

    if (GxAdapterDesktopMode(desktop, s_desktopFormat.monitor)) {
        s_desktopFormat.size.x = desktop.size.x;
        s_desktopFormat.size.y = desktop.size.y;
        s_desktopFormat.colorFormat = desktop.bpp > 16 ? CGxFormat::Fmt_ArgbX888 : CGxFormat::Fmt_Rgb565;
        s_desktopFormat.refreshRate = desktop.refreshRate;
    }

    GxLog("ConsoleDeviceInitialize(): hwDetect = %d, hwChanged = %d", s_hwDetect, s_hwChanged);

    if (CmdLineGetBool(static_cast<CMDOPT>(CMD_RES_800x600))) {
        s_requestedFormat.size.x = 800;
        s_requestedFormat.size.y = 600;
    } else if (CmdLineGetBool(static_cast<CMDOPT>(CMD_RES_1024x768))) {
        s_requestedFormat.size.x = 1024;
        s_requestedFormat.size.y = 768;
    } else if (CmdLineGetBool(static_cast<CMDOPT>(CMD_RES_1280x960))) {
        s_requestedFormat.size.x = 1280;
        s_requestedFormat.size.y = 960;
    } else if (CmdLineGetBool(static_cast<CMDOPT>(CMD_RES_1280x1024))) {
        s_requestedFormat.size.x = 1280;
        s_requestedFormat.size.y = 1024;
    } else if (CmdLineGetBool(static_cast<CMDOPT>(CMD_RES_1600x1200))) {
        s_requestedFormat.size.x = 1600;
        s_requestedFormat.size.y = 1200;
    }

    if (s_hwDetect || s_hwChanged) {
        ConsoleDetectSetDefaults(s_defaults, s_hardware);
        s_requestedFormat = *s_defaults.format;
        s_requestedFormat.window = s_cvGxWindow->m_intValue != 0;
        s_requestedFormat.maximize = s_cvGxMaximize->m_intValue != 0;
        SetGxCVars(s_requestedFormat);
    }

    s_requestedFormat.fixLag = s_hardware.videoHw->m_fixLag != 0;

    bool window = s_cvGxWindow->m_intValue != 0;

    if (CmdLineGetBool(CMD_FULL_SCREEN)) {
        window = false;
    } else if (CmdLineGetBool(static_cast<CMDOPT>(CMD_WINDOWED))) {
        window = true;
    }

    s_requestedFormat.window = window;
    s_desktopFormat.window = window;

    // (port) The programs of the card come first: they are prepared while the other files are still on their way.
    StartWindow& startWindow = ClientStorage::GetWindow();
    bool canStart = ClientStorage::WaitForPrograms();

    if (canStart) {
        GxVk::PrepareShaders(locale, startWindow);
        canStart = ClientStorage::WaitForStart();
    }

    if (!canStart) {
        ClientStorage::Stop();
        GxLogClose();
        exit(0);
    }

    const bool hasStartWindow = !startWindow.CloseUnseen();

    bool adapterTried = !s_cvGxAdapter->m_stringValue.m_str[0];
    bool desktopTried = false;
    CGxFormat format = s_requestedFormat;
    ValidateFormatMonitor(format);

    for (s_device = CreateGxDevice(OsWindowProc, format); !s_device; s_device = CreateGxDevice(OsWindowProc, format)) {
        if (!adapterTried) {
            GxLog("ConsoleDeviceInitialize(): no device with the card asked for, the best one is taken");
            CGxDevice::SetWantedAdapter("");
            adapterTried = true;
        } else if (format.multisampleCount > 1) {
            if (format.multisampleCount >= 2 && format.multisampleCount <= 3) {
                format.multisampleCount = 1;
            } else {
                format.multisampleCount -= 2;
            }
        } else if (format.colorFormat > CGxFormat::Fmt_Rgb565) {
            if (format.depthFormat <= CGxFormat::Fmt_Ds160) {
                format.depthFormat = format.colorFormat == CGxFormat::Fmt_ArgbX888 ? CGxFormat::Fmt_Ds160 : CGxFormat::Fmt_Ds320;
                format.colorFormat = static_cast<CGxFormat::Format>(format.colorFormat - 1);
            } else {
                format.depthFormat = static_cast<CGxFormat::Format>(format.depthFormat - 1);
            }
        } else {
            if (desktopTried) {
                GxLog("ConsoleDeviceInitialize(): no output device available!");

                const Startup_StringsRec* titleRec = g_table<Startup_StringsRec>.Find(MSG_TITLE_WOW);
                const char* caption = titleRec ? titleRec->m_message : "World of Warcraft";
                const Startup_StringsRec* rec = g_table<Startup_StringsRec>.Find(MSG_GX_INIT_FAILED);
                const char* message = rec ? rec->m_message : "World of Warcraft was unable to start up 3D acceleration.";

                OsGuiMessageBox(nullptr, OSGUI_MESSAGE_STYLE_OK, message, caption);
                GxLogClose();
                exit(0);
            }

            format = s_desktopFormat;
            desktopTried = true;
        }

        ValidateFormatMonitor(format);
    }

    if (hasStartWindow) {
        const HWND gameWindow = static_cast<HWND>(g_theGxDevicePtr->DeviceWindow());

        // While the other one still holds the front for this process: once it is closed the system may refuse.
        if (gameWindow && IsWindowVisible(gameWindow) && !IsIconic(gameWindow)) {
            SetForegroundWindow(gameWindow);
        }

        startWindow.Close();
    }

    s_requestedFormat = format;
    s_lastGoodFormat = format;
    SetGxCVars(s_requestedFormat);

    if (g_theGxDevicePtr->Caps().m_numTmus < 2) {
        GxDevDestroy(s_device);
        GxLog("ConsoleDeviceInitialize(): output device does not have dual TMUs!");
    } else if (!g_theGxDevicePtr->Caps().m_numStreams) {
        GxDevDestroy(s_device);
        GxLog("ConsoleDeviceInitialize(): output device has 0 streams");
    } else {
        // (port) The overrides of VideoHardware.dbc are not read: the ones for Direct3D only lower the pixel shaders of old
        // cards.
        ConsoleGxOverride(CmdLineGetString(static_cast<CMDOPT>(CMD_GX_OVERRIDE)));

        for (uint32_t i = 0; i < GxOverrides_Last; i++) {
            if (s_consoleGxOverrideSet[i]) {
                g_theGxDevicePtr->DeviceOverride(static_cast<EGxOverride>(i), s_consoleGxOverrideVal[i]);
            }
        }

        OsGuiSetGxWindow(g_theGxDevicePtr->DeviceWindow());
        SStrCopy(s_windowTitle, title ? title : "", sizeof(s_windowTitle));

        void* window = g_theGxDevicePtr->DeviceWindow();

        if (window) {
            OsGuiSetWindowTitle(window, s_windowTitle);
        }

        if (s_hwDetect || s_hwChanged) {
            s_defaults.unk_0019 = g_theGxDevicePtr->Caps().m_shaderTargets[GxSh_Pixel] != GxShPS_none;
        }

        char version[32];
        SStrPrintf(version, sizeof(version), "%d", 3);
        s_cvVideoOptionsVersion->Set(version, true, false, false, true);

        OsSetSleepInBackground(1);
        OsSetBackgroundSleepMs(250);

        return;
    }

    const Startup_StringsRec* titleRec = g_table<Startup_StringsRec>.Find(MSG_TITLE_WOW);
    const char* caption = titleRec ? titleRec->m_message : "World of Warcraft";
    const Startup_StringsRec* rec = g_table<Startup_StringsRec>.Find(MSG_HW_UNSUPPORTED);
    const char* message = rec ? rec->m_message : "Your 3D accelerator card is not supported by World of Warcraft. Please install a 3D accelerator card with dual-TMU support.";

    OsGuiMessageBox(nullptr, OSGUI_MESSAGE_STYLE_OK, message, caption);
    GxLogClose();
    exit(0);
}

static CVar* s_cvGxRefresh;

static CVar* s_cvGxMonitor;

static CVar* s_cvUseTargetFPS;

static CVar* s_cvTargetFPS;

static CVar* s_cvUseMaxFPS;

static CVar* s_cvUseMaxFPSBk;

CVar* s_cvGxMaximize;

static CVar* s_cvGxMultisample;

static CVar* s_cvGxResolution;

CVar* s_cvHwDetect;

static CVar* s_cvMaxFPS;

static CVar* s_cvGxVSync;

CVar* s_cvVideoOptionsVersion;

static CVar* s_cvMaxFPSBk;

static CVar* s_cvGxColorBits;

CVar* s_cvGxWindow;

static CVar* s_cvWindowResizeLock;

static bool CVGxColorBitsCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    switch (SStrToInt(value)) {
        case 16:
            s_requestedFormat.colorFormat = CGxFormat::Fmt_Rgb565;
            ConsoleWrite("set pending gxRestart", DEFAULT_COLOR);
            return true;

        case 24:
            s_requestedFormat.colorFormat = CGxFormat::Fmt_ArgbX888;
            ConsoleWrite("set pending gxRestart", DEFAULT_COLOR);
            return true;

        case 30:
            s_requestedFormat.colorFormat = CGxFormat::Fmt_Argb2101010;
            ConsoleWrite("set pending gxRestart", DEFAULT_COLOR);
            return true;

        default:
            ConsoleWrite("Color bits must be 16, 24, or 30", DEFAULT_COLOR);
            return false;
    }
}

static bool CVRenderFormatCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    CGxDevice::s_wantsFineScene = SStrToInt(value) != 0;
    return true;
}

static bool CVRenderScaleCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    CGxDevice::s_renderScale = SStrToFloat(value);
    return true;
}

static bool CVResampleQualityCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    CGxDevice::s_resampleQuality = SStrToInt(value);
    return true;
}

static bool CVBrightnessCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    CGxDevice::s_pictureColours.brightness = SStrToFloat(value);
    return true;
}

static bool CVContrastCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    CGxDevice::s_pictureColours.contrast = SStrToFloat(value);
    return true;
}

static bool CVColorblindSimulatorCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    CGxDevice::s_pictureColours.blindness = SStrToInt(value);
    return true;
}

static bool CVColorblindWeaknessFactorCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    CGxDevice::s_pictureColours.blindnessStrength = SStrToFloat(value);
    return true;
}

static bool CVLowLatencyModeCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    CGxDevice::s_wantsLowLatency = SStrToInt(value) != 0;
    return true;
}

static bool CVFoldedPipelinesCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    CGxDevice::s_wantsFoldedPipelines = SStrToInt(value) != 0;
    return true;
}

static const char GX_API_NAME[] = "Vulkan";

// (port) There is one API: any other value is refused, also the one an older Config.wtf holds when the setting is registered.
static bool CVGxApiCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    return !SStrCmpI(value, GX_API_NAME, STORM_MAX_STR);
}

static bool CVGxVSyncCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    s_requestedFormat.vsync = SStrToInt(value);
    ConsoleWrite("set pending gxRestart", DEFAULT_COLOR);
    return true;
}

static bool CVGxWindowCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    s_requestedFormat.window = SStrToInt(value) != 0;
    ConsoleWrite("set pending gxRestart", DEFAULT_COLOR);
    return true;
}

static bool CVGxMaximizeCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    s_requestedFormat.maximize = SStrToInt(value) != 0;
    ConsoleWrite("set pending gxRestart", DEFAULT_COLOR);
    return true;
}

static bool CVGxMultisampleCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    s_requestedFormat.multisampleCount = SStrToInt(value);
    ConsoleWrite("set pending gxRestart", DEFAULT_COLOR);

    return true;
}

static bool CVGxMonitorCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    s_requestedFormat.monitor = SStrToUnsigned(value);
    ConsoleWrite("set pending gxRestart", DEFAULT_COLOR);
    return true;
}

static bool CVGxAdapterCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    CGxDevice::SetWantedAdapter(value);
    ConsoleWrite("set pending gxRestart", DEFAULT_COLOR);
    return true;
}

static bool CVUseTargetFPSCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    CGxDevice::s_targetFrames = SStrToInt(value) ? s_cvTargetFPS->m_intValue : 0;
    return true;
}

static bool CVTargetFPSCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    // The switch comes after it.
    if (s_cvUseTargetFPS && s_cvUseTargetFPS->m_intValue) {
        CGxDevice::s_targetFrames = SStrToInt(value);
    }

    return true;
}

static bool CVDynamicRenderScaleMinCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    CGxDevice::s_leastTargetScale = SStrToFloat(value);
    return true;
}

static bool CVUseMaxFPSCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    GxSetMaxFPS(SStrToInt(value) ? s_cvMaxFPS->m_intValue : 0);
    return true;
}

static bool CVUseMaxFPSBkCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    GxSetMaxFPSBk(SStrToInt(value) ? s_cvMaxFPSBk->m_intValue : 0);
    return true;
}

static bool CVGxMaxFPSCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    // The switch comes after it.
    if (!s_cvUseMaxFPS || s_cvUseMaxFPS->m_intValue) {
        GxSetMaxFPS(SStrToInt(value));
    }

    return true;
}

static bool CVGxMaxFPSBkCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    if (!s_cvUseMaxFPSBk || s_cvUseMaxFPSBk->m_intValue) {
        GxSetMaxFPSBk(SStrToInt(value));
    }

    return true;
}

static bool CVGxWindowResizeLockCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    OsInputSetWindowResizeLock(SStrToInt(value));
    return true;
}

void UpdateGxCVars() {
    s_cvGxMonitor->Update();
    s_cvGxAdapter->Update();
    s_cvGxColorBits->Update();
    s_cvGxWindow->Update();
    s_cvGxResolution->Update();
    s_cvGxRefresh->Update();
    s_cvGxVSync->Update();
    s_cvGxMaximize->Update();
    s_cvGxMultisample->Update();
}

void SetGxCVars(const CGxFormat& format) {
    char value[1024];

    s_cvGxColorBits->Set(s_formatToInt[format.colorFormat], true, false, false, true);

    SStrPrintf(value, sizeof(value), "%d", format.window);
    s_cvGxWindow->Set(value, true, false, false, true);

    const std::string resolutionLine = s_cvGxResolution->Line();
    SStrPrintf(value, sizeof(value), "%dx%d", format.size.x, format.size.y);
    s_cvGxResolution->Set(value, true, false, false, true);

    const std::string refreshLine = s_cvGxRefresh->Line();
    SStrPrintf(value, sizeof(value), "%d", format.refreshRate);
    s_cvGxRefresh->Set(value, true, false, false, true);

    SStrPrintf(value, sizeof(value), "%d", format.vsync);
    s_cvGxVSync->Set(value, true, false, false, true);

    SStrPrintf(value, sizeof(value), "%d", format.maximize);
    s_cvGxMaximize->Set(value, true, false, false, true);

    SStrPrintf(value, sizeof(value), "%d", format.multisampleCount);
    s_cvGxMultisample->Set(value, true, false, false, true);

    UpdateGxCVars();

    const bool isGone = !Screens::Exists(format.monitor);
    s_cvGxResolution->KeepLine(isGone ? resolutionLine : std::string());
    s_cvGxRefresh->KeepLine(isGone ? refreshLine : std::string());
}

/// What the file says of the size or the rate of a screen that is gone, before the setting is made: the main screen is shown in its place, and the
/// line stays for when it is back.
static std::string LineOfScreenGone(const char* name) {
    const CVar* const line = Screens::Exists(s_requestedFormat.monitor) ? nullptr : CVar::Lookup(name);
    return line && line->m_stringValue.m_str ? line->m_stringValue.m_str : "";
}

/// "1920x1080" or "1920X1080", and nothing after it.
static bool ReadResolution(std::string_view text, C2iVector& size) {
    const size_t separator = text.find_first_of("xX");

    if (separator == std::string_view::npos) {
        return false;
    }

    const char* const end = text.data() + text.size();
    const auto [afterWidth, widthError] = std::from_chars(text.data(), text.data() + separator, size.x);
    const auto [afterHeight, heightError] = std::from_chars(text.data() + separator + 1, end, size.y);
    return widthError == std::errc() && heightError == std::errc() && afterWidth == text.data() + separator && afterHeight == end;
}

static bool CVGxResolutionCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    C2iVector size = { 0, 0 };

    if (!ReadResolution(value, size)) {
        ConsoleWrite("invalid resolution, must be like 1920x1080", DEFAULT_COLOR);
        return false;
    }

    if (s_requestedFormat.window) {
        const C2iVector most = FindMostWindowSize(s_requestedFormat.monitor);

        if (size.x < LEAST_RESOLUTION.x || size.y < LEAST_RESOLUTION.y || size.x > most.x || size.y > most.y) {
            char message[128];
            SStrPrintf(message, sizeof(message), "invalid resolution, must be from %dx%d to %dx%d", LEAST_RESOLUTION.x, LEAST_RESOLUTION.y, most.x, most.y);
            ConsoleWrite(message, DEFAULT_COLOR);
            return false;
        }
    } else if (const std::vector<C2iVector> resolutions = FindResolutions(s_requestedFormat.monitor); std::ranges::none_of(resolutions, [&](const C2iVector& resolution) { return resolution.x == size.x && resolution.y == size.y; })) {
        std::string message = "invalid resolution, must be one of ";

        for (const C2iVector& resolution : resolutions) {
            if (message.size() > 100) {
                ConsoleWrite(message.c_str(), DEFAULT_COLOR);
                message.clear();
            }

            message += std::to_string(resolution.x) + "x" + std::to_string(resolution.y) + (&resolution != &resolutions.back() ? ", " : "");
        }

        ConsoleWrite(message.c_str(), DEFAULT_COLOR);
        return false;
    }

    s_requestedFormat.size.x = size.x;
    s_requestedFormat.size.y = size.y;
    ConsoleWrite("set pending gxRestart", DEFAULT_COLOR);

    return true;
}

static bool CVGxRefreshCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    uint32_t refreshRate = SStrToUnsigned(value);

    TSGrowableArray<CGxMonitorMode> modes;
    GxAdapterMonitorModes(modes, s_requestedFormat.monitor);

    uint32_t i;

    for (i = 0; i < modes.Count(); i++) {
        if (refreshRate == modes[i].refreshRate) {
            break;
        }
    }

    if (i == modes.Count()) {
        ConsoleWrite("Unsupported refresh rate", DEFAULT_COLOR);
        return false;
    }

    s_requestedFormat.refreshRate = refreshRate;
    ConsoleWrite("set pending gxRestart", DEFAULT_COLOR);

    return true;
}

static bool CVVideoOptionsVersionCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    return true;
}

uint32_t FindCardQuality() {
    const GxAdapterInfo card = g_theGxDevicePtr ? g_theGxDevicePtr->Adapter() : GxAdapterInfo();
    return card.name.empty() ? GraphicsQuality::HIGHEST_LEVEL : HardwareChoice::FirstQuality(card.isLowPower, card.isSoftware, card.videoMemory >> 20);
}

bool IsFirstStart() {
    return s_isFirstStart;
}

/// 0 is no limit. The most only keeps a mistake out: no screen shows that many. Behind other windows it is that of retail.
static constexpr CVarLimits FRAMES_A_SECOND = CVarLimits::Whole(8, 1000).OrZero();
static constexpr CVarLimits FRAMES_BEHIND = CVarLimits::Whole(8, 200).OrZero();

/// Before anything asks the screen or the card: the sizes and the first format are those of this screen.
static void RegisterScreenAndCard() {
    s_cvGxMonitor = CVar::Register("GxMonitor", "The screen the game is shown on: 0 the main one, then the others (0-15). One that is gone is the main one until it is back. With gxRestart", CVAR_FLAGS::CVAR_ARCHIVE_LATCH, "0", CVGxMonitorCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(0, 15));
    s_cvGxAdapter = CVar::Register("GxAdapter", "The name of the card that draws, empty for the best one. One that is gone or cannot run the game is the best one. With gxRestart", CVAR_FLAGS::CVAR_ARCHIVE_LATCH, "", CVGxAdapterCallback, CATEGORY_GRAPHICS, false, nullptr, false);
}

void RegisterGxCVars() {
    const CGxFormat& format = *s_defaults.format;
    bool window = s_locale == LOCALE_zh_CN;
    char value[260];

    // What no setting asks for.
    s_requestedFormat.depthFormat = format.depthFormat;
    s_requestedFormat.backBufferCount = 1;
    s_requestedFormat.hwCursor = true;

    s_cvGxWindow = CVar::Register("gxWindow", "toggle fullscreen/window", CVAR_FLAGS::CVAR_ARCHIVE_LATCH, window ? "1" : "0", CVGxWindowCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    s_cvGxMaximize = CVar::Register("gxMaximize", "maximize game window", CVAR_FLAGS::CVAR_ARCHIVE_LATCH, window ? "1" : "0", CVGxMaximizeCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());

    SStrPrintf(value, sizeof(value), "%s", s_formatToInt[format.colorFormat]);
    s_cvGxColorBits = CVar::Register("gxColorBits", "color bits", CVAR_FLAGS::CVAR_ARCHIVE_LATCH, value, CVGxColorBitsCallback, CATEGORY_GRAPHICS, false, nullptr, false);

    CVar::Register("RenderFormat", "What the picture of the world keeps of a colour before it goes to the window: 0 for 8 bits, 1 for 10 bits, with fewer steps in fog and skies. At once. With gxMultisample above 1 it is always 8 bits", CVAR_FLAGS::CVAR_ARCHIVE, "1", CVRenderFormatCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());

    SStrPrintf(value, sizeof(value), "%dx%d", format.size.x, format.size.y);
    const std::string resolutionLine = LineOfScreenGone("gxResolution");
    s_cvGxResolution = CVar::Register("gxResolution", "resolution", CVAR_FLAGS::CVAR_ARCHIVE_LATCH, value, CVGxResolutionCallback, CATEGORY_GRAPHICS, false, nullptr, false);
    s_cvGxResolution->KeepLine(resolutionLine);

    CVar::Register("RenderScale", "Size of the world's picture in windows (0.333-2), at once; less if memory is short. Not 1: no gxMultisample for login and models in windows. Over 1 the calmest are 1.1, 1.25, 2", CVAR_FLAGS::CVAR_ARCHIVE, "1", CVRenderScaleCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(CGxDevice::LEAST_RENDER_SCALE, CGxDevice::MOST_RENDER_SCALE));
    CVar::Register("ResampleQuality", "How the world is scaled to the window when RenderScale is not 1, at once: 0 nearest pixel (over 1: as 2), 1 smooth, 2 cubic, the sharpest", CVAR_FLAGS::CVAR_ARCHIVE, "2", CVResampleQualityCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(0, 2));

    s_cvTargetFPS = CVar::Register("targetFPS", "The frames a second useTargetFPS holds (8-200). At once", CVAR_FLAGS::CVAR_ARCHIVE, "60", CVTargetFPSCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(8, 200));
    s_cvUseTargetFPS = CVar::Register("useTargetFPS", "The world's picture gets smaller by itself while the card is too slow for targetFPS, and RenderScale again after (0-1). At once. With gxMultisample above 1 each new size stops the game for a moment: there are fewer then", CVAR_FLAGS::CVAR_ARCHIVE, "0", CVUseTargetFPSCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CVar::Register("DynamicRenderScaleMin", "The smallest picture useTargetFPS may take, in windows (0.333-1). At once", CVAR_FLAGS::CVAR_ARCHIVE, "0.333333", CVDynamicRenderScaleMinCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(CGxDevice::LEAST_RENDER_SCALE, 1.0f));
    CVar::Register("Brightness", "Brightness of the whole picture (0-100), at once: 50 leaves it as it is", CVAR_FLAGS::CVAR_ARCHIVE, "50", CVBrightnessCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(0.0f, PictureColours::MOST_LEVEL));
    CVar::Register("Contrast", "Contrast of the whole picture (0-100), at once: 50 leaves it as it is", CVAR_FLAGS::CVAR_ARCHIVE, "50", CVContrastCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(0.0f, PictureColours::MOST_LEVEL));
    CVar::Register("colorblindSimulator", "Help for the colour blind: 0 none, 1 protanopia, 2 deuteranopia, 3 tritanopia, at once", CVAR_FLAGS::CVAR_ARCHIVE, "0", CVColorblindSimulatorCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(0, 3));
    CVar::Register("colorblindWeaknessFactor", "Strength of colorblindSimulator (0-1)", CVAR_FLAGS::CVAR_ARCHIVE, "0.5", CVColorblindWeaknessFactorCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(0.0f, 1.0f));

    // The rate of the first format, the desktop's: a rate no screen is asked about would fall on any nearby one.
    SStrPrintf(value, sizeof(value), "%u", format.refreshRate);
    const std::string refreshLine = LineOfScreenGone("gxRefresh");
    s_cvGxRefresh = CVar::Register("gxRefresh", "refresh rate", CVAR_FLAGS::CVAR_ARCHIVE_LATCH, value, CVGxRefreshCallback, CATEGORY_GRAPHICS, false, nullptr, false);
    s_cvGxRefresh->KeepLine(refreshLine);
    CVar::Register("gxApi", "graphics api", CVAR_FLAGS::CVAR_NONE, GX_API_NAME, CVGxApiCallback, CATEGORY_GRAPHICS, false, nullptr, false);
    s_cvGxVSync = CVar::Register("gxVSync", "vsync on or off", CVAR_FLAGS::CVAR_ARCHIVE_LATCH, "1", CVGxVSyncCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());

    STORM_ASSERT(s_hardware.videoHw);
    SStrPrintf(value, sizeof(value), "%d", std::clamp<int32_t>(s_hardware.videoHw->m_multisample, 1, 16));
    s_cvGxMultisample = CVar::Register("gxMultisample", "multisample", CVAR_FLAGS::CVAR_ARCHIVE_LATCH, value, CVGxMultisampleCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(1, 16));

    CVar::Register("LowLatencyMode", "Less time between a key or the mouse and the picture: 0 off, 1 the client waits before it reads the input rather than after. At once", CVAR_FLAGS::CVAR_ARCHIVE, "1", CVLowLatencyModeCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CVar::Register("foldedPipelines", "Leaves out of the shaders what the settings switch off, once they have been the same for some seconds: the same picture, less work for the card. 1 on, 0 off. At once", CVAR_FLAGS::CVAR_ARCHIVE, "1", CVFoldedPipelinesCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    s_cvMaxFPS = CVar::Register("maxFPS", "Set FPS limit", CVAR_FLAGS::CVAR_ARCHIVE, "200", CVGxMaxFPSCallback, CATEGORY_GRAPHICS, false, nullptr, false, FRAMES_A_SECOND);
    s_cvMaxFPSBk = CVar::Register("maxFPSBk", "Set background FPS limit", CVAR_FLAGS::CVAR_ARCHIVE, "30", CVGxMaxFPSBkCallback, CATEGORY_GRAPHICS, false, nullptr, false, FRAMES_BEHIND);
    s_cvUseMaxFPS = CVar::Register("useMaxFPS", "Whether maxFPS counts (0-1). At once", CVAR_FLAGS::CVAR_ARCHIVE, "1", CVUseMaxFPSCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    s_cvUseMaxFPSBk = CVar::Register("useMaxFPSBk", "Whether maxFPSBk counts (0-1). At once", CVAR_FLAGS::CVAR_ARCHIVE, "1", CVUseMaxFPSBkCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    s_cvVideoOptionsVersion = CVar::Register("videoOptionsVersion", "Video options version", CVAR_FLAGS::CVAR_ARCHIVE_LATCH, "0", CVVideoOptionsVersionCallback, CATEGORY_GRAPHICS, false, nullptr, false);
    s_cvWindowResizeLock = CVar::Register("windowResizeLock", "prevent resizing in windowed mode", CVAR_FLAGS::CVAR_ARCHIVE, "0", CVGxWindowResizeLockCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
}

int32_t CCGxRestart(const char* command, const char* arguments) {
    OnGxRestartClearWorld();

    CGxMonitorMode before;
    CGxMonitorMode desktop;

    if (s_requestedFormat.monitor != s_lastGoodFormat.monitor && GxAdapterDesktopMode(before, s_lastGoodFormat.monitor) && GxAdapterDesktopMode(desktop, s_requestedFormat.monitor)
        && HardwareChoice::SizeFollowsScreen(s_requestedFormat.size, before.size, s_cvGxResolution->m_latchedValue.m_str != nullptr)) {
        s_requestedFormat.size = desktop.size;
        s_requestedFormat.refreshRate = desktop.refreshRate;
        SetGxCVars(s_requestedFormat);
    }

    ValidateFormatMonitor(s_requestedFormat);

    if (g_theGxDevicePtr->DeviceSetFormat(s_requestedFormat)) {
        // What the file keeps for a screen that is gone is nothing for another one.
        if (s_requestedFormat.monitor != s_lastGoodFormat.monitor && Screens::Exists(s_requestedFormat.monitor)) {
            s_cvGxResolution->KeepLine({});
            s_cvGxRefresh->KeepLine({});
        }

        s_lastGoodFormat = s_requestedFormat;
        UpdateGxCVars();
    } else {
        ConsoleWrite("unable to set requested display mode", DEFAULT_COLOR);
        s_requestedFormat = s_lastGoodFormat;

        if (!g_theGxDevicePtr->DeviceSetFormat(s_requestedFormat)) {
            ConsoleWrite("unable to set last good mode", DEFAULT_COLOR);
            s_requestedFormat = s_desktopFormat;

            if (!g_theGxDevicePtr->DeviceSetFormat(s_requestedFormat)) {
                ConsoleWrite("unable to set default format", DEFAULT_COLOR);
                s_requestedFormat = s_fallbackFormat;

                if (!g_theGxDevicePtr->DeviceSetFormat(s_requestedFormat)) {
                    goto done;
                }
            }

            s_lastGoodFormat = s_requestedFormat;
        }

        s_cvGxMonitor->Set(static_cast<int32_t>(s_requestedFormat.monitor), true, false, false, true);
        SetGxCVars(s_requestedFormat);
    }

done:
    OsGuiSetGxWindow(g_theGxDevicePtr->DeviceWindow());
    OsGuiSetWindowTitle(g_theGxDevicePtr->DeviceWindow(), s_windowTitle);
    TextureNotifyGxRestart();

    return 1;
}
