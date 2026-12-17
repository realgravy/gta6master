#include "ipc.hpp"
#include "process_windows.hpp"

#include <tlhelp32.h>
#include <charconv>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string_view>
#include <vector>

namespace {

using process_windows::Target;
using process_windows::find_targets;
using process_windows::process_path;

int error(std::wstring_view message, DWORD code = 0) {
    std::wcerr << message;
    if (code) std::wcerr << L" (Win32 " << code << L')';
    std::wcerr << L'\n';
    return 1;
}

std::filesystem::path module_path() {
    std::wstring path(32768, L'\0');
    const DWORD size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (size == 0 || size == path.size()) return {};
    path.resize(size);
    return std::filesystem::path(path).parent_path() / L"gta6master.dll";
}

enum class ModuleMatch { Name, Path };

std::optional<MODULEENTRY32W> find_module(DWORD pid, const wchar_t* identity,
                                          ModuleMatch match, DWORD& failure) {
    failure = 0;
    HANDLE snapshot = INVALID_HANDLE_VALUE;
    for (int retry = 0; retry < 8; ++retry) {
        snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
        if (snapshot != INVALID_HANDLE_VALUE || GetLastError() != ERROR_BAD_LENGTH) break;
    }
    Handle modules(snapshot);
    if (!modules) {
        failure = GetLastError();
        return std::nullopt;
    }

    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Module32FirstW(modules.value, &entry)) {
        do {
            const wchar_t* candidate = match == ModuleMatch::Name ? entry.szModule : entry.szExePath;
            if (CompareStringOrdinal(candidate, -1, identity, -1, TRUE) == CSTR_EQUAL) return entry;
        } while (Module32NextW(modules.value, &entry));
    }
    auto status = GetLastError();
    if (status != ERROR_NO_MORE_FILES) failure = status;
    return std::nullopt;
}

LPTHREAD_START_ROUTINE target_load_library(DWORD pid) {
    const HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    const auto proc = GetProcAddress(kernel, "LoadLibraryW");
    MEMORY_BASIC_INFORMATION region{};
    if (!proc || !VirtualQuery(reinterpret_cast<const void*>(proc), &region, sizeof(region))) return nullptr;

    // LoadLibraryW may be forwarded to another system DLL. Find the module
    // that actually owns the address before applying its RVA in the host.
    wchar_t owner_path[MAX_PATH]{};
    if (!GetModuleFileNameW(static_cast<HMODULE>(region.AllocationBase), owner_path, MAX_PATH)) {
        return nullptr;
    }
    const auto owner = std::filesystem::path(owner_path).filename().wstring();
    DWORD failure{};
    const auto remote_module = find_module(pid, owner.c_str(), ModuleMatch::Name, failure);
    if (!remote_module) return nullptr;
    const auto rva = reinterpret_cast<UINT_PTR>(proc) - reinterpret_cast<UINT_PTR>(region.AllocationBase);
    if (rva >= remote_module->modBaseSize) return nullptr;
    return reinterpret_cast<LPTHREAD_START_ROUTINE>(
        reinterpret_cast<UINT_PTR>(remote_module->modBaseAddr) + rva);
}

int attach(const Target& target) {
    constexpr DWORD access = PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
        PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ | SYNCHRONIZE;
    Handle process(OpenProcess(access, FALSE, target.pid));
    if (!process) return error(L"Cannot open the selected process", GetLastError());
    DWORD owner{};
    GetWindowThreadProcessId(target.window, &owner);
    if (owner != target.pid || process_path(process.value) != target.path) {
        return error(L"The selected process or window changed. Run list again.");
    }
    USHORT process_machine{}, native_machine{};
    if (!IsWow64Process2(process.value, &process_machine, &native_machine) ||
        process_machine != IMAGE_FILE_MACHINE_UNKNOWN || native_machine != IMAGE_FILE_MACHINE_AMD64) {
        return error(L"The selected process must be a native Windows x64 process.");
    }

    const auto path = module_path();
    std::error_code file_error;
    if (!std::filesystem::is_regular_file(path, file_error)) {
        return error(L"Place gta6master.dll beside gta6master.exe.");
    }
    DWORD failure{};
    if (find_module(target.pid, L"gta6master.dll", ModuleMatch::Name, failure)) {
        return error(L"gta6master.dll is already loaded. Detach it before loading again.");
    }
    if (failure) return error(L"Cannot enumerate the selected process's modules", failure);

    Handle map(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
        sizeof(Session), ipc_name(target.pid, L".state").c_str()));
    if (!map) return error(L"Cannot create the session", GetLastError());
    if (GetLastError() == ERROR_ALREADY_EXISTS) return error(L"A gta6master session already exists.");
    SessionView session(map.value, FILE_MAP_WRITE);
    if (!session.data) return error(L"Cannot map the session", GetLastError());
    session.data->game_window = reinterpret_cast<ULONG_PTR>(target.window);
    session.data->startup = static_cast<LONG>(Startup::Starting);

    Handle ready(CreateEventW(nullptr, TRUE, FALSE, ipc_name(target.pid, L".ready").c_str()));
    if (!ready || GetLastError() == ERROR_ALREADY_EXISTS) return error(L"Cannot create the ready event", GetLastError());
    Handle stop(CreateEventW(nullptr, TRUE, FALSE, ipc_name(target.pid, L".stop").c_str()));
    if (!stop || GetLastError() == ERROR_ALREADY_EXISTS) return error(L"Cannot create the stop event", GetLastError());

    const auto load = target_load_library(target.pid);
    if (!load) return error(L"Cannot locate the selected process's Windows DLL loader.");
    const SIZE_T bytes = (path.native().size() + 1) * sizeof(wchar_t);
    void* remote_path = VirtualAllocEx(process.value, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote_path) return error(L"Cannot allocate the DLL path", GetLastError());
    if (!WriteProcessMemory(process.value, remote_path, path.c_str(), bytes, nullptr)) {
        const auto code = GetLastError();
        VirtualFreeEx(process.value, remote_path, 0, MEM_RELEASE);
        return error(L"Cannot send the DLL path", code);
    }
    Handle thread(CreateRemoteThread(process.value, nullptr, 0, load, remote_path, 0, nullptr));
    if (!thread) {
        const auto code = GetLastError();
        VirtualFreeEx(process.value, remote_path, 0, MEM_RELEASE);
        return error(L"Cannot start the DLL loader in the selected process", code);
    }
    if (WaitForSingleObject(thread.value, 15000) != WAIT_OBJECT_0) {
        SetEvent(stop.value);
        return error(L"The DLL load did not finish. The path buffer remains valid until the process exits.");
    }
    VirtualFreeEx(process.value, remote_path, 0, MEM_RELEASE);

    HANDLE waiting[] = {ready.value, process.value};
    if (WaitForMultipleObjects(2, waiting, FALSE, 8000) != WAIT_OBJECT_0) {
        SetEvent(stop.value);
        return error(L"The DLL menu did not report a successful start.");
    }
    switch (static_cast<Startup>(session.data->startup)) {
        case Startup::Ready:
            std::wcout << L"Attached to PID " << target.pid << L". Focus the game and press Insert or Home.\n";
            return 0;
        case Startup::InvalidWindow:
            return error(L"The game window became unavailable.");
        case Startup::GraphicsError:
            return error(L"The DLL could not initialize its menu renderer.");
        default:
            return error(L"Unknown gta6master startup status.");
    }
}

int detach(DWORD pid) {
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
    if (!process) return error(L"Cannot open the selected process", GetLastError());
    const auto path = module_path();
    if (path.empty()) return error(L"Cannot determine the gta6master module path.");
    DWORD failure{};
    if (!find_module(pid, path.c_str(), ModuleMatch::Path, failure)) {
        return error(L"The matching gta6master.dll is not loaded", failure);
    }
    Handle stop(OpenEventW(EVENT_MODIFY_STATE, FALSE, ipc_name(pid, L".stop").c_str()));
    if (!stop || !SetEvent(stop.value)) return error(L"Cannot request gta6master shutdown", GetLastError());
    for (int attempt = 0; attempt < 100; ++attempt) {
        if (WaitForSingleObject(process.value, 50) == WAIT_OBJECT_0 ||
            (!find_module(pid, path.c_str(), ModuleMatch::Path, failure) && !failure)) {
            std::wcout << L"Detached from PID " << pid << L".\n";
            return 0;
        }
    }
    return error(L"The process did not confirm DLL unload.");
}

std::optional<DWORD> parse_pid(std::wstring_view arg) {
    if (arg.empty() || arg.size() > 10) return std::nullopt;
    char digits[10]{};
    for (size_t i = 0; i < arg.size(); ++i) {
        if (arg[i] < L'0' || arg[i] > L'9') return std::nullopt;
        digits[i] = static_cast<char>(arg[i]);
    }
    DWORD pid{};
    const auto result = std::from_chars(digits, digits + arg.size(), pid);
    if (result.ec != std::errc{} || pid == 0) return std::nullopt;
    return pid;
}

void print_targets(const std::vector<Target>& targets) {
    for (const auto& target : targets) {
        std::wcout << target.pid << L"  " << target.process_name << L"  " << target.title
            << L"  [" << target.path << L"]\n";
    }
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    const auto command = argc >= 2 ? std::wstring_view(argv[1]) : L"list";
    if (command == L"detach" && argc == 3) {
        const auto pid = parse_pid(argv[2]);
        return pid ? detach(*pid) : error(L"Invalid PID.");
    }
    if (command == L"list" && argc <= 2) {
        const auto targets = find_targets();
        if (targets.empty()) std::wcout << L"No visible native Windows x64 process windows found.\n";
        print_targets(targets);
        return 0;
    }
    if (command == L"attach" && argc <= 3) {
        const auto targets = find_targets();
        if (argc == 3) {
            const auto pid = parse_pid(argv[2]);
            for (const auto& target : targets) {
                if (pid == target.pid) return attach(target);
            }
            return error(L"No visible compatible process window for that PID. Run list.");
        }
        if (targets.size() == 1) return attach(targets.front());
        print_targets(targets);
        return error(L"Select a PID from the process list.");
    }
    return error(L"Usage: gta6master-cli [list | attach [PID] | detach PID]");
}
