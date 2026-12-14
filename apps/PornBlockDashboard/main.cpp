#include "admin/admin.hpp"
#ifdef PORNBLOCK_AI
#include "inference/classifier.hpp"
#endif
#include <windows.h>
#include <sstream>

namespace {
struct Button { const wchar_t* label; const char* command; };  // '*' is replaced by the input box
constexpr Button kButtons[] = {
    {L"Status", "status"}, {L"Blocked list", "blocklist list"}, {L"Allowed list", "allowlist list"}, {L"Reports", "reports list"},
    {L"Logs", "logs 200"}, {L"Settings", "config show"},
    {L"Check domain", "check *"}, {L"Block domain", "blocklist add *"}, {L"Unblock", "blocklist remove *"},
    {L"Allow domain", "allowlist add *"}, {L"Unallow", "allowlist remove *"}, {L"Import file", "blocklist import *"},
    {L"Approve report #", "reports approve *"}, {L"Reject report #", "reports reject *"}, {L"Duplicate report #", "reports duplicate *"},
    {L"Protection on", "enable"}, {L"Protection off", "disable"}, {L"AI on", "ai on"},
    {L"AI off", "ai off"}, {L"AI blocks", "ai block"}, {L"AI logs only", "ai review"}, {L"Set AI threshold", "ai threshold *"},
    {L"AI benchmark", "ai benchmark"}, {L"Diagnose", "diagnose"}, {L"Game check", "gamecheck"},
    {L"Set option", "set **"}, {L"Start with Windows", "startup on"}, {L"Manual start", "startup off"}};
HWND input, output;
pb::Admin* admin;

std::string utf8(const std::wstring& w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
void show(const std::string& text) {
    std::string lines;
    for (char c : text) { if (c == '\n') lines += '\r'; lines += c; }
    const int n = MultiByteToWideChar(CP_UTF8, 0, lines.data(), static_cast<int>(lines.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, lines.data(), static_cast<int>(lines.size()), w.data(), n);
    SetWindowTextW(output, w.c_str());
}
void run(const Button& button) {
    wchar_t typed[1024]{};
    GetWindowTextW(input, typed, 1024);
    std::istringstream words(button.command);
    std::vector<std::string> args;
    for (std::string word; words >> word;) {
        if (word == "**") {  // "name value" typed into the box
            std::istringstream parts(utf8(typed));
            for (std::string part; parts >> part;) args.push_back(part);
        } else {
            args.push_back(word == "*" ? utf8(typed) : word);
        }
    }
    SetCursor(LoadCursor(nullptr, IDC_WAIT));
    try { show(admin->run(args)); }
    catch (const std::exception& e) { show(std::string("Error: ") + e.what()); }
}
HWND child(HWND parent, const wchar_t* type, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) {
    const HWND c = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, parent,
                                   reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
    SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    return c;
}
LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_CREATE) {
        for (int i = 0; i < static_cast<int>(std::size(kButtons)); ++i)
            child(window, L"BUTTON", kButtons[i].label, BS_PUSHBUTTON, 10 + i % 6 * 128, 10 + i / 6 * 32, 124, 28, 100 + i);
        child(window, L"STATIC", L"Domain, file, report number, threshold, or option and value:", 0, 10, 176, 500, 20, 0);
        input = child(window, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 10, 198, 764, 24, 1);
        output = child(window, L"EDIT", L"", WS_BORDER | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY, 10, 232, 764, 330, 2);
        run(kButtons[0]);
        return 0;
    }
    if (message == WM_COMMAND && HIWORD(wp) == BN_CLICKED) {
        const int i = LOWORD(wp) - 100;
        if (i >= 0 && i < static_cast<int>(std::size(kButtons))) run(kButtons[i]);
        return 0;
    }
    if (message == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(window, message, wp, lp);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show_command) {
    try {
        pb::Admin::Scorer scorer;
#ifdef PORNBLOCK_AI
        std::shared_ptr<pb::ai::Classifier> model;
        scorer = [model](const std::string& d) mutable {
            if (!model) model = std::make_shared<pb::ai::Classifier>(pb::model_path({}));
            return model->score(d);
        };
#endif
        pb::Admin instance_admin(pb::default_data_dir(), scorer);
        admin = &instance_admin;
        WNDCLASSW type{};
        type.lpfnWndProc = proc;
        type.hInstance = instance;
        type.hCursor = LoadCursor(nullptr, IDC_ARROW);
        type.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        type.lpszClassName = L"PornBlockDashboard";
        RegisterClassW(&type);
        const HWND window = CreateWindowExW(0, type.lpszClassName, L"PornBlock", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                                            CW_USEDEFAULT, CW_USEDEFAULT, 800, 610, nullptr, nullptr, instance, nullptr);
        if (!window) return 1;
        ShowWindow(window, show_command);
        MSG message;
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            if (IsDialogMessageW(window, &message)) continue;
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        return 0;
    } catch (const std::exception& e) {
        MessageBoxA(nullptr, e.what(), "PornBlock", MB_ICONERROR);
        return 1;
    }
}
