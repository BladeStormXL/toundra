// The dialog has large buttons since Windows Vista.
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include "engine/platform/ChoiceDialog.h"
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <windows.h>
// It needs the types of Windows.h.
#include <commctrl.h>

namespace {

/// The first of the numbers of the choices: those below are of the buttons of the system.
constexpr int FIRST_CHOICE = 100;

std::wstring Wide(std::string_view text) {
    std::wstring wide(text.size(), L'\0');
    wide.resize(text.empty() ? 0 : static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), static_cast<int>(wide.size()))));
    return wide;
}

/// Asked for by its name: only the controls the manifest of the program names have it, and a program without one would not start.
decltype(&TaskDialogIndirect) FindDialog() {
#ifdef TOUNDRA_DEBUG_FEATURES
    // Debug feature: with the environment variable WOW_PLAIN_QUESTION the system has no such dialog.
    if (getenv("WOW_PLAIN_QUESTION")) {
        return nullptr;
    }
#endif

    const HMODULE controls = LoadLibraryW(L"comctl32.dll");
    return controls ? std::bit_cast<decltype(&TaskDialogIndirect)>(GetProcAddress(controls, "TaskDialogIndirect")) : nullptr;
}

/// The box every Windows has: no large buttons and no box to tick.
std::optional<ChoiceDialog::Answer> AskPlainly(const ChoiceDialog::Question& question) {
    const UINT buttons = question.choices.size() > 1 ? MB_YESNOCANCEL : MB_OKCANCEL;
    const UINT first = !question.isCloseDefault ? MB_DEFBUTTON1 : question.choices.size() > 1 ? MB_DEFBUTTON3 : MB_DEFBUTTON2;

    switch (MessageBoxW(nullptr, Wide(question.plain).c_str(), Wide(question.title).c_str(), buttons | first | MB_ICONQUESTION | MB_SETFOREGROUND | MB_TOPMOST)) {
        case IDYES:
        case IDOK:
            return ChoiceDialog::Answer{ 0, false };
        case IDNO:
            return ChoiceDialog::Answer{ 1, false };
        default:
            return std::nullopt;
    }
}

/// Shows the dialog in front of the windows of the other programs: the system puts that of a program the player has left behind them.
HRESULT CALLBACK ComeToFront(HWND window, UINT notice, WPARAM, LPARAM, LONG_PTR isInFront) {
    constexpr UINT AS_IT_IS = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
    bool& isDone = *std::bit_cast<bool*>(isInFront);

    if (notice == TDN_CREATED) {
        SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, AS_IT_IS);
    } else if (notice == TDN_TIMER && !isDone) {
        // It is shown now: from here on the player may put another window over it.
        isDone = true;
        SetForegroundWindow(window);
        SetWindowPos(window, HWND_NOTOPMOST, 0, 0, 0, 0, AS_IT_IS);
    }

    return S_OK;
}

} // namespace

std::optional<ChoiceDialog::Answer> ChoiceDialog::Ask(const Question& question) {
    const auto show = FindDialog();

    if (!show) {
        return AskPlainly(question);
    }

    const std::wstring title = Wide(question.title);
    const std::wstring large = Wide(question.question);
    const std::wstring text = Wide(question.text);
    const std::wstring option = Wide(question.option);
    std::vector<std::wstring> labels;
    std::vector<TASKDIALOG_BUTTON> buttons;

    for (const std::string& choice : question.choices) {
        labels.push_back(Wide(choice));
    }

    for (const std::wstring& label : labels) {
        buttons.push_back({ FIRST_CHOICE + static_cast<int>(buttons.size()), label.c_str() });
    }

    TASKDIALOGCONFIG dialog = {};
    dialog.cbSize = sizeof(dialog);
    dialog.hInstance = GetModuleHandleW(nullptr);
    dialog.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_USE_HICON_MAIN | TDF_CALLBACK_TIMER;
    dialog.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    dialog.hMainIcon = static_cast<HICON>(LoadImageA(dialog.hInstance, "ClientIcon", IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED));
    dialog.pszWindowTitle = title.c_str();
    dialog.pszMainInstruction = large.c_str();
    dialog.pszContent = text.c_str();
    dialog.pszVerificationText = option.empty() ? nullptr : option.c_str();
    dialog.cButtons = static_cast<UINT>(buttons.size());
    dialog.pButtons = buttons.data();
    dialog.nDefaultButton = question.isCloseDefault ? IDCANCEL : FIRST_CHOICE;
    bool isInFront = false;
    dialog.pfCallback = &ComeToFront;
    dialog.lpCallbackData = std::bit_cast<LONG_PTR>(&isInFront);
    int pressed = 0;
    BOOL isTicked = FALSE;

    if (const HRESULT result = show(&dialog, &pressed, nullptr, &isTicked); FAILED(result)) {
        fprintf(stderr, "the dialog of the question cannot be shown: %08lx\n", static_cast<unsigned long>(result));
        return AskPlainly(question);
    }

    if (pressed < FIRST_CHOICE) {
        return std::nullopt;
    }

    return Answer{ static_cast<size_t>(pressed - FIRST_CHOICE), isTicked != FALSE };
}
