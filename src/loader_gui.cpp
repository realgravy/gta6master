#include <unordered_set>
#include <unordered_map>
#include <cwctype>
#include "i18n.hpp"
#include "process_windows.hpp"

#include <commctrl.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <format>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using i18n::Language;
using i18n::Preference;
using i18n::Text;

constexpr int ID_TARGETS = 100;
constexpr int ID_REFRESH = 101;
constexpr int ID_ATTACH = 102;
constexpr int ID_DETACH = 103;
constexpr int ID_STATUS = 104;
constexpr int ID_LOG = 105;
constexpr int ID_QQ_GROUP = 106;
constexpr int ID_LANGUAGE_SYSTEM = 107;
constexpr int ID_LANGUAGE_ENGLISH = 108;
constexpr int ID_LANGUAGE_CHINESE = 109;
constexpr int ID_AUTO_INJECT = 110;
// The game runner the loader injects into on its own once its window has been up for a moment.
constexpr wchar_t auto_inject_process[] = L"vodka.exe";
constexpr ULONGLONG auto_inject_delay_ms = 8000;
#ifndef GTA6MASTER_VERSION
#define GTA6MASTER_VERSION "dev"
#endif
constexpr UINT TIMER_REFRESH = 1;
constexpr UINT WM_OPERATION_COMPLETE = WM_APP + 2;

HWND main_window{};
HWND target_list{};
HWND refresh_button{};
HWND attach_button{};
HWND detach_button{};
HWND status_text{};
HWND qq_group_text{};
HWND log_text{};
HMENU language_menu{};
Preference preference = Preference::System;
Language language = Language::English;
bool busy{};
bool attaching{};
std::atomic<bool> closing{};
std::atomic<bool> operation_finished{};
HMENU options_menu{};
bool auto_inject = true;
std::unordered_map<DWORD, ULONGLONG> game_first_seen;
std::unordered_set<DWORD> auto_inject_handled;

bool load_auto_inject() {
    DWORD value = 1, size = sizeof(value);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"AutoInject", RRF_RT_REG_DWORD, nullptr, &value, &size);
    return value != 0;
}

void save_auto_inject(bool enabled) {
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\gta6master", 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key,
            nullptr) != ERROR_SUCCESS) return;
    const DWORD value = enabled ? 1 : 0;
    RegSetValueExW(key, L"AutoInject", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
}

std::wstring window_title();
void begin_operation(bool attach);
std::thread operation_thread;

struct OperationResult {
    bool attach{};
    bool succeeded{};
    DWORD pid{};
    std::wstring details;
};

OperationResult completed_operation;
OperationResult last_operation;
std::mutex operation_mutex;

const wchar_t* text(Text key) {
    return i18n::wide(language, key);
}

std::wstring pid_message(Text key, DWORD pid) {
    return std::vformat(text(key), std::make_wformat_args(pid));
}

std::wstring module_path() {
    std::wstring path(32768, L'\0');
    const DWORD size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (size == 0 || size == path.size()) return {};
    path.resize(size);
    return path;
}

bool gta6master_loaded(DWORD pid) {
    HANDLE snapshot = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 8; ++attempt) {
        snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
        if (snapshot != INVALID_HANDLE_VALUE || GetLastError() != ERROR_BAD_LENGTH) break;
    }
    if (snapshot == INVALID_HANDLE_VALUE) return false;

    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool loaded = false;
    if (Module32FirstW(snapshot, &entry)) {
        do {
            if (CompareStringOrdinal(entry.szModule, -1, L"gta6master.dll", -1, TRUE) == CSTR_EQUAL) {
                loaded = true;
                break;
            }
        } while (Module32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return loaded;
}

std::wstring decode_output(const std::string& bytes) {
    if (bytes.empty()) return {};
    UINT code_page = CP_UTF8;
    int size = MultiByteToWideChar(code_page, MB_ERR_INVALID_CHARS, bytes.data(),
        static_cast<int>(bytes.size()), nullptr, 0);
    if (!size) {
        code_page = CP_ACP;
        size = MultiByteToWideChar(code_page, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    }
    if (!size) return L"(The helper returned text in an unknown encoding.)";
    std::wstring result(size, L'\0');
    MultiByteToWideChar(code_page, 0, bytes.data(), static_cast<int>(bytes.size()),
        result.data(), size);
    return result;
}

bool run_helper(bool attach, DWORD pid, std::wstring& details, DWORD& exit_code) {
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE read_pipe{};
    HANDLE write_pipe{};
    if (!CreatePipe(&read_pipe, &write_pipe, &security, 0)) {
        details = L"Cannot create a private helper pipe.";
        return false;
    }
    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);
    HANDLE null_input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (null_input == INVALID_HANDLE_VALUE) {
        CloseHandle(read_pipe);
        CloseHandle(write_pipe);
        details = L"Cannot open the null input stream.";
        return false;
    }

    const auto cli = std::filesystem::path(module_path()).parent_path() / L"gta6master-cli.exe";
    std::wstring command = L"\"" + cli.wstring() + L"\" " +
        (attach ? L"attach " : L"detach ") + std::to_wstring(pid);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    startup.wShowWindow = SW_HIDE;
    startup.hStdInput = null_input;
    startup.hStdOutput = write_pipe;
    startup.hStdError = write_pipe;
    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(cli.c_str(), command.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW, nullptr, cli.parent_path().c_str(), &startup, &process);
    CloseHandle(null_input);
    CloseHandle(write_pipe);
    if (!created) {
        const DWORD error = GetLastError();
        CloseHandle(read_pipe);
        details = L"Cannot start gta6master-cli.exe. Win32 error " + std::to_wstring(error) + L'.';
        return false;
    }

    std::string output;
    char buffer[1024];
    DWORD bytes_read{};
    while (ReadFile(read_pipe, buffer, sizeof(buffer), &bytes_read, nullptr) && bytes_read) {
        if (output.size() < 64000) output.append(buffer, bytes_read);
    }
    CloseHandle(read_pipe);
    WaitForSingleObject(process.hProcess, INFINITE);
    const BOOL has_exit_code = GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    details = decode_output(output);
    return has_exit_code && exit_code == 0;
}

DWORD selected_pid() {
    const int row = ListView_GetNextItem(target_list, -1, LVNI_SELECTED);
    if (row < 0) return 0;
    LVITEMW item{};
    item.mask = LVIF_PARAM;
    item.iItem = row;
    if (!ListView_GetItem(target_list, &item)) return 0;
    return static_cast<DWORD>(item.lParam);
}

void update_selection() {
    const DWORD pid = selected_pid();
    const bool loaded = pid && gta6master_loaded(pid);
    EnableWindow(attach_button, pid && !loaded && !busy);
    EnableWindow(detach_button, pid && loaded && !busy);
    if (busy) return;
    if (!pid) {
        SetWindowTextW(status_text, text(Text::SelectTarget));
    } else {
        SetWindowTextW(status_text,
            pid_message(loaded ? Text::SelectedLoaded : Text::SelectedNotLoaded, pid).c_str());
    }
}

void refresh_targets() {
    if (!target_list || busy) return;
    const DWORD previous_pid = selected_pid();
    ListView_DeleteAllItems(target_list);
    const auto targets = process_windows::find_targets();
    int row = 0;
    int restore_selection = -1;
    for (const auto& target : targets) {
        const auto pid_text = std::to_wstring(target.pid);
        const auto state_text = text(gta6master_loaded(target.pid) ? Text::Loaded : Text::NotLoaded);
        LVITEMW item{};
        item.mask = LVIF_TEXT | LVIF_PARAM;
        item.iItem = row;
        item.pszText = const_cast<wchar_t*>(pid_text.c_str());
        item.lParam = static_cast<LPARAM>(target.pid);
        if (ListView_InsertItem(target_list, &item) < 0) continue;
        ListView_SetItemText(target_list, row, 1, const_cast<wchar_t*>(target.process_name.c_str()));
        ListView_SetItemText(target_list, row, 2, const_cast<wchar_t*>(target.title.c_str()));
        ListView_SetItemText(target_list, row, 3, const_cast<wchar_t*>(state_text));
        if (target.pid == previous_pid) restore_selection = row;
        ++row;
    }
    // Inject into the game by itself once, when its window has been up long enough to finish loading.
    int auto_row = -1;
    if (auto_inject) {
        const auto now = GetTickCount64();
        int index = 0;
        for (const auto& target : targets) {
            std::wstring name = target.process_name;
            for (auto& c : name) c = static_cast<wchar_t>(towlower(c));
            if (name == auto_inject_process) {
                if (gta6master_loaded(target.pid)) {
                    auto_inject_handled.insert(target.pid); // Never re-inject after a manual unload.
                } else if (!auto_inject_handled.count(target.pid) && auto_row < 0) {
                    const auto first_seen = game_first_seen.try_emplace(target.pid, now).first->second;
                    if (now - first_seen >= auto_inject_delay_ms) auto_row = index;
                }
            }
            ++index;
        }
    }
    if (auto_row >= 0 && auto_row < row) restore_selection = auto_row;
    if (restore_selection < 0 && row > 0) restore_selection = 0;
    if (restore_selection >= 0) {
        ListView_SetItemState(target_list, restore_selection, LVIS_SELECTED | LVIS_FOCUSED,
            LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(target_list, restore_selection, FALSE);
    }
    update_selection();
    if (targets.empty()) SetWindowTextW(status_text, text(Text::NoTargets));
    if (auto_row >= 0 && auto_row < row) {
        auto_inject_handled.insert(targets[static_cast<std::size_t>(auto_row)].pid);
        begin_operation(true);
    }
}

void begin_operation(bool attach) {
    if (busy || operation_thread.joinable()) return;
    const DWORD pid = selected_pid();
    if (!pid) return;
    if (attach) {
        // Windows' own shell and settings windows and launchers are never the game. Loading
        // the trainer there does nothing useful and the menu keys then seem to do nothing.
        wchar_t process_name[MAX_PATH]{};
        const int row = ListView_GetNextItem(target_list, -1, LVNI_SELECTED);
        if (row >= 0) ListView_GetItemText(target_list, row, 1, process_name, MAX_PATH);
        if (process_name[0]) {
            std::wstring name = process_name;
            for (auto& c : name) c = static_cast<wchar_t>(towlower(c));
            const bool system_process = name == L"explorer.exe" || name == L"applicationframehost.exe" ||
                name == L"systemsettings.exe" || name == L"gta6master.exe" || name == L"gta6master-cli.exe";
            if (system_process || name.find(L"launcher") != std::wstring::npos) {
                SetWindowTextW(status_text, text(Text::AttachNotGame));
                return;
            }
        }
    }
    busy = true;
    attaching = attach;
    operation_finished.store(false);
    EnableWindow(refresh_button, FALSE);
    EnableWindow(attach_button, FALSE);
    EnableWindow(detach_button, FALSE);
    SetWindowTextW(status_text, text(attach ? Text::Attaching : Text::Detaching));
    operation_thread = std::thread([=] {
        OperationResult result{};
        result.attach = attach;
        result.pid = pid;
        DWORD exit_code{};
        result.succeeded = run_helper(attach, pid, result.details, exit_code);
        {
            std::lock_guard lock(operation_mutex);
            completed_operation = std::move(result);
        }
        operation_finished.store(true);
        if (!closing.load()) PostMessageW(main_window, WM_OPERATION_COMPLETE, 0, 0);
    });
}

std::wstring update_log() {
    if (!last_operation.pid) {
        SetWindowTextW(log_text, text(Text::AttachPrompt));
        return {};
    }
    const auto heading = last_operation.attach
        ? (last_operation.succeeded ? Text::AttachSucceeded : Text::AttachFailed)
        : (last_operation.succeeded ? Text::DetachSucceeded : Text::DetachFailed);
    auto message = pid_message(heading, last_operation.pid);
    if (!last_operation.details.empty()) message += L"\r\n" + last_operation.details;
    SetWindowTextW(log_text, message.c_str());
    return message;
}

void finish_operation() {
    if (!busy || !operation_thread.joinable()) return;
    if (operation_thread.joinable()) operation_thread.join();
    operation_finished.store(false);
    {
        std::lock_guard lock(operation_mutex);
        last_operation = std::move(completed_operation);
    }
    busy = false;
    EnableWindow(refresh_button, TRUE);
    const auto message = update_log();
    refresh_targets();
    SetWindowTextW(status_text, message.c_str());
}

void set_menu_label(HMENU menu, UINT item, bool by_position, Text key) {
    MENUITEMINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = MIIM_STRING;
    info.dwTypeData = const_cast<wchar_t*>(text(key));
    SetMenuItemInfoW(menu, item, by_position, &info);
}

std::wstring window_title() {
    std::wstring title = text(Text::AppTitle);
    const std::string version = GTA6MASTER_VERSION;
    title += L" (vehicle pictures build " + std::wstring(version.begin(), version.end()) + L")";
    return title;
}

void update_language_menu() {
    CheckMenuItem(options_menu, ID_AUTO_INJECT, MF_BYCOMMAND | (auto_inject ? MF_CHECKED : MF_UNCHECKED));
    set_menu_label(GetMenu(main_window), 1, true, Text::OptionsMenu);
    set_menu_label(options_menu, ID_AUTO_INJECT, false, Text::AutoInjectMenu);
    SetWindowTextW(main_window, window_title().c_str());
    const auto checked = preference == Preference::System ? ID_LANGUAGE_SYSTEM :
        preference == Preference::English ? ID_LANGUAGE_ENGLISH : ID_LANGUAGE_CHINESE;
    CheckMenuRadioItem(language_menu, ID_LANGUAGE_SYSTEM, ID_LANGUAGE_CHINESE, checked, MF_BYCOMMAND);
    set_menu_label(GetMenu(main_window), 0, true, Text::LanguageMenu);
    set_menu_label(language_menu, ID_LANGUAGE_SYSTEM, false, Text::FollowSystem);
    DrawMenuBar(main_window);
}

void change_language(Preference selected) {
    if (!i18n::save_preference(selected)) {
        MessageBoxW(main_window, text(Text::LanguageSaveFailed), text(Text::AppTitle), MB_OK | MB_ICONWARNING);
        return;
    }
    preference = selected;
    language = i18n::resolve(preference);
    update_language_menu();
    SetWindowTextW(refresh_button, text(Text::Refresh));
    SetWindowTextW(attach_button, text(Text::Attach));
    SetWindowTextW(detach_button, text(Text::Detach));
    SetWindowTextW(qq_group_text, text(Text::QqGroup));
    LVCOLUMNW column{};
    column.mask = LVCF_TEXT;
    column.pszText = const_cast<wchar_t*>(text(Text::TargetProcess));
    ListView_SetColumn(target_list, 1, &column);
    column.pszText = const_cast<wchar_t*>(text(Text::TargetWindow));
    ListView_SetColumn(target_list, 2, &column);
    column.pszText = const_cast<wchar_t*>(text(Text::TargetState));
    ListView_SetColumn(target_list, 3, &column);
    update_log();
    if (busy) {
        SetWindowTextW(status_text, text(attaching ? Text::Attaching : Text::Detaching));
    } else {
        refresh_targets();
    }
}

void layout(int width, int height) {
    constexpr int margin = 16;
    constexpr int button_height = 34;
    constexpr int row_gap = 10;
    const int list_height = std::max(150, height * 53 / 100);
    MoveWindow(target_list, margin, margin, std::max(300, width - margin * 2),
        list_height, TRUE);
    const int button_y = margin + list_height + row_gap;
    MoveWindow(refresh_button, margin, button_y, 110, button_height, TRUE);
    MoveWindow(attach_button, margin + 120, button_y, 130, button_height, TRUE);
    MoveWindow(detach_button, margin + 260, button_y, 130, button_height, TRUE);
    MoveWindow(status_text, margin, button_y + button_height + 10,
        std::max(300, width - margin * 2), 26, TRUE);
    MoveWindow(qq_group_text, margin, button_y + button_height + 36,
        std::max(300, width - margin * 2), 22, TRUE);
    const int log_y = button_y + button_height + 64;
    MoveWindow(log_text, margin, log_y, std::max(300, width - margin * 2),
        std::max(45, height - log_y - margin), TRUE);
}

HWND control(DWORD ex_style, const wchar_t* class_name, const wchar_t* text,
             DWORD style, int id) {
    return CreateWindowExW(ex_style, class_name, text, style, 0, 0, 0, 0,
        main_window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_CREATE: {
            main_window = window;
            target_list = control(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, ID_TARGETS);
            ListView_SetExtendedListViewStyle(target_list,
                LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);
            const wchar_t* headers[]{L"PID", text(Text::TargetProcess), text(Text::TargetWindow), text(Text::TargetState)};
            const int widths[]{90, 180, 390, 110};
            for (int i = 0; i < 4; ++i) {
                LVCOLUMNW column{};
                column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
                column.pszText = const_cast<wchar_t*>(headers[i]);
                column.cx = widths[i];
                column.iSubItem = i;
                ListView_InsertColumn(target_list, i, &column);
            }
            refresh_button = control(0, L"BUTTON", text(Text::Refresh), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, ID_REFRESH);
            attach_button = control(0, L"BUTTON", text(Text::Attach), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, ID_ATTACH);
            detach_button = control(0, L"BUTTON", text(Text::Detach), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, ID_DETACH);
            status_text = control(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT, ID_STATUS);
            qq_group_text = control(0, L"STATIC", text(Text::QqGroup), WS_CHILD | WS_VISIBLE | SS_LEFT, ID_QQ_GROUP);
            log_text = control(WS_EX_CLIENTEDGE, L"EDIT", text(Text::AttachPrompt),
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                ID_LOG);
            const HFONT font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
            for (HWND child : {target_list, refresh_button, attach_button, detach_button, status_text, qq_group_text, log_text}) {
                SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
            }
            update_language_menu();
            SetTimer(window, TIMER_REFRESH, 2500, nullptr);
            refresh_targets();
            return 0;
        }
        case WM_SIZE:
            if (target_list) layout(LOWORD(lparam), HIWORD(lparam));
            return 0;
        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
            info->ptMinTrackSize.x = 620;
            info->ptMinTrackSize.y = 410;
            return 0;
        }
        case WM_TIMER:
            if (wparam == TIMER_REFRESH) {
                if (operation_finished.load()) finish_operation();
                else refresh_targets();
            }
            return 0;
        case WM_NOTIFY: {
            const auto* notification = reinterpret_cast<NMHDR*>(lparam);
            if (notification->hwndFrom == target_list &&
                (notification->code == LVN_ITEMCHANGED || notification->code == NM_DBLCLK)) {
                if (notification->code == LVN_ITEMCHANGED) update_selection();
                else if (selected_pid() && !gta6master_loaded(selected_pid())) begin_operation(true);
            }
            return 0;
        }
        case WM_COMMAND:
            if (HIWORD(wparam) == BN_CLICKED) {
                switch (LOWORD(wparam)) {
                    case ID_REFRESH: refresh_targets(); return 0;
                    case ID_ATTACH: begin_operation(true); return 0;
                    case ID_DETACH: begin_operation(false); return 0;
                    case ID_LANGUAGE_SYSTEM: change_language(Preference::System); return 0;
                    case ID_LANGUAGE_ENGLISH: change_language(Preference::English); return 0;
                    case ID_LANGUAGE_CHINESE: change_language(Preference::SimplifiedChinese); return 0;
                    case ID_AUTO_INJECT:
                        auto_inject = !auto_inject;
                        save_auto_inject(auto_inject);
                        update_language_menu();
                        return 0;
                }
            }
            return 0;
        case WM_OPERATION_COMPLETE:
            finish_operation();
            return 0;
        case WM_CLOSE:
            closing.store(true);
            KillTimer(window, TIMER_REFRESH);
            if (operation_thread.joinable()) operation_thread.join();
            DestroyWindow(window);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&controls);

    WNDCLASSW window_class{};
    window_class.lpfnWndProc = window_proc;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    window_class.lpszClassName = L"gta6master.Loader";
    if (!RegisterClassW(&window_class)) return 1;

    preference = i18n::load_preference();
    language = i18n::resolve(preference);
    const HMENU menu_bar = CreateMenu();
    language_menu = CreatePopupMenu();
    if (!menu_bar || !language_menu ||
        !AppendMenuW(language_menu, MF_STRING, ID_LANGUAGE_SYSTEM, text(Text::FollowSystem)) ||
        !AppendMenuW(language_menu, MF_STRING, ID_LANGUAGE_ENGLISH, text(Text::English)) ||
        !AppendMenuW(language_menu, MF_STRING, ID_LANGUAGE_CHINESE, text(Text::SimplifiedChinese)) ||
        !AppendMenuW(menu_bar, MF_POPUP, reinterpret_cast<UINT_PTR>(language_menu), text(Text::LanguageMenu)) ||
        !(options_menu = CreatePopupMenu()) ||
        !AppendMenuW(options_menu, MF_STRING, ID_AUTO_INJECT, text(Text::AutoInjectMenu)) ||
        !AppendMenuW(menu_bar, MF_POPUP, reinterpret_cast<UINT_PTR>(options_menu), text(Text::OptionsMenu))) {
        if (language_menu) DestroyMenu(language_menu);
        if (menu_bar) DestroyMenu(menu_bar);
        return 1;
    }
    auto_inject = load_auto_inject();
    main_window = CreateWindowExW(0, window_class.lpszClassName,
        text(Text::AppTitle), WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 820, 580, nullptr, menu_bar, instance, nullptr);
    if (!main_window) {
        DestroyMenu(menu_bar);
        return 1;
    }
    ShowWindow(main_window, show);
    UpdateWindow(main_window);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return static_cast<int>(message.wParam);
}
