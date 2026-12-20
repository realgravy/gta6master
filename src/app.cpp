#include "ipc.hpp"
#include "game_features.hpp"
#include "i18n.hpp"
#include "logger.hpp"
#include "lua_scripts.hpp"
#include "native_invoker.hpp"
#include "world_features.hpp"
#include "trainer_features.hpp"
#include "player_progress.hpp"
#include "vehicle_spawn.hpp"
#include "focus_lock.hpp"
#include "vehicle_pictures.hpp"

#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <optional>
#include <set>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>
#include <thread>
#include <utility>
#if defined(GTA6MASTER_TESTING)
#include <atomic>
#endif

#include <imgui.h>
#include <backends/imgui_impl_dx11.h>
#include <backends/imgui_impl_win32.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {

using Microsoft::WRL::ComPtr;
using i18n::Text;

struct WeaponPreset {
    std::uint32_t key;
    const char* name;
    int category;
};

constexpr WeaponPreset weapon_presets[]{
#include "weapon_catalog.inc"
};

struct VehicleShopLabel {
    std::uint32_t id;
    const char* group;
    const char* name;
};
struct VehiclePartLabel {
    std::uint32_t id;
    const char* name;
};
constexpr VehicleShopLabel vehicle_shop_labels[]{
#include "vehicle_shop_slots.inc"
};
constexpr VehiclePartLabel vehicle_part_labels[]{
#include "vehicle_shop_parts.inc"
};
constexpr const char* vehicle_shop_groups[]{
    "Performance", "Body", "Wheels & Tires", "Paint & Wraps", "Lights",
    "Windows & Interior", "Police & Emergency", "Plates", "Advanced", "Other"
};

std::string shop_part_name(std::uint32_t id) {
    if (!id) return "None";
    const auto part = std::lower_bound(std::begin(vehicle_part_labels), std::end(vehicle_part_labels), id,
        [](const VehiclePartLabel& label, std::uint32_t value) { return label.id < value; });
    if (part != std::end(vehicle_part_labels) && part->id == id) return part->name;
    char label[24]{};
    std::snprintf(label, sizeof(label), "Part %08X", static_cast<unsigned>(id));
    return label;
}

void save_preference(const wchar_t* name, DWORD value);

// Saved preferences of the Current Vehicle tab, loaded with the menu's other preferences.
bool shop_sort_descending{};
bool shop_hide_unavailable{};

// Sections of the tab: 0 is Paint Color, then vehicle_shop_groups in order. Saved by number, so
// only append to that list.
constexpr std::size_t shop_section_count = 1 + std::size(vehicle_shop_groups);
std::vector<std::uint8_t> shop_section_order; // Empty until the user drags a section.

const char* shop_section_name(std::uint8_t section) {
    return section ? vehicle_shop_groups[section - 1] : "Paint Color";
}

bool valid_section_order(const std::vector<std::uint8_t>& order) {
    if (order.size() != shop_section_count) return false;
    for (std::size_t section = 0; section < shop_section_count; ++section)
        if (std::find(order.begin(), order.end(), section) == order.end()) return false;
    return true;
}

void save_section_order() {
    const auto result = shop_section_order.empty() ?
        RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"VehicleShopSectionOrder") :
        RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"VehicleShopSectionOrder", REG_BINARY,
            shop_section_order.data(), static_cast<DWORD>(shop_section_order.size()));
    if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND)
        gta6master_log::write("Could not save the Current Vehicle section order.");
}

void load_section_order() {
    std::vector<std::uint8_t> order(shop_section_count);
    auto size = static_cast<DWORD>(order.size());
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"VehicleShopSectionOrder", RRF_RT_REG_BINARY,
            nullptr, order.data(), &size) != ERROR_SUCCESS) return;
    order.resize(size);
    if (valid_section_order(order)) shop_section_order = std::move(order);
}

struct SectionMove { int from{-1}, to{-1}; };

// A header that can be dragged onto another one to take its place.
bool draw_section_header(const char* name, int position, ImGuiTreeNodeFlags flags, SectionMove& move) {
    const bool open = ImGui::CollapsingHeader(name, flags);
    if (ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload("shop_section", &position, sizeof(position));
        ImGui::Text("Move %s", name);
        ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* payload = ImGui::AcceptDragDropPayload("shop_section"))
            move = {*static_cast<const int*>(payload->Data), position};
        ImGui::EndDragDropTarget();
    }
    return open;
}

void move_section(std::vector<std::uint8_t>& order, SectionMove move) {
    const auto section = order[move.from];
    order.erase(order.begin() + move.from);
    order.insert(order.begin() + move.to, section);
}

// Case-insensitive, and numbers compare by value so "Paint 9" comes before "Paint 10".
bool name_less(std::string_view a, std::string_view b) {
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    std::size_t i{}, j{};
    while (i < a.size() && j < b.size()) {
        if (digit(a[i]) && digit(b[j])) {
            while (i < a.size() && a[i] == '0') ++i;
            while (j < b.size() && b[j] == '0') ++j;
            auto i_end = i, j_end = j;
            while (i_end < a.size() && digit(a[i_end])) ++i_end;
            while (j_end < b.size() && digit(b[j_end])) ++j_end;
            if (i_end - i != j_end - j) return i_end - i < j_end - j;
            if (const int order = a.substr(i, i_end - i).compare(b.substr(j, j_end - j))) return order < 0;
            i = i_end;
            j = j_end;
            continue;
        }
        const auto left = static_cast<unsigned char>(lower(a[i++]));
        const auto right = static_cast<unsigned char>(lower(b[j++]));
        if (left != right) return left < right;
    }
    return a.size() - i < b.size() - j;
}

bool shop_name_before(std::string_view a, std::string_view b) {
    return shop_sort_descending ? name_less(b, a) : name_less(a, b);
}

void draw_shop_sort_button() {
    if (ImGui::ArrowButton("##sort", shop_sort_descending ? ImGuiDir_Up : ImGuiDir_Down)) {
        shop_sort_descending = !shop_sort_descending;
        save_preference(L"VehicleShopSortDescending", shop_sort_descending);
    }
    ImGui::SetItemTooltip("%s", shop_sort_descending ? "Sorted Z to A. Click for A to Z." :
        "Sorted A to Z. Click for Z to A.");
    ImGui::SameLine();
    ImGui::TextUnformatted(shop_sort_descending ? "Descending" : "Ascending");
}

bool shop_slot_available(const trainer_features::ShopSlot* slot) {
    return slot && slot->readable && !slot->parts.empty();
}

void draw_vehicle_shop_slot(std::uint32_t id, const char* name, const trainer_features::ShopSlot* slot,
                            bool busy, std::uint32_t& selected_slot, std::uint32_t& selected_part) {
    ImGui::PushID(static_cast<int>(id));
    if (!shop_slot_available(slot)) {
        ImGui::TextDisabled("%s (%s)", name, slot && !slot->readable ? "unreadable" : "unavailable");
    } else if (ImGui::TreeNode(name)) {
        ImGui::Text("Fitted: %s", shop_part_name(slot->fitted).c_str());
        ImGui::BeginDisabled(busy);
        const auto current = selected_slot == id ? selected_part : slot->fitted;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.55f); // Leaves room for the sort label.
        if (ImGui::BeginCombo("Part", shop_part_name(current).c_str(), ImGuiComboFlags_HeightLarge)) {
            if (ImGui::Selectable("None", current == 0)) {
                selected_slot = id;
                selected_part = 0;
            }
            std::vector<std::pair<std::string, const trainer_features::ShopPart*>> parts;
            parts.reserve(slot->parts.size());
            for (const auto& part : slot->parts) parts.emplace_back(shop_part_name(part.id), &part);
            std::stable_sort(parts.begin(), parts.end(),
                [](const auto& a, const auto& b) { return shop_name_before(a.first, b.first); });
            for (const auto& [part_name, entry] : parts) {
                const auto& part = *entry;
                ImGui::PushID(static_cast<int>(part.id));
                if (part.rgb) {
                    const auto rgb = *part.rgb;
                    ImGui::ColorButton("##swatch", ImVec4(((rgb >> 16) & 255) / 255.0f,
                        ((rgb >> 8) & 255) / 255.0f, (rgb & 255) / 255.0f, 1.0f),
                        ImGuiColorEditFlags_NoTooltip, ImVec2(ImGui::GetFontSize(), ImGui::GetFontSize()));
                    ImGui::SameLine();
                }
                if (ImGui::Selectable(part_name.c_str(), current == part.id)) {
                    selected_slot = id;
                    selected_part = part.id;
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        draw_shop_sort_button();
        ImGui::BeginDisabled(selected_slot != id || selected_part == slot->fitted);
        const bool removing = selected_slot == id && selected_part == 0;
        if (ImGui::Button(removing ? "Remove Part###fit" : "Fit Part###fit") && trainer_features::fit_vehicle_shop_part(id, selected_part)) {
            selected_slot = 0;
            selected_part = 0;
        }
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::TreePop();
    }
    ImGui::PopID();
}

const trainer_features::PaintColor* nearest_paint(const std::vector<trainer_features::PaintColor>& paints,
                                                  std::uint32_t slot, const float (&color)[3]) {
    const trainer_features::PaintColor* best{};
    float best_distance{};
    for (const auto& paint : paints) {
        if (paint.slot != slot) continue;
        float distance{};
        for (int i = 0; i < 3; ++i) {
            const float delta = ((paint.rgb >> (16 - 8 * i)) & 255) / 255.0f - color[i];
            distance += delta * delta;
        }
        if (!best || distance < best_distance) {
            best = &paint;
            best_distance = distance;
        }
    }
    return best;
}

void draw_paint_color(const char* name, const std::vector<trainer_features::PaintColor>& paints,
                      std::uint32_t slot, std::uint32_t fallback_slot, float (&color)[3], bool busy) {
    ImGui::PushID(name);
    ImGui::ColorEdit3(name, color, ImGuiColorEditFlags_PickerHueWheel);
    const auto* paint = nearest_paint(paints, slot, color);
    if (!paint && fallback_slot) paint = nearest_paint(paints, fallback_slot, color);
    if (paint) {
        const auto rgb = paint->rgb;
        ImGui::ColorButton("##match", ImVec4(((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f,
            (rgb & 255) / 255.0f, 1.0f), ImGuiColorEditFlags_NoTooltip);
        ImGui::SameLine();
        ImGui::Text("Closest game paint: %s", shop_part_name(paint->id).c_str());
        ImGui::SameLine();
        ImGui::BeginDisabled(busy);
        if (ImGui::Button("Apply Color")) trainer_features::fit_vehicle_paint(*paint);
        ImGui::EndDisabled();
    } else {
        ImGui::TextDisabled("The game has no paint for this.");
    }
    ImGui::PopID();
}

void draw_paint_colors(bool busy) {
    static float primary[3]{0.78f, 0.08f, 0.08f}, secondary[3]{0.05f, 0.05f, 0.06f};

    const auto paints = trainer_features::vehicle_paint_colors();
    if (!paints) ImGui::TextUnformatted("Loading the game's paints...");
    else if (paints->empty()) ImGui::TextWrapped("The game's paint list could not be read. See the Logs tab.");
    else {
        draw_paint_color("Primary", *paints, trainer_features::primary_paint_slot, 0, primary, busy);
        draw_paint_color("Secondary", *paints, trainer_features::secondary_paint_slot,
            trainer_features::secondary_paint_slot_alt, secondary, busy);
    }
}

ImFont* bold_font{}; // Null if Windows has no Segoe UI Bold; the status then only changes color and size.

void draw_shop_status(const char* message, trainer_features::ShopOutcome outcome) {
    using trainer_features::ShopOutcome;
    if (outcome == ShopOutcome::Info) {
        ImGui::TextWrapped("%s", message);
        return;
    }
    ImGui::PushFont(bold_font, ImGui::GetStyle().FontSizeBase * 1.15f);
    ImGui::PushStyleColor(ImGuiCol_Text, outcome == ShopOutcome::Success ?
        ImVec4(0.35f, 0.90f, 0.45f, 1.0f) : ImVec4(1.0f, 0.84f, 0.20f, 1.0f));
    ImGui::TextWrapped("%s", message);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

void draw_vehicle_shop_tab() {
    static std::uint32_t selected_slot{}, selected_part{};
    static bool could_not_queue{};
    const auto shop = trainer_features::vehicle_shop_snapshot();
    const bool busy = trainer_features::vehicle_shop_busy();
    ImGui::BeginDisabled(busy);
    if (ImGui::Button("Read Current Vehicle")) {
        could_not_queue = !trainer_features::read_vehicle_shop();
        selected_slot = 0;
        selected_part = 0;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Checkbox("Hide unavailable", &shop_hide_unavailable))
        save_preference(L"VehicleShopHideUnavailable", shop_hide_unavailable);
    ImGui::SameLine();
    draw_shop_sort_button();
    if (!shop_section_order.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Reset Order")) {
            shop_section_order.clear();
            save_section_order();
        }
        ImGui::SetItemTooltip("Puts the categories back in alphabetical order.");
    }
    if (busy) ImGui::TextUnformatted("Waiting for the game...");
    else if (could_not_queue) draw_shop_status("The request could not be queued. Wait until the game is ready and try again.",
        trainer_features::ShopOutcome::Warning);
    else if (shop) draw_shop_status(shop->status.c_str(), shop->outcome);
    else ImGui::TextWrapped("Sit in a vehicle and read it to see its compatible shop parts.");
    if (!shop || shop->slots.empty()) return;
    const auto name = vehicle_spawn::model_name(shop->model);
    if (name.empty()) ImGui::Text("Vehicle model: %llX", static_cast<unsigned long long>(shop->model));
    else ImGui::TextUnformatted(name.c_str());
    ImGui::BeginChild("##vehicle_shop");
    const auto find_label = [](std::uint32_t id) {
        return std::find_if(std::begin(vehicle_shop_labels), std::end(vehicle_shop_labels),
            [id](const VehicleShopLabel& label) { return label.id == id; });
    };
    auto order = shop_section_order;
    if (order.empty()) {
        // Paint Color first, "Other" last, the rest by name.
        for (std::size_t section = 0; section < shop_section_count; ++section)
            order.push_back(static_cast<std::uint8_t>(section));
        std::stable_sort(order.begin() + 1, order.end(), [](std::uint8_t a, std::uint8_t b) {
            const std::string_view left = shop_section_name(a), right = shop_section_name(b);
            return left == "Other" || right == "Other" ? left != "Other" && right == "Other" :
                shop_name_before(left, right);
        });
    }
    SectionMove move;
    struct Row { std::uint32_t id; std::string name; const trainer_features::ShopSlot* slot; };
    for (int position = 0; position < static_cast<int>(order.size()); ++position) {
        const auto* group = shop_section_name(order[position]);
        if (!order[position]) {
            if (draw_section_header(group, position, ImGuiTreeNodeFlags_DefaultOpen, move)) draw_paint_colors(busy);
            continue;
        }
        // With unavailable slots hidden, a group that has nothing left to show goes too.
        if (shop_hide_unavailable && std::none_of(shop->slots.begin(), shop->slots.end(),
                [&](const trainer_features::ShopSlot& slot) {
                    const auto label = find_label(slot.id);
                    return shop_slot_available(&slot) &&
                        std::string_view(label == std::end(vehicle_shop_labels) ? "Other" : label->group) == group;
                })) continue;
        if (!draw_section_header(group, position, 0, move)) continue;
        std::vector<Row> rows;
        for (const auto& label : vehicle_shop_labels) {
            if (std::string_view(label.group) != group) continue;
            const auto found = std::find_if(shop->slots.begin(), shop->slots.end(),
                [&label](const trainer_features::ShopSlot& entry) { return entry.id == label.id; });
            const auto* slot = found == shop->slots.end() ? nullptr : &*found;
            if (shop_hide_unavailable && !shop_slot_available(slot)) continue;
            rows.push_back({label.id, label.name, slot});
        }
        for (const auto& slot : shop->slots) {
            if (std::string_view(group) != "Other") break;
            if (find_label(slot.id) != std::end(vehicle_shop_labels)) continue;
            if (shop_hide_unavailable && !shop_slot_available(&slot)) continue;
            char name[24]{};
            std::snprintf(name, sizeof(name), "Slot %08X", static_cast<unsigned>(slot.id));
            rows.push_back({slot.id, name, &slot});
        }
        std::stable_sort(rows.begin(), rows.end(),
            [](const Row& a, const Row& b) { return shop_name_before(a.name, b.name); });
        for (const auto& row : rows)
            draw_vehicle_shop_slot(row.id, row.name.c_str(), row.slot, busy, selected_slot, selected_part);
    }
    if (move.from >= 0 && move.from != move.to) {
        move_section(order, move);
        shop_section_order = order;
        save_section_order();
    }
    ImGui::EndChild();
}

constexpr const char* weapon_categories[][2]{
    {"Pistols", "手枪"}, {"Revolvers", "左轮手枪"}, {"Submachine Guns", "冲锋枪"},
    {"Shotguns", "霰弹枪"}, {"Assault Rifles", "突击步枪"}, {"Tactical Rifles", "战术步枪"},
    {"Sniper Rifles", "狙击步枪"}, {"Machine Guns", "机枪"}, {"Launchers", "发射器"},
    {"Explosives", "爆炸物"}, {"Special", "特殊武器"}, {"Melee", "近战武器"},
    {"Sports", "运动装备"}, {"Equipment", "装备"},
};
constexpr int weapon_explosive_category = 9;
constexpr UINT menu_hotkey_options[]{VK_INSERT, VK_F5, VK_HOME, VK_F6, VK_F7, VK_F8, VK_F9, VK_F10, VK_END, VK_DELETE};
constexpr const char* menu_hotkey_names[]{"Insert", "F5", "Home", "F6", "F7", "F8", "F9", "F10", "End", "Delete"};

std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, result.data(), size, nullptr, nullptr);
    result.resize(static_cast<std::size_t>(size - 1));
    return result;
}

void save_preference(const wchar_t* name, DWORD value) {
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\gta6master", 0, nullptr, 0,
            KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
        gta6master_log::write("Could not save preference " + utf8(name) + ".");
        return;
    }
    const auto result = RegSetValueExW(key, name, 0, REG_DWORD,
        reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
    if (result != ERROR_SUCCESS)
        gta6master_log::write("Could not save preference " + utf8(name) + ".");
}

bool menu_drag_finished{}; // Menu thread only: set when the user lets go of the dragged window.

// While the menu is open, Esc belongs to the menu. Games can read the keyboard without having
// focus, so the key is taken before it reaches the game. Menu thread only: Windows runs the
// callback on the thread that installed the hook, while that thread pumps messages.
class EscapeGuard {
public:
    ~EscapeGuard() { set_active(false, nullptr, nullptr); }
    void set_active(bool active, HWND menu, HWND game) {
        menu_ = menu;
        game_ = game;
        if (active == (hook_ != nullptr)) return;
        if (!active) {
            UnhookWindowsHookEx(hook_);
            hook_ = nullptr;
            down_ = released_ = false;
            return;
        }
        if (failed_) return;
        HMODULE module{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&EscapeGuard::callback), &module);
        hook_ = SetWindowsHookExW(WH_KEYBOARD_LL, &EscapeGuard::callback, module, 0);
        if (!hook_) {
            failed_ = true;
            gta6master_log::write("Could not reserve Esc for the menu. The game may also react to it.");
        }
    }
    // True once after a full press and release was kept from the game.
    bool take_release() { return std::exchange(released_, false); }

private:
    static LRESULT CALLBACK callback(int code, WPARAM message, LPARAM data) {
        const auto* key = reinterpret_cast<const KBDLLHOOKSTRUCT*>(data);
        if (code == HC_ACTION && key->vkCode == VK_ESCAPE) {
            if (message == WM_KEYUP || message == WM_SYSKEYUP) {
                if (down_) {
                    down_ = false;
                    released_ = true;
                    return 1;
                }
            } else {
                // Leave Alt+Esc, Ctrl+Esc and Esc in other programs alone.
                const auto foreground = GetForegroundWindow();
                if (down_ || ((foreground == menu_ || foreground == game_) &&
                        !(key->flags & LLKHF_ALTDOWN) && !(GetAsyncKeyState(VK_CONTROL) & 0x8000))) {
                    down_ = true;
                    return 1;
                }
            }
        }
        return CallNextHookEx(nullptr, code, message, data);
    }
    static inline HHOOK hook_{};
    static inline HWND menu_{}, game_{};
    static inline bool down_{}, released_{}, failed_{};
};

#if defined(GTA6MASTER_TESTING)
std::atomic<bool> test_visibility_override{};
#endif

LRESULT CALLBACK menu_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
#if defined(GTA6MASTER_TESTING)
    // Let the desktop smoke test toggle visibility without stealing the user's focus.
    if (message == WM_APP + 1) {
        const bool visible = !test_visibility_override.load();
        test_visibility_override.store(visible);
        ShowWindow(window, visible ? SW_SHOW : SW_HIDE);
        lua_scripts::emit_event(visible ? "menu.open" : "menu.close");
        return 0;
    }
#endif
    if (message == WM_NCHITTEST && GetPropW(window, L"gta6master.speedometer.overlay"))
        return HTTRANSPARENT;
    if (message == WM_NCHITTEST) {
        const LRESULT hit = DefWindowProcW(window, message, wparam, lparam);
        if (hit != HTCLIENT) return hit;
        POINT point{
            static_cast<short>(LOWORD(lparam)),
            static_cast<short>(HIWORD(lparam)),
        };
        if (!ScreenToClient(window, &point)) return hit;
        const int drag_height = MulDiv(48, static_cast<int>(GetDpiForWindow(window)),
            USER_DEFAULT_SCREEN_DPI);
        if (point.y >= 0 && point.y < drag_height) return HTCAPTION;
        return hit;
    }
    if (message == WM_SYSCOMMAND && (wparam & 0xfff0) == SC_KEYMENU) return 0;
    if (message == WM_EXITSIZEMOVE) menu_drag_finished = true;
    if (message == WM_CLOSE) {
        ShowWindow(window, SW_HIDE);
        return 0;
    }
    if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(window, message, wparam, lparam)) {
        return 1;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

class Menu {
public:
    explicit Menu(HINSTANCE instance) : instance_(instance) {}
    ~Menu() {
        trainer_features::set_menu_window(nullptr);
        pictures_.shutdown();
        if (dx11_ready_) ImGui_ImplDX11_Shutdown();
        if (win32_ready_) ImGui_ImplWin32_Shutdown();
        if (context_) ImGui::DestroyContext(context_);
        if (device_context_) device_context_->ClearState();
        if (window_) DestroyWindow(window_);
        if (class_registered_) UnregisterClassW(gta6master_window_class, instance_);
    }

    bool initialize(HWND game) {
        game_ = game;
        WNDCLASSW cls{};
        cls.lpfnWndProc = menu_proc;
        cls.hInstance = instance_;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.lpszClassName = gta6master_window_class;
        class_registered_ = RegisterClassW(&cls) != 0;
        if (!class_registered_) return false;

        dpi_scale_ = static_cast<float>(GetDpiForWindow(game)) / USER_DEFAULT_SCREEN_DPI;
        if (dpi_scale_ <= 0) dpi_scale_ = 1.0f;
        width_ = std::min(static_cast<int>(840 * dpi_scale_),
            static_cast<int>(GetSystemMetrics(SM_CXSCREEN) * 0.72f));
        height_ = std::min(static_cast<int>(780 * dpi_scale_),
            static_cast<int>(GetSystemMetrics(SM_CYSCREEN) * 0.84f));
        load_preferences();
        window_ = CreateWindowExW(WS_EX_TOOLWINDOW, gta6master_window_class,
            i18n::wide(language_, Text::AppTitle),
            WS_POPUP, 0, 0, width_, height_, game, nullptr, instance_, nullptr);
        if (!window_) return false;

        DXGI_SWAP_CHAIN_DESC desc{};
        desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.OutputWindow = window_;
        desc.Windowed = TRUE;
        desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        HRESULT result = create_device(D3D_DRIVER_TYPE_HARDWARE, desc);
        if (FAILED(result)) result = create_device(D3D_DRIVER_TYPE_WARP, desc);
        if (FAILED(result)) return false;

        ComPtr<ID3D11Texture2D> buffer;
        if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&buffer))) ||
            FAILED(device_->CreateRenderTargetView(buffer.Get(), nullptr, &target_))) return false;
        buffer_width_ = width_;
        buffer_height_ = height_;
        ComPtr<IDXGIFactory> factory;
        if (SUCCEEDED(swap_chain_->GetParent(IID_PPV_ARGS(&factory)))) {
            factory->MakeWindowAssociation(window_, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
        }

        IMGUI_CHECKVERSION();
        context_ = ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        std::wstring windows_directory(MAX_PATH, L'\0');
        const UINT windows_directory_length = GetWindowsDirectoryW(
            windows_directory.data(), static_cast<UINT>(windows_directory.size()));
        if (windows_directory_length > 0 && windows_directory_length < windows_directory.size()) {
            windows_directory.resize(windows_directory_length);
            ImFontConfig font_config{};
            font_config.Flags |= ImFontFlags_NoLoadError;
            for (const auto* file : {L"msyh.ttc", L"simsun.ttc"}) {
                const auto font_path = utf8(windows_directory + L"\\Fonts\\" + file);
                if (io.Fonts->AddFontFromFileTTF(font_path.c_str(), 16.0f, &font_config)) {
                    chinese_font_available_ = true;
                    gta6master_log::write("Loaded menu font: " + utf8(file));
                    break;
                }
            }
        }
        if (!chinese_font_available_) {
            gta6master_log::write("No Chinese menu font was found. ImGui will use its default font and English labels.");
        }
        if (windows_directory_length > 0 && windows_directory_length == windows_directory.size()) {
            if (io.Fonts->Fonts.empty()) io.Fonts->AddFontDefault(); // The first font is the menu's default.
            ImFontConfig bold_config{};
            bold_config.Flags |= ImFontFlags_NoLoadError;
            bold_font = io.Fonts->AddFontFromFileTTF(utf8(windows_directory + L"\\Fonts\\segoeuib.ttf").c_str(),
                16.0f, &bold_config);
        }
        refresh_language();
        ImGui::StyleColorsDark();
        auto& style = ImGui::GetStyle();
        style.FontScaleDpi = dpi_scale_;
        style.FontSizeBase = 16.0f;
        style.WindowPadding = ImVec2(20, 16);
        style.ItemSpacing = ImVec2(10, 9);
        style.ItemInnerSpacing = ImVec2(8, 6);
        style.FramePadding = ImVec2(11, 7);
        style.IndentSpacing = 18;
        style.ScrollbarSize = 12;
        style.GrabMinSize = 12;
        style.FrameRounding = 6;
        style.WindowRounding = 12;
        style.ChildRounding = 8;
        style.PopupRounding = 7;
        style.ScrollbarRounding = 8;
        style.GrabRounding = 6;
        style.TabRounding = 6;
        style.WindowBorderSize = 1;
        style.ChildBorderSize = 1;
        style.FrameBorderSize = 0;
        style.Colors[ImGuiCol_Text] = ImVec4(0.91f, 0.94f, 0.98f, 1.0f);
        style.Colors[ImGuiCol_TextDisabled] = ImVec4(0.48f, 0.54f, 0.63f, 1.0f);
        style.Colors[ImGuiCol_WindowBg] = ImVec4(0.055f, 0.067f, 0.086f, 1.0f);
        style.Colors[ImGuiCol_ChildBg] = ImVec4(0.071f, 0.086f, 0.110f, 1.0f);
        style.Colors[ImGuiCol_PopupBg] = ImVec4(0.086f, 0.102f, 0.129f, 0.98f);
        style.Colors[ImGuiCol_Border] = ImVec4(0.17f, 0.21f, 0.27f, 0.75f);
        style.Colors[ImGuiCol_Separator] = ImVec4(0.18f, 0.23f, 0.30f, 0.85f);
        style.Colors[ImGuiCol_FrameBg] = ImVec4(0.11f, 0.14f, 0.18f, 1.0f);
        style.Colors[ImGuiCol_FrameBgHovered] = ImVec4(0.15f, 0.20f, 0.26f, 1.0f);
        style.Colors[ImGuiCol_FrameBgActive] = ImVec4(0.17f, 0.24f, 0.31f, 1.0f);
        style.Colors[ImGuiCol_Button] = ImVec4(0.12f, 0.18f, 0.24f, 1.0f);
        style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.17f, 0.27f, 0.35f, 1.0f);
        style.Colors[ImGuiCol_ButtonActive] = ImVec4(0.20f, 0.34f, 0.42f, 1.0f);
        style.Colors[ImGuiCol_Header] = ImVec4(0.11f, 0.18f, 0.24f, 1.0f);
        style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.15f, 0.25f, 0.32f, 1.0f);
        style.Colors[ImGuiCol_HeaderActive] = ImVec4(0.17f, 0.29f, 0.36f, 1.0f);
        style.Colors[ImGuiCol_Tab] = ImVec4(0.08f, 0.11f, 0.15f, 1.0f);
        style.Colors[ImGuiCol_TabHovered] = ImVec4(0.15f, 0.25f, 0.32f, 1.0f);
        style.Colors[ImGuiCol_TabSelected] = ImVec4(0.13f, 0.22f, 0.29f, 1.0f);
        style.Colors[ImGuiCol_TabDimmed] = ImVec4(0.07f, 0.09f, 0.12f, 1.0f);
        style.Colors[ImGuiCol_TabDimmedSelected] = ImVec4(0.10f, 0.16f, 0.21f, 1.0f);
        style.Colors[ImGuiCol_TabSelectedOverline] = ImVec4(0.28f, 0.77f, 0.82f, 1.0f);
        style.Colors[ImGuiCol_CheckMark] = ImVec4(0.31f, 0.82f, 0.84f, 1.0f);
        style.Colors[ImGuiCol_SliderGrab] = ImVec4(0.28f, 0.68f, 0.75f, 1.0f);
        style.Colors[ImGuiCol_SliderGrabActive] = ImVec4(0.42f, 0.83f, 0.86f, 1.0f);
        style.Colors[ImGuiCol_NavHighlight] = ImVec4(0.28f, 0.77f, 0.82f, 0.8f);
        style.ScaleAllSizes(dpi_scale_);
        win32_ready_ = ImGui_ImplWin32_Init(window_);
        dx11_ready_ = win32_ready_ && ImGui_ImplDX11_Init(device_.Get(), device_context_.Get());
        if (dx11_ready_) pictures_.initialize(device_.Get());
        seen_spawn_serial_ = vehicle_spawn::spawned_vehicle_serial();
        return dx11_ready_;
    }

    void run(HWND game, HANDLE stop) {
        bool previous_menu_primary = (GetAsyncKeyState(menu_hotkey_primary_) & 0x8000) != 0;
        bool previous_menu_secondary = (GetAsyncKeyState(menu_hotkey_secondary_) & 0x8000) != 0;
        bool previous_escape = false;
        bool previous_waypoint_hotkey = (GetAsyncKeyState(waypoint_hotkey_) & 0x8000) != 0;
        EscapeGuard escape_guard;
        while (true) {
            const bool visible = IsWindowVisible(window_) != FALSE;
            escape_guard.set_active(visible && !overlay_active_, window_, game);
            const auto timeout = visible ? 12u : 30u;
            const DWORD wait = MsgWaitForMultipleObjects(1, &stop, FALSE, timeout, QS_ALLINPUT);
            if (wait == WAIT_OBJECT_0 || wait == WAIT_FAILED || !IsWindow(game)) break;
            MSG message{};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                if (message.message == WM_QUIT) return;
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            if (std::exchange(menu_drag_finished, false)) remember_position();
            handle_photo_session(game);
            if (handle_picture_capture(game)) continue;
            // Infinite Focus switched by a Lua script: the hook belongs to this thread.
            if (!focus_lock::apply_request()) game_features::report_status(Text::InfiniteFocusFailed);
            const auto foreground = GetForegroundWindow();
            const bool menu_primary = (GetAsyncKeyState(menu_hotkey_primary_) & 0x8000) != 0;
            const bool menu_secondary = (GetAsyncKeyState(menu_hotkey_secondary_) & 0x8000) != 0;
            const bool escape = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
            const bool waypoint_hotkey = (GetAsyncKeyState(waypoint_hotkey_) & 0x8000) != 0;
            const bool menu_pressed = (menu_primary && !previous_menu_primary) ||
                (menu_secondary && !previous_menu_secondary);
            const bool escape_pressed = escape && !previous_escape;
            const bool waypoint_pressed = waypoint_hotkey && !previous_waypoint_hotkey;
            previous_menu_primary = menu_primary;
            previous_menu_secondary = menu_secondary;
            previous_escape = escape;
            previous_waypoint_hotkey = waypoint_hotkey;
            // Esc stops a running photo run, as does opening the menu.
            if (escape_pressed && photo_state_ != PhotoState::Idle &&
                (foreground == game || foreground == window_)) {
                stop_photo_session(Text::VehiclePhotoSessionStopped);
                continue;
            }

            if (IsWindowVisible(window_) && overlay_active_) {
                if (menu_pressed && foreground == game) {
                    open(game);
                } else if (IsIconic(game) || foreground != game) {
                    ShowWindow(window_, SW_HIDE);
                } else if (FAILED(draw())) {
                    break;
                }
            } else if (IsWindowVisible(window_)) {
#if defined(GTA6MASTER_TESTING)
                const bool test_override = test_visibility_override.load();
#else
                constexpr bool test_override = false;
#endif
                // Close on Esc release, not press: closing hands focus back to the game, and a
                // still-held Esc would then reach the game and open its pause menu.
                if (escape_pressed && foreground == window_) escape_armed_ = true;
                // Esc normally arrives through the guard; the key state is the fallback without it.
                const bool escape_released = escape_guard.take_release() || (escape_armed_ && !escape);
                if (escape_released) escape_armed_ = false;
                if ((menu_pressed && (foreground == window_ || foreground == game)) ||
                    (escape_released && (foreground == window_ || foreground == game))) {
                    close(game);
                } else if (!test_override &&
                           (IsIconic(game) || (foreground != window_ && foreground != game))) {
                    ShowWindow(window_, SW_HIDE);
                } else if (FAILED(draw())) {
                    break;
                }
            } else if (foreground == game && !IsIconic(game)) {
                if (overlay_enabled_ && overlay_active_) {
                    show_speedometer_overlay(game);
                    if (FAILED(draw())) break;
                } else if (menu_pressed) {
                    open(game);
                } else if (waypoint_pressed) {
                    game_features::teleport_to_waypoint();
                }
            }
        }
        close(game, false);
    }

private:
    void refresh_language() {
        if (chinese_font_available_) language_ = i18n::resolve(i18n::load_preference());
    }

    void load_preferences() {
        DWORD value{};
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"VehicleSpeedUnit",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value <= 1)
            speed_unit_ = static_cast<int>(value);
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"VehicleSpeedometerOverlay",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            overlay_enabled_ = value != 0;

        value = 1;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"VehiclePictureAutoCapture",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            picture_auto_capture_ = value != 0;

        value = 10;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"VehiclePhotoDistance",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value >= 5 && value <= 30)
            photo_distance_ = static_cast<float>(value);
        value = 90;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"VehiclePhotoAngle",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value < 360)
            photo_angle_ = static_cast<float>(value);

        const auto load_value = [](const wchar_t* name, DWORD fallback) {
            DWORD stored{}, stored_size = sizeof(stored);
            return RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name, RRF_RT_REG_DWORD,
                nullptr, &stored, &stored_size) == ERROR_SUCCESS ? stored : fallback;
        };
        shop_sort_descending = load_value(L"VehicleShopSortDescending", 0) != 0;
        shop_hide_unavailable = load_value(L"VehicleShopHideUnavailable", 0) != 0;
        load_section_order();
        position_saved_ = load_value(L"MenuPositionSaved", 0) != 0;
        position_.x = static_cast<LONG>(load_value(L"MenuPositionX", 0));
        position_.y = static_cast<LONG>(load_value(L"MenuPositionY", 0));

        const auto load_hotkey = [](const wchar_t* name, UINT fallback) {
            DWORD stored{};
            DWORD stored_size = sizeof(stored);
            if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name,
                    RRF_RT_REG_DWORD, nullptr, &stored, &stored_size) != ERROR_SUCCESS)
                return fallback;
            const auto found = std::find(std::begin(menu_hotkey_options), std::end(menu_hotkey_options), stored);
            return found == std::end(menu_hotkey_options) ? fallback : static_cast<UINT>(stored);
        };
        menu_hotkey_primary_ = load_hotkey(L"MenuHotkeyPrimary", VK_INSERT);
        menu_hotkey_secondary_ = load_hotkey(L"MenuHotkeySecondary", VK_HOME);
        waypoint_hotkey_ = load_hotkey(L"WaypointHotkey", VK_END);
        // One-time switch to the new defaults (Insert/Home for the menu, End for the waypoint).
        DWORD defaults_version{};
        DWORD defaults_size = sizeof(defaults_version);
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"HotkeyDefaultsVersion",
            RRF_RT_REG_DWORD, nullptr, &defaults_version, &defaults_size);
        if (defaults_version < 2) {
            menu_hotkey_primary_ = VK_INSERT;
            menu_hotkey_secondary_ = VK_HOME;
            waypoint_hotkey_ = VK_END;
            save_preference(L"MenuHotkeyPrimary", menu_hotkey_primary_);
            save_preference(L"MenuHotkeySecondary", menu_hotkey_secondary_);
            save_preference(L"WaypointHotkey", waypoint_hotkey_);
            save_preference(L"HotkeyDefaultsVersion", 2);
        }
        if (menu_hotkey_primary_ == menu_hotkey_secondary_) {
            const auto replacement = std::find_if(std::begin(menu_hotkey_options), std::end(menu_hotkey_options),
                [this](UINT key) { return key != menu_hotkey_primary_; });
            if (replacement != std::end(menu_hotkey_options)) menu_hotkey_secondary_ = *replacement;
        }
        if (waypoint_hotkey_ == menu_hotkey_primary_ || waypoint_hotkey_ == menu_hotkey_secondary_) {
            const auto replacement = std::find_if(std::begin(menu_hotkey_options), std::end(menu_hotkey_options),
                [this](UINT key) { return key != menu_hotkey_primary_ && key != menu_hotkey_secondary_; });
            if (replacement != std::end(menu_hotkey_options)) waypoint_hotkey_ = *replacement;
        }
    }

    void remember_position() {
        RECT bounds{};
        if (overlay_active_ || !GetWindowRect(window_, &bounds)) return;
        position_ = {bounds.left, bounds.top};
        position_saved_ = true;
        save_preference(L"MenuPositionX", static_cast<DWORD>(position_.x));
        save_preference(L"MenuPositionY", static_cast<DWORD>(position_.y));
        save_preference(L"MenuPositionSaved", 1);
    }

    // The remembered position, or the middle of the game window. Always fully on a monitor, so a
    // resolution change cannot leave the menu out of reach.
    bool place_menu(HWND game) {
        RECT bounds{};
        if (!GetWindowRect(game, &bounds)) return false;
        const RECT saved{position_.x, position_.y, position_.x + width_, position_.y + height_};
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if (!GetMonitorInfoW(position_saved_ ? MonitorFromRect(&saved, MONITOR_DEFAULTTONEAREST) :
                MonitorFromWindow(game, MONITOR_DEFAULTTONEAREST), &monitor)) return false;
        const auto& work = monitor.rcWork;
        const auto x = std::clamp(position_saved_ ? saved.left : (bounds.left + bounds.right - width_) / 2,
            work.left, std::max(work.left, work.right - width_));
        const auto y = std::clamp(position_saved_ ? saved.top : (bounds.top + bounds.bottom - height_) / 2,
            work.top, std::max(work.top, work.bottom - height_));
        SetWindowPos(window_, HWND_NOTOPMOST, x, y, width_, height_, SWP_SHOWWINDOW);
        return true;
    }

    HRESULT create_device(D3D_DRIVER_TYPE driver, const DXGI_SWAP_CHAIN_DESC& desc) {
        return D3D11CreateDeviceAndSwapChain(nullptr, driver, nullptr, 0, nullptr, 0,
            D3D11_SDK_VERSION, &desc, swap_chain_.ReleaseAndGetAddressOf(),
            device_.ReleaseAndGetAddressOf(), nullptr, device_context_.ReleaseAndGetAddressOf());
    }

    void open(HWND game) {
        stop_photo_session(Text::VehiclePhotoSessionStopped);
        escape_armed_ = false;
        trainer_features::set_menu_window(window_);
        const bool was_open = IsWindowVisible(window_) && !overlay_active_;
        overlay_active_ = false;
        RemovePropW(window_, L"gta6master.speedometer.overlay");
        set_window_interactive(true);
        if (!resize_window(width_, height_)) return;
        if (!place_menu(game)) return;
        SetForegroundWindow(window_);
        refresh_language();
        if (!was_open) lua_scripts::emit_event("menu.open");
        draw();
    }

    void close(HWND game, bool allow_overlay = true) {
        const bool was_open = IsWindowVisible(window_) && !overlay_active_;
        if (was_open) lua_scripts::emit_event("menu.close");
        if (allow_overlay && overlay_enabled_ && IsWindow(game) && !IsIconic(game)) {
            show_speedometer_overlay(game);
            return;
        }
        overlay_active_ = false;
        if (GetForegroundWindow() == window_ && IsWindow(game)) SetForegroundWindow(game);
        ShowWindow(window_, SW_HIDE);
    }

    void set_window_interactive(bool interactive) {
        auto extended_style = static_cast<LONG_PTR>(GetWindowLongPtrW(window_, GWL_EXSTYLE));
        if (interactive) extended_style &= ~static_cast<LONG_PTR>(WS_EX_NOACTIVATE);
        else extended_style |= WS_EX_NOACTIVATE;
        SetWindowLongPtrW(window_, GWL_EXSTYLE, extended_style);
    }

    bool resize_window(int width, int height) {
        if (width == buffer_width_ && height == buffer_height_) return true;
        target_.Reset();
        device_context_->OMSetRenderTargets(0, nullptr, nullptr);
        if (FAILED(swap_chain_->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height),
                DXGI_FORMAT_UNKNOWN, 0))) return false;
        ComPtr<ID3D11Texture2D> buffer;
        if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&buffer))) ||
            FAILED(device_->CreateRenderTargetView(buffer.Get(), nullptr, &target_))) return false;
        buffer_width_ = width;
        buffer_height_ = height;
        return true;
    }

    void schedule_picture_capture(std::size_t preset, ULONGLONG delay_ms) {
        if (preset == 0 || capture_at_) return;
        capture_preset_ = preset;
        capture_at_ = GetTickCount64() + delay_ms;
        capture_hidden_ = false;
    }

    // Takes a vehicle picture in two steps: hide the trainer windows, then grab the game view a
    // moment later so the menu is not in the shot. Returns true while the menu should not redraw.
    bool handle_picture_capture(HWND game) {
        const auto serial = vehicle_spawn::spawned_vehicle_serial();
        if (serial != seen_spawn_serial_) {
            seen_spawn_serial_ = serial;
            const auto preset = vehicle_spawn::last_spawned_preset();
            // Give the game a moment to draw the new vehicle before taking its picture.
            if (picture_auto_capture_ && preset > 0 &&
                !pictures_.has(vehicle_spawn::preset_internal_name(preset)))
                schedule_picture_capture(preset, 1800);
        }
        if (!capture_at_) return false;
        const auto now = GetTickCount64();
        if (now < capture_at_) return capture_hidden_;
        if (!capture_hidden_) {
            capture_reopen_menu_ = IsWindowVisible(window_) && !overlay_active_ && photo_state_ == PhotoState::Idle;
            capture_reopen_overlay_ = IsWindowVisible(window_) && overlay_active_ && photo_state_ == PhotoState::Idle;
            if (IsWindowVisible(window_)) {
                const bool focused = GetForegroundWindow() == window_;
                overlay_active_ = false;
                ShowWindow(window_, SW_HIDE);
                if (focused) SetForegroundWindow(game);
            }
            capture_hidden_ = true;
            capture_at_ = now + 300;
            return true;
        }
        const auto preset = capture_preset_;
        capture_at_ = 0;
        capture_hidden_ = false;
        bool saved = false;
        if (IsWindow(game) && !IsIconic(game) && GetForegroundWindow() == game) {
            saved = pictures_.capture(game, vehicle_spawn::preset_internal_name(preset));
        } else {
            gta6master_log::write("Vehicle picture skipped: the game window was not in front.");
        }
        game_features::report_status(saved ? Text::VehiclePictureSaved : Text::VehiclePictureFailed);
        if (capture_reopen_menu_) open(game);
        else if (capture_reopen_overlay_) show_speedometer_overlay(game);
        return false;
    }

    void start_photo_session(HWND game, std::vector<std::size_t> models) {
        photo_queue_.clear();
        for (const auto index : models)
            if (photo_retake_ || !pictures_.has(vehicle_spawn::preset_internal_name(index))) photo_queue_.push_back(index);
        photo_next_ = 0;
        photo_saved_ = 0;
        photo_state_ = photo_queue_.empty() ? PhotoState::Idle : PhotoState::Spawn;
        photo_wait_until_ = GetTickCount64() + 800;
        if (photo_state_ == PhotoState::Idle) return;
        gta6master_log::write("Vehicle photo session started for " + std::to_string(photo_queue_.size()) + " vehicles.");
        close(game, false); // Keep the menu out of the way until the session ends.
        vehicle_spawn::set_player_hidden(true);
    }

    void stop_photo_session(Text status) {
        if (photo_state_ == PhotoState::Idle) return;
        if (photo_state_ == PhotoState::WaitSpawn && vehicle_spawn::busy()) vehicle_spawn::cancel();
        photo_state_ = PhotoState::Idle;
        capture_at_ = 0;
        capture_hidden_ = false;
        if (overlay_active_ && IsWindowVisible(window_)) {
            overlay_active_ = false;
            ShowWindow(window_, SW_HIDE);
            if (overlay_enabled_ && IsWindow(game_) && !IsIconic(game_)) show_speedometer_overlay(game_);
        }
        vehicle_spawn::delete_last_spawned_vehicle();
        vehicle_spawn::set_player_hidden(false);
        gta6master_log::write("Vehicle photo session ended. pictures saved=" + std::to_string(photo_saved_));
        game_features::report_status(status);
    }

    // Spawns each queued vehicle ahead of the player, takes its picture and removes it again.
    void handle_photo_session(HWND game) {
        if (photo_state_ == PhotoState::Idle) return;
        if (!capture_hidden_ && !IsWindowVisible(window_) && GetForegroundWindow() == game && !IsIconic(game)) {
            show_photo_overlay(game);
            draw();
        }
        const auto now = GetTickCount64();
        if (now < photo_wait_until_) return;
        switch (photo_state_) {
        case PhotoState::Spawn: {
            if (photo_next_ >= photo_queue_.size()) {
                stop_photo_session(Text::VehiclePhotoSessionDone);
                return;
            }
            if (vehicle_spawn::busy() || vehicle_spawn::unlock_pending()) {
                photo_wait_until_ = now + 250;
                return;
            }
            if (!vehicle_spawn::available()) {
                stop_photo_session(Text::VehiclePhotoSessionUnavailable);
                return;
            }
            const auto preset = photo_queue_[photo_next_];
            photo_serial_ = vehicle_spawn::spawned_vehicle_serial();
            photo_started_ = now;
            if (!vehicle_spawn::spawn(preset, photo_distance_, false, false, true, photo_angle_)) {
                ++photo_next_;
                photo_wait_until_ = now + 250;
                return;
            }
            photo_state_ = PhotoState::WaitSpawn;
            photo_wait_until_ = now + 300;
            return;
        }
        case PhotoState::WaitSpawn:
            if (vehicle_spawn::spawned_vehicle_serial() != photo_serial_) {
                photo_serial_ = vehicle_spawn::spawned_vehicle_serial();
                schedule_picture_capture(photo_queue_[photo_next_], 1800);
                capture_reopen_menu_ = false;
                photo_settle_at_ = now + 700;
                photo_state_ = PhotoState::WaitCapture;
            } else if (!vehicle_spawn::busy() && now - photo_started_ > 1500) {
                ++photo_next_; // The game did not create this one; skip it.
                photo_state_ = PhotoState::Spawn;
            } else if (now - photo_started_ > 25000) {
                vehicle_spawn::cancel();
                ++photo_next_;
                photo_state_ = PhotoState::Spawn;
                photo_wait_until_ = now + 1000;
            } else {
                photo_wait_until_ = now + 100;
            }
            return;
        case PhotoState::WaitCapture:
            if (photo_settle_at_ && now >= photo_settle_at_) {
                photo_settle_at_ = 0;
                vehicle_spawn::settle_last_spawned_vehicle();
            }
            if (capture_at_) {
                photo_wait_until_ = now + 100;
                return;
            }
            if (pictures_.has(vehicle_spawn::preset_internal_name(photo_queue_[photo_next_]))) ++photo_saved_;
            vehicle_spawn::delete_last_spawned_vehicle();
            ++photo_next_;
            photo_state_ = PhotoState::Spawn;
            photo_wait_until_ = now + 700;
            return;
        case PhotoState::Idle:
            return;
        }
    }

    // Plain click previews one vehicle and clears the selection; Ctrl adds or removes one
    // vehicle and Shift selects the range from the last clicked vehicle.
    void click_vehicle(std::size_t index, const std::vector<std::size_t>& listed) {
        const auto& io = ImGui::GetIO();
        if (io.KeyShift && selection_anchor_) {
            const auto from = std::find(listed.begin(), listed.end(), selection_anchor_);
            const auto to = std::find(listed.begin(), listed.end(), index);
            if (from != listed.end() && to != listed.end()) {
                if (!io.KeyCtrl) selected_vehicles_.clear();
                for (auto it = std::min(from, to); it <= std::max(from, to); ++it) selected_vehicles_.insert(*it);
            }
        } else if (io.KeyCtrl) {
            // The first Ctrl-click also keeps the vehicle that was being previewed.
            if (selected_vehicles_.empty() && spawn_preset_ > 0 && spawn_preset_ != index)
                selected_vehicles_.insert(spawn_preset_);
            if (!selected_vehicles_.erase(index)) selected_vehicles_.insert(index);
            selection_anchor_ = index;
        } else {
            selected_vehicles_.clear();
            selection_anchor_ = index;
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && vehicle_spawn::available() &&
                !vehicle_spawn::busy() && !vehicle_spawn::unlock_pending())
                vehicle_spawn::spawn(index, spawn_distance_, spawn_enter_vehicle_, spawn_unlocked_);
        }
        spawn_preset_ = index;
    }

    // Draws a picture scaled to fit the box, or a placeholder when there is none yet.
    void draw_picture_box(const char* internal_name, ImVec2 size, bool selected, const char* caption) {
        auto* draw = ImGui::GetWindowDrawList();
        const ImVec2 min = ImGui::GetCursorScreenPos();
        const ImVec2 max(min.x + size.x, min.y + size.y);
        const float rounding = 6.0f * dpi_scale_;
        draw->AddRectFilled(min, max, IM_COL32(18, 24, 32, 255), rounding);
        const auto picture = pictures_.get(internal_name);
        if (picture) {
            const float scale = std::min(size.x / picture.width, size.y / picture.height);
            const ImVec2 image_size(picture.width * scale, picture.height * scale);
            const ImVec2 image_min(min.x + (size.x - image_size.x) * 0.5f, min.y + (size.y - image_size.y) * 0.5f);
            draw->AddImageRounded(ImTextureRef(picture.texture), image_min,
                ImVec2(image_min.x + image_size.x, image_min.y + image_size.y), ImVec2(0, 0), ImVec2(1, 1),
                IM_COL32_WHITE, rounding);
        } else if (caption && *caption) {
            const auto text_size = ImGui::CalcTextSize(caption, nullptr, false, size.x - 12.0f);
            draw->AddText(nullptr, 0.0f, ImVec2(min.x + std::max(6.0f, (size.x - text_size.x) * 0.5f),
                min.y + (size.y - text_size.y) * 0.5f), ImGui::GetColorU32(ImGuiCol_TextDisabled), caption,
                nullptr, size.x - 12.0f);
        }
        draw->AddRect(min, max, selected ? IM_COL32(71, 196, 209, 255) : IM_COL32(44, 54, 69, 255),
            rounding, 0, selected ? 2.5f * dpi_scale_ : 1.0f);
        ImGui::Dummy(size);
    }

    // Small always-on-top progress panel for the photo run. It is hidden while each picture is taken.
    void show_photo_overlay(HWND game) {
        RECT bounds{};
        if (!GetWindowRect(game, &bounds)) return;
        const int overlay_width = static_cast<int>(440 * dpi_scale_);
        const int overlay_height = static_cast<int>(76 * dpi_scale_);
        if (!resize_window(overlay_width, overlay_height)) return;
        overlay_active_ = true;
        SetPropW(window_, L"gta6master.speedometer.overlay", reinterpret_cast<HANDLE>(1));
        set_window_interactive(false);
        const int x = bounds.left + (bounds.right - bounds.left - overlay_width) / 2;
        const int y = bounds.top + static_cast<int>(24 * dpi_scale_);
        SetWindowPos(window_, HWND_TOPMOST, x, y, overlay_width, overlay_height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }

    void show_speedometer_overlay(HWND game) {
        RECT bounds{};
        if (!GetWindowRect(game, &bounds)) return;
        const int overlay_width = static_cast<int>(320 * dpi_scale_);
        const int overlay_height = static_cast<int>(82 * dpi_scale_);
        if (!resize_window(overlay_width, overlay_height)) return;
        overlay_active_ = true;
        SetPropW(window_, L"gta6master.speedometer.overlay", reinterpret_cast<HANDLE>(1));
        set_window_interactive(false);
        const int x = bounds.left + (bounds.right - bounds.left - overlay_width) / 2;
        const int y = bounds.bottom - overlay_height - static_cast<int>(36 * dpi_scale_);
        SetWindowPos(window_, HWND_TOPMOST, x, y, overlay_width, overlay_height,
            SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }

    void draw_weapon_acquisition() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::SeparatorText(text(Text::WeaponAcquireSection));
        const auto language_column = language_ == i18n::Language::English ? 0 : 1;
        const char* all_categories = text(Text::SpawnAllCategories);
        if (ImGui::BeginCombo(text(Text::WeaponCategory),
                weapon_category_ < 0 ? all_categories : weapon_categories[weapon_category_][language_column])) {
            if (ImGui::Selectable(all_categories, weapon_category_ < 0)) weapon_category_ = -1;
            for (int i = 0; i < static_cast<int>(std::size(weapon_categories)); ++i) {
                if (ImGui::Selectable(weapon_categories[i][language_column], weapon_category_ == i))
                    weapon_category_ = i;
            }
            ImGui::EndCombo();
        }
        weapon_filter_.Draw(text(Text::WeaponSearch));
        const auto matches = [this](const WeaponPreset& weapon) {
            return (weapon_category_ < 0 || weapon.category == weapon_category_) &&
                weapon_filter_.PassFilter(weapon.name);
        };
        if (selected_weapon_ && !matches(*selected_weapon_)) selected_weapon_ = nullptr;
        if (ImGui::BeginCombo(text(Text::WeaponSelection),
                selected_weapon_ ? selected_weapon_->name : text(Text::WeaponSelectPrompt),
                ImGuiComboFlags_HeightLarge)) {
            bool found = false;
            for (const auto& weapon : weapon_presets) {
                if (!matches(weapon)) continue;
                found = true;
                ImGui::PushID(&weapon);
                if (ImGui::Selectable(weapon.name, selected_weapon_ == &weapon)) selected_weapon_ = &weapon;
                if (selected_weapon_ == &weapon) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            if (!found) ImGui::TextDisabled("%s", text(Text::WeaponNoMatches));
            ImGui::EndCombo();
        }
        const int maximum_ammo = selected_weapon_ && selected_weapon_->category == weapon_explosive_category ? 99 : 999;
        weapon_ammo_amount_ = std::clamp(weapon_ammo_amount_, 1, maximum_ammo);
        ImGui::SliderInt(text(Text::WeaponAmmoAmount), &weapon_ammo_amount_, 1, maximum_ammo);
        ImGui::BeginDisabled(!selected_weapon_ || !game_features::weapon_acquisition_available() ||
            game_features::weapon_acquisition_pending());
        if (ImGui::Button(text(Text::AcquireWeapon)) && selected_weapon_)
            game_features::acquire_weapon(selected_weapon_->key,
                static_cast<std::uint32_t>(weapon_ammo_amount_));
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!selected_weapon_ || !game_features::weapon_equip_available() ||
            game_features::weapon_acquisition_pending());
        if (ImGui::Button(text(Text::EquipWeapon)) && selected_weapon_)
            game_features::equip_weapon(selected_weapon_->key);
        ImGui::EndDisabled();
    }

    void draw_map() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::SeparatorText(text(Text::TeleportQuick));
        const auto now = GetTickCount64();
        if (coordinate_copy_pending_) {
            if (const auto position = game_features::current_target_position()) {
                coordinate_x_ = position->x;
                coordinate_y_ = position->y;
                coordinate_z_ = position->z;
                coordinate_copy_pending_ = false;
            } else if (now - coordinate_copy_started_ > 2000) {
                coordinate_copy_pending_ = false;
            }
        }
        if (now >= next_location_load_) {
            location_file_error_ = !saved_locations::load(locations_);
            next_location_load_ = now + 1000;
        }
        ImGui::BeginDisabled(!game_features::waypoint_teleport_available());
        if (ImGui::Button(text(Text::TeleportToWaypoint))) game_features::teleport_to_waypoint();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!game_features::teleport_undo_available() || trainer_features::teleport_busy());
        if (ImGui::Button(text(Text::UndoTeleport))) game_features::undo_last_teleport();
        ImGui::EndDisabled();
        if (trainer_features::teleport_busy() && ImGui::Button(text(Text::CancelTeleport)))
            trainer_features::cancel_teleport();
        ImGui::BeginDisabled(!game_features::clear_waypoint_available());
        if (ImGui::Button(text(Text::ClearWaypoint))) game_features::clear_waypoint();
        ImGui::EndDisabled();
        bool auto_waypoint = game_features::auto_waypoint_enabled();
        ImGui::BeginDisabled(!game_features::waypoint_teleport_available() && !auto_waypoint);
        if (ImGui::Checkbox(text(Text::AutoWaypoint), &auto_waypoint))
            game_features::set_auto_waypoint_enabled(auto_waypoint);
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::TeleportQuick));
        ImGui::SliderFloat(text(Text::TeleportStep), &teleport_step_, 1.0f, 500.0f, "%.0f m");
        ImGui::BeginDisabled(!game_features::position_step_available(game_features::PositionStep::Forward));
        if (ImGui::Button(text(Text::TeleportForward)))
            game_features::step_current_target(game_features::PositionStep::Forward, teleport_step_);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!game_features::position_step_available(game_features::PositionStep::Up));
        if (ImGui::Button(text(Text::TeleportUp)))
            game_features::step_current_target(game_features::PositionStep::Up, teleport_step_);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!game_features::position_step_available(game_features::PositionStep::Down));
        if (ImGui::Button(text(Text::TeleportDown)))
            game_features::step_current_target(game_features::PositionStep::Down, teleport_step_);
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::TeleportCoordinates));
        ImGui::SliderFloat(text(Text::CoordinateX), &coordinate_x_, -20000.0f, 20000.0f, "%.1f");
        ImGui::SliderFloat(text(Text::CoordinateY), &coordinate_y_, -20000.0f, 20000.0f, "%.1f");
        ImGui::SliderFloat(text(Text::CoordinateZ), &coordinate_z_, -500.0f, 5000.0f, "%.1f");
        ImGui::BeginDisabled(!game_features::coordinate_teleport_available() || coordinate_copy_pending_);
        if (ImGui::Button(text(Text::CopyTargetCoordinates))) {
            coordinate_copy_pending_ = true;
            coordinate_copy_started_ = now;
            game_features::refresh_current_target_position();
        }
        ImGui::SameLine();
        if (ImGui::Button(text(Text::ApplyCoordinates)))
            game_features::teleport_current_target(coordinate_x_, coordinate_y_, coordinate_z_);
        ImGui::EndDisabled();
        ImGui::SliderFloat(text(Text::TargetHeading), &target_heading_, 0.0f, 359.0f, "%.0f°");
        ImGui::BeginDisabled(!game_features::set_target_heading_available());
        if (ImGui::Button(text(Text::ApplyTargetHeading)))
            game_features::set_current_target_heading(target_heading_);
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::SavedLocations));
        ImGui::InputText(text(Text::LocationName), location_name_, sizeof(location_name_));
        ImGui::BeginDisabled(!game_features::location_controls_available());
        if (ImGui::Button(text(Text::SaveCurrentLocation))) game_features::save_current_location(location_name_);
        ImGui::EndDisabled();
        if (location_file_error_) ImGui::TextWrapped("%s", text(Text::LocationFileFailed));
        if (ImGui::BeginListBox("##locations", ImVec2(-1, 160 * dpi_scale_))) {
            for (const auto& location : locations_) {
                if (ImGui::Selectable(location.name.c_str(), selected_location_ == location.name)) {
                    selected_location_ = location.name;
                }
            }
            ImGui::EndListBox();
        }
        const auto selected = std::find_if(locations_.begin(), locations_.end(), [this](const auto& location) {
            return location.name == selected_location_;
        });
        ImGui::BeginDisabled(selected == locations_.end() || !game_features::location_controls_available());
        if (ImGui::Button(text(Text::TeleportSavedLocation)) && selected != locations_.end()) {
            game_features::teleport_to_location(*selected);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(selected == locations_.end());
        if (ImGui::Button(text(Text::DeleteSavedLocation))) game_features::remove_saved_location(selected_location_);
        ImGui::EndDisabled();
    }

    void draw_world() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto now = GetTickCount64();
        if (now >= next_world_refresh_) {
            world_features::refresh();
            next_world_refresh_ = now + 500;
        }
        const auto state = world_features::state();
        ImGui::SeparatorText(text(Text::ClockControlSection));
        if (state && state->hour >= 0 && state->hour < 24 && state->minute >= 0 && state->minute < 60) {
            ImGui::Text(text(Text::GameClock), state->hour, state->minute);
        }
        ImGui::SliderInt(text(Text::ClockHour), &clock_hour_, 0, 23);
        ImGui::SliderInt(text(Text::ClockMinute), &clock_minute_, 0, 59);
        ImGui::BeginDisabled(!world_features::clock_available());
        if (ImGui::Button(text(Text::ApplyClock))) world_features::set_clock(clock_hour_, clock_minute_);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::ClockPlusHour)) && state && state->hour >= 0)
            world_features::set_clock((state->hour + 1) % 24, state->minute);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::ClockMinusHour)) && state && state->hour >= 0)
            world_features::set_clock((state->hour + 23) % 24, state->minute);
        if (ImGui::BeginCombo(text(Text::ClockPreset), text(clock_preset_keys_[clock_preset_]))) {
            for (int preset = 0; preset < static_cast<int>(std::size(clock_preset_keys_)); ++preset) {
                if (ImGui::Selectable(text(clock_preset_keys_[preset]), clock_preset_ == preset))
                    clock_preset_ = preset;
            }
            ImGui::EndCombo();
        }
        if (ImGui::Button(text(Text::ApplyClockPreset))) {
            static constexpr int preset_times[][2]{{6, 0}, {9, 0}, {12, 0}, {16, 0}, {19, 30}, {0, 0}};
            world_features::set_clock(preset_times[clock_preset_][0], preset_times[clock_preset_][1]);
        }
        bool hold_clock = world_features::clock_hold_enabled();
        if (ImGui::Checkbox(text(Text::ClockHold), &hold_clock))
            world_features::set_clock_hold(hold_clock, clock_hour_, clock_minute_);
        bool sync_clock = world_features::clock_sync_enabled();
        if (ImGui::Checkbox(text(Text::FollowSystemClock), &sync_clock))
            world_features::set_clock_sync_enabled(sync_clock);
        ImGui::EndDisabled();
        bool pause_clock = world_features::clock_pause_enabled();
        ImGui::BeginDisabled(!world_features::clock_pause_available());
        if (ImGui::Checkbox(text(Text::ClockPause), &pause_clock))
            world_features::set_clock_paused(pause_clock);
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::TimeModifiersSection));
        if (state && state->milliseconds_per_game_minute > 0)
            ImGui::Text(text(Text::ClockInterval), state->milliseconds_per_game_minute);
        ImGui::SliderFloat(text(Text::ClockSpeed), &clock_speed_, 0.1f, 30.0f, "%.1fx");
        ImGui::BeginDisabled(!world_features::clock_speed_available());
        if (ImGui::Button(text(Text::ApplyClockSpeed))) world_features::set_clock_speed(clock_speed_);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::RestoreClockSpeed))) world_features::restore_clock_speed();
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::TimeScale));
        ImGui::SliderFloat(text(Text::TimeScale), &time_scale_, 0.1f, 1.0f, "%.2fx");
        ImGui::BeginDisabled(!world_features::time_scale_available());
        if (ImGui::Button(text(Text::ApplyTimeScale))) world_features::set_time_scale(time_scale_);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::RestoreTimeScale))) world_features::restore_time_scale();
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::WorldDensitySection));
        ImGui::SliderFloat(text(Text::TrafficDensity), &traffic_density_, 0.0f, 3.0f, "%.1f");
        world_features::set_world_density_multiplier(world_features::WorldDensity::Traffic, traffic_density_);
        bool traffic_density_enabled = world_features::world_density_enabled(world_features::WorldDensity::Traffic);
        ImGui::BeginDisabled(!world_features::world_density_available(world_features::WorldDensity::Traffic));
        if (ImGui::Checkbox(text(Text::ApplyTrafficDensity), &traffic_density_enabled))
            world_features::set_world_density_enabled(world_features::WorldDensity::Traffic, traffic_density_enabled);
        ImGui::EndDisabled();
        ImGui::SliderFloat(text(Text::PedestrianDensity), &pedestrian_density_, 0.0f, 3.0f, "%.1f");
        world_features::set_world_density_multiplier(world_features::WorldDensity::Pedestrians, pedestrian_density_);
        bool pedestrian_density_enabled = world_features::world_density_enabled(world_features::WorldDensity::Pedestrians);
        ImGui::BeginDisabled(!world_features::world_density_available(world_features::WorldDensity::Pedestrians));
        if (ImGui::Checkbox(text(Text::ApplyPedestrianDensity), &pedestrian_density_enabled))
            world_features::set_world_density_enabled(world_features::WorldDensity::Pedestrians, pedestrian_density_enabled);
        ImGui::EndDisabled();
        bool ambient_density_enabled = world_features::world_density_enabled(world_features::WorldDensity::AmbientPedestrians);
        ImGui::BeginDisabled(!world_features::world_density_available(world_features::WorldDensity::AmbientPedestrians));
        if (ImGui::Checkbox(text(Text::ApplyAmbientDensity), &ambient_density_enabled))
            world_features::set_world_density_enabled(world_features::WorldDensity::AmbientPedestrians, ambient_density_enabled);
        ImGui::EndDisabled();
        bool random_peds_flee = game_features::random_peds_flee_enabled();
        ImGui::BeginDisabled(!game_features::random_peds_flee_available());
        if (ImGui::Checkbox(text(Text::RandomPedsFlee), &random_peds_flee))
            game_features::set_random_peds_flee_enabled(random_peds_flee);
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::RandomWorldSection));
        for (std::size_t index = 0; index < std::size(random_world_keys_); ++index) {
            const auto feature = static_cast<world_features::RandomWorldFeature>(index);
            bool enabled = world_features::random_world_feature_enabled(feature);
            ImGui::BeginDisabled(!world_features::random_world_feature_available(feature));
            if (ImGui::Checkbox(text(random_world_keys_[index]), &enabled))
                world_features::set_random_world_feature_enabled(feature, enabled);
            ImGui::EndDisabled();
        }
        ImGui::SeparatorText(text(Text::WorldWeatherSection));
        if (state && !state->weather_types.empty()) {
            if (std::find(state->weather_types.begin(), state->weather_types.end(), selected_weather_) == state->weather_types.end()) {
                selected_weather_ = state->weather_types.front();
                if (world_features::weather_hold_enabled())
                    world_features::set_weather_hold_enabled(true, selected_weather_);
            }
            const auto label = [&](std::uint32_t hash) {
                char buffer[96]{};
                sprintf_s(buffer, "%s (0x%08X)", text(world_features::weather_name(hash)), hash);
                return std::string(buffer);
            };
            if (ImGui::BeginCombo(text(Text::WeatherType), label(selected_weather_).c_str())) {
                for (const auto hash : state->weather_types) {
                    if (ImGui::Selectable(label(hash).c_str(), selected_weather_ == hash)) {
                        selected_weather_ = hash;
                        if (world_features::weather_hold_enabled())
                            world_features::set_weather_hold_enabled(true, selected_weather_);
                    }
                }
                ImGui::EndCombo();
            }
            bool hold_weather = world_features::weather_hold_enabled();
            ImGui::BeginDisabled(!world_features::weather_hold_available());
            if (ImGui::Checkbox(text(Text::HoldWeather), &hold_weather))
                world_features::set_weather_hold_enabled(hold_weather, selected_weather_);
            ImGui::EndDisabled();
            ImGui::BeginDisabled(!world_features::weather_available());
            if (ImGui::Button(text(Text::ApplyWeather))) world_features::set_weather(selected_weather_);
            ImGui::EndDisabled();
        } else {
            ImGui::TextWrapped("%s", text(Text::WeatherUnavailable));
        }
        ImGui::BeginDisabled(!world_features::weather_available());
        if (ImGui::Button(text(Text::RestoreWeather))) world_features::restore_weather();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!world_features::random_weather_available());
        if (ImGui::Button(text(Text::RandomWeather))) world_features::set_random_weather();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!world_features::clear_weather_override_available());
        if (ImGui::Button(text(Text::ClearWeatherOverride))) world_features::clear_weather_override();
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!world_features::wind_direction_available());
        ImGui::SliderFloat(text(Text::WindDirection), &wind_direction_, 0.0f, 6.28f, "%.2f rad");
        if (ImGui::Button(text(Text::ApplyWindDirection))) world_features::set_wind_direction(wind_direction_);
        ImGui::EndDisabled();
        if (ImGui::BeginCombo(text(Text::GravityLevel), text(gravity_level_keys_[gravity_level_]))) {
            for (int level = 0; level < static_cast<int>(std::size(gravity_level_keys_)); ++level) {
                if (ImGui::Selectable(text(gravity_level_keys_[level]), gravity_level_ == level))
                    gravity_level_ = level;
            }
            ImGui::EndCombo();
        }
        ImGui::BeginDisabled(!world_features::gravity_level_available());
        if (ImGui::Button(text(Text::ApplyGravityLevel))) world_features::set_gravity_level(gravity_level_);
        ImGui::EndDisabled();
        bool game_paused = world_features::game_paused();
        ImGui::BeginDisabled(!world_features::game_pause_available());
        if (ImGui::Checkbox(text(Text::PauseGame), &game_paused))
            world_features::set_game_paused(game_paused);
        ImGui::EndDisabled();
        bool far_lights_disabled = world_features::far_lights_disabled();
        ImGui::BeginDisabled(!world_features::far_lights_available());
        if (ImGui::Checkbox(text(Text::Blackout), &far_lights_disabled))
            world_features::set_far_lights_disabled(far_lights_disabled);
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::WorldAreaSection));
        ImGui::SliderFloat(text(Text::WorldAreaRadius), &world_area_radius_, 5.0f, 300.0f, "%.0f m");
        ImGui::BeginDisabled(!game_features::world_clear_area_available());
        if (ImGui::Button(text(Text::ClearWorldArea)))
            game_features::clear_area_around_player(world_area_radius_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::stop_fires_available());
        if (ImGui::Button(text(Text::StopFiresInArea)))
            game_features::stop_fires_around_player(world_area_radius_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::repair_nearby_vehicles_available());
        if (ImGui::Button(text(Text::RepairNearbyVehicles)))
            game_features::repair_nearby_vehicles(world_area_radius_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::launch_nearby_vehicles_available());
        if (ImGui::Button(text(Text::LaunchNearbyVehicles)))
            game_features::launch_nearby_vehicles(world_area_radius_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::explode_nearby_vehicles_available());
        if (ImGui::Button(text(Text::ExplodeNearbyVehicles)))
            game_features::explode_nearby_vehicles(world_area_radius_);
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::EffectsSection));
        ImGui::SliderFloat(text(Text::CameraShakeAmplitude), &camera_shake_amplitude_, 0.0f, 5.0f, "%.2f");
        ImGui::BeginDisabled(!game_features::set_camera_shake_available());
        if (ImGui::Button(text(Text::ApplyCameraShake))) game_features::set_camera_shake(camera_shake_amplitude_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::stop_camera_shaking_available());
        if (ImGui::Button(text(Text::StopCameraShake))) game_features::stop_camera_shaking();
        ImGui::EndDisabled();
        ImGui::SliderFloat(text(Text::TimecycleStrength), &timecycle_strength_, 0.0f, 2.0f, "%.2f");
        ImGui::BeginDisabled(!game_features::set_timecycle_strength_available());
        if (ImGui::Button(text(Text::ApplyTimecycleStrength)))
            game_features::set_timecycle_strength(timecycle_strength_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::clear_screen_effects_available());
        if (ImGui::Button(text(Text::ClearScreenEffects))) game_features::clear_screen_effects();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::skip_radio_station_available());
        if (ImGui::Button(text(Text::SkipRadioStation))) game_features::skip_radio_station();
        ImGui::EndDisabled();
        ImGui::SliderInt(text(Text::ExplosionType), &world_explosion_type_, 0, 80);
        ImGui::BeginDisabled(!game_features::create_explosion_ahead_available());
        if (ImGui::Button(text(Text::ExplosionAhead)))
            game_features::create_explosion_ahead(world_explosion_type_);
        ImGui::EndDisabled();
    }

    void draw_player_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::Spacing();
        const auto now = GetTickCount64();
        if (now >= next_health_refresh_) {
            game_features::refresh_player_health();
            game_features::refresh_player_wanted_level();
            next_health_refresh_ = now + 500;
        }
        ImGui::SeparatorText(text(Text::PlayerHealthSection));
        if (const auto health = game_features::player_health()) {
            ImGui::Text(text(Text::PlayerHealth), health->current, health->maximum);
            if (health->stamina && health->maximum_stamina) {
                ImGui::Text(text(Text::PlayerStamina), *health->stamina, *health->maximum_stamina);
            }
        }
        ImGui::BeginDisabled(!game_features::health_available());
        if (ImGui::Button(text(Text::RestoreHealth))) game_features::restore_health();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vitals_available());
        if (ImGui::Button(text(Text::RestoreAllVitals))) game_features::restore_vitals();
        ImGui::EndDisabled();
        bool keep_vitals = game_features::keep_vitals_enabled();
        ImGui::BeginDisabled(!game_features::keep_vitals_available());
        if (ImGui::Checkbox(text(Text::KeepVitalsFull), &keep_vitals))
            game_features::set_keep_vitals_enabled(keep_vitals);
        ImGui::EndDisabled();
        ImGui::SliderInt(text(Text::VitalIndex), &player_vital_index_, 0, 5);
        ImGui::SliderFloat(text(Text::VitalFraction), &player_vital_fraction_, 0.0f, 1.0f, "%.2f");
        ImGui::BeginDisabled(!game_features::set_player_vital_available());
        if (ImGui::Button(text(Text::ApplyVital)))
            game_features::set_player_vital(player_vital_index_, player_vital_fraction_);
        ImGui::EndDisabled();
        ImGui::SliderInt(text(Text::PlayerMaxHealth), &player_max_health_, 100, 10000);
        ImGui::BeginDisabled(!game_features::set_player_max_health_available());
        if (ImGui::Button(text(Text::ApplyPlayerMaxHealth)))
            game_features::set_player_max_health(player_max_health_);
        ImGui::EndDisabled();
        ImGui::SliderFloat(text(Text::HealthRechargeMultiplier), &health_recharge_multiplier_, 0.0f, 20.0f, "%.1fx");
        ImGui::BeginDisabled(!game_features::set_health_recharge_multiplier_available());
        if (ImGui::Button(text(Text::ApplyHealthRechargeMultiplier)))
            game_features::set_health_recharge_multiplier(health_recharge_multiplier_);
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::PlayerAppearanceSection));
        ImGui::SliderInt(text(Text::PlayerOpacity), &player_opacity_, 0, 255);
        ImGui::BeginDisabled(!game_features::set_player_opacity_available());
        if (ImGui::Button(text(Text::ApplyPlayerOpacity))) game_features::set_player_opacity(player_opacity_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::player_clean_available());
        if (ImGui::Button(text(Text::CleanPlayer))) game_features::clean_player();
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::PlayerAbilitiesSection));
        ImGui::BeginDisabled(!game_features::special_ability_activate_available());
        if (ImGui::Button(text(Text::ActivateSpecialAbility))) game_features::activate_special_ability();
        ImGui::EndDisabled();
        bool special_ability_disabled = game_features::special_ability_disabled();
        ImGui::BeginDisabled(!game_features::special_ability_disable_available());
        if (ImGui::Checkbox(text(Text::DisableSpecialAbility), &special_ability_disabled))
            game_features::set_special_ability_disabled(special_ability_disabled);
        ImGui::EndDisabled();
        bool one_shot_kill = game_features::one_shot_kill_enabled();
        bool teleport_gun = game_features::teleport_gun_enabled();
        const bool shooting_modifiers_available = game_features::shooting_modifiers_available();
        ImGui::BeginDisabled(!shooting_modifiers_available && !one_shot_kill);
        if (ImGui::Checkbox(text(Text::OneShotKill), &one_shot_kill))
            game_features::set_one_shot_kill_enabled(one_shot_kill);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!shooting_modifiers_available && !teleport_gun);
        if (ImGui::Checkbox(text(Text::TeleportGun), &teleport_gun))
            game_features::set_teleport_gun_enabled(teleport_gun);
        ImGui::EndDisabled();
        bool auto_walk = game_features::auto_walk_enabled();
        ImGui::BeginDisabled(!game_features::auto_walk_available());
        if (ImGui::Checkbox(text(Text::AutoWalk), &auto_walk)) game_features::set_auto_walk_enabled(auto_walk);
        ImGui::EndDisabled();
        bool drunk_effect = game_features::drunk_effect_enabled();
        ImGui::BeginDisabled(!game_features::drunk_effect_available());
        if (ImGui::Checkbox(text(Text::DrunkEffect), &drunk_effect))
            game_features::set_drunk_effect_enabled(drunk_effect);
        ImGui::EndDisabled();
        bool first_person = game_features::first_person_enabled();
        ImGui::BeginDisabled(!game_features::first_person_available());
        if (ImGui::Checkbox(text(Text::FirstPersonCamera), &first_person))
            game_features::set_first_person_enabled(first_person);
        ImGui::EndDisabled();
        const bool focus_available = native_invoker::ready() && focus_lock::available();
        ImGui::BeginDisabled(!focus_available);
        bool no_focus_drain = focus_lock::enabled();
        if (ImGui::Checkbox(text(Text::InfiniteFocus), &no_focus_drain) &&
            !focus_lock::set_enabled(no_focus_drain)) {
            game_features::report_status(Text::InfiniteFocusFailed);
        }
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(focus_available ? Text::InfiniteFocusHelp : Text::InfiniteFocusUnavailable));
        ImGui::SeparatorText(text(Text::PlayerCombatSection));
        ImGui::BeginDisabled(!game_features::launch_upward_available());
        if (ImGui::Button(text(Text::LaunchUpward))) game_features::launch_upward();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::jump_player_available());
        if (ImGui::Button(text(Text::PlayerJump))) game_features::jump_player();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::suicide_player_available());
        ImGui::SameLine();
        if (ImGui::Button(text(Text::PlayerSuicide))) game_features::suicide_player();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::extinguish_player_available());
        ImGui::SameLine();
        if (ImGui::Button(text(Text::PlayerExtinguish))) game_features::extinguish_player();
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!game_features::player_accuracy_available());
        if (ImGui::SliderInt(text(Text::PlayerAccuracy), &player_accuracy_, 0, 100))
            game_features::set_player_accuracy(player_accuracy_);
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!game_features::player_sweat_available());
        if (ImGui::SliderFloat(text(Text::PlayerSweat), &player_sweat_, 0.0f, 100.0f, "%.0f"))
            game_features::set_player_sweat(player_sweat_);
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::PlayerMovementSection));
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        if (ImGui::SliderFloat(text(Text::MoveRate), &move_rate_, 0.2f, 5.0f, "%.1fx"))
            game_features::set_move_rate_multiplier(move_rate_);
        bool fast_run = game_features::fast_run_enabled();
        ImGui::BeginDisabled(!game_features::move_rate_available() || game_features::fast_run_pending());
        if (ImGui::Checkbox(text(Text::FastRun), &fast_run)) game_features::set_fast_run_enabled(fast_run);
        ImGui::EndDisabled();
        bool no_gravity = game_features::no_gravity_enabled();
        ImGui::BeginDisabled(!game_features::no_gravity_available() || game_features::no_gravity_pending());
        if (ImGui::Checkbox(text(Text::NoGravity), &no_gravity))
            game_features::set_no_gravity_enabled(no_gravity);
        ImGui::EndDisabled();
        bool entity_no_gravity = trainer_features::enabled(trainer_features::Toggle::EntityGravity);
        ImGui::BeginDisabled(!trainer_features::available(trainer_features::Toggle::EntityGravity));
        if (ImGui::Checkbox(text(Text::EntityNoGravity), &entity_no_gravity))
            trainer_features::set_enabled(trainer_features::Toggle::EntityGravity, entity_no_gravity);
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::PlayerProtectionSection));
        ImGui::BeginDisabled(!trainer_features::armour_available());
        if (ImGui::Button(text(Text::RefillArmour))) trainer_features::refill_armour();
        ImGui::EndDisabled();
        for (const auto feature : {trainer_features::Toggle::NoRagdoll, trainer_features::Toggle::Invisible,
                trainer_features::Toggle::InfiniteBreath, trainer_features::Toggle::Noclip}) {
            const auto label = feature == trainer_features::Toggle::NoRagdoll ? Text::NoRagdoll :
                feature == trainer_features::Toggle::Invisible ? Text::Invisible :
                feature == trainer_features::Toggle::InfiniteBreath ? Text::InfiniteBreath :
                Text::Noclip;
            bool enabled = trainer_features::enabled(feature);
            const bool feature_available = trainer_features::available(feature);
            ImGui::BeginDisabled(!feature_available);
            if (ImGui::Checkbox(text(label), &enabled)) trainer_features::set_enabled(feature, enabled);
            ImGui::EndDisabled();
        }
        for (const auto feature : {trainer_features::Toggle::AutoHeal, trainer_features::Toggle::NoDamage,
                trainer_features::Toggle::FreezePosition, trainer_features::Toggle::NoCollision,
                trainer_features::Toggle::OnlyPlayerDamage}) {
            const auto label = feature == trainer_features::Toggle::AutoHeal ? Text::AutoHeal :
                feature == trainer_features::Toggle::NoDamage ? Text::NoDamage :
                feature == trainer_features::Toggle::FreezePosition ? Text::FreezePosition :
                feature == trainer_features::Toggle::NoCollision ? Text::NoCollision : Text::OnlyPlayerDamage;
            bool enabled = trainer_features::enabled(feature);
            ImGui::BeginDisabled(!trainer_features::available(feature));
            if (ImGui::Checkbox(text(label), &enabled)) trainer_features::set_enabled(feature, enabled);
            ImGui::EndDisabled();
        }
        if (trainer_features::enabled(trainer_features::Toggle::Noclip)) {
            if (ImGui::SliderFloat(text(Text::NoclipSpeed), &noclip_speed_, 1.0f, 100.0f, "%.1f"))
                trainer_features::set_noclip_speed(noclip_speed_);
            ImGui::TextWrapped("%s", text(Text::NoclipHelp));
        }
        const bool invincible = game_features::invincibility_enabled();
        ImGui::TextUnformatted(text(Text::Invincibility));
        ImGui::TextColored(invincible ? ImVec4(0.38f, 0.88f, 0.56f, 1.0f)
                                      : ImVec4(0.68f, 0.70f, 0.75f, 1.0f),
            "%s", text(invincible ? Text::On : Text::Off));
        ImGui::BeginDisabled(!game_features::invincibility_available());
        if (ImGui::Button(text(invincible ? Text::DisableInvincibility : Text::EnableInvincibility))) {
            game_features::toggle_invincibility();
        }
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::InvincibilityHelp));
        ImGui::SeparatorText(text(Text::PlayerActionsSection));
        ImGui::SeparatorText(text(Text::PedSpawnSection));
        ImGui::BeginDisabled(!trainer_features::spawn_player_clone_available() ||
            trainer_features::ped_spawn_pending());
        if (ImGui::Button(text(Text::PedCloneCurrent))) trainer_features::spawn_player_clone();
        ImGui::EndDisabled();
        ImGui::InputText(text(Text::PedModelName), ped_model_name_, sizeof(ped_model_name_));
        ImGui::BeginDisabled(!trainer_features::ped_spawn_available() ||
            trainer_features::ped_spawn_pending() || ped_model_name_[0] == '\0');
        if (ImGui::Button(text(Text::PedSpawnButton)))
            trainer_features::spawn_ped(ped_model_name_);
        ImGui::EndDisabled();
        ImGui::Text(text(Text::PedSpawnCount),
            static_cast<unsigned>(trainer_features::spawned_ped_count()));
        ImGui::SameLine();
        ImGui::BeginDisabled(!trainer_features::ped_spawn_available() ||
            (!trainer_features::ped_spawn_pending() && trainer_features::spawned_ped_count() == 0));
        if (ImGui::Button(text(Text::PedSpawnCleanup)))
            trainer_features::delete_spawned_peds();
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::PedSpawnHelp));
        ImGui::Spacing();
        ImGui::BeginDisabled(!game_features::stamina_available());
        if (ImGui::Button(text(Text::RestoreStamina))) game_features::restore_stamina();
        ImGui::SameLine();
        bool infinite_stamina = game_features::infinite_stamina_enabled();
        if (ImGui::Checkbox(text(Text::InfiniteStamina), &infinite_stamina))
            game_features::set_infinite_stamina(infinite_stamina);
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::InfiniteStaminaHelp));
        ImGui::BeginDisabled(!game_features::get_unstuck_available());
        if (ImGui::Button(text(Text::GetUnstuck))) game_features::get_unstuck();
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::GetUnstuckHelp));
        ImGui::BeginDisabled(!game_features::secondary_player_available());
        if (ImGui::Button(text(Text::BringSecondaryPlayer))) game_features::bring_secondary_player(spawn_distance_);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::TeleportToSecondaryPlayer))) game_features::teleport_to_secondary_player();
        ImGui::EndDisabled();
        if (ImGui::CollapsingHeader(text(Text::StaminaModifiers))) {
            ImGui::SliderFloat(text(Text::StaminaDepletion), &stamina_depletion_, 0.0f, 5.0f, "%.2fx");
            ImGui::SliderFloat(text(Text::StaminaRecharge), &stamina_recharge_, 0.0f, 5.0f, "%.2fx");
            ImGui::BeginDisabled(!game_features::stamina_modifiers_available());
            if (ImGui::Button(text(Text::ApplyStaminaModifiers))) {
                game_features::set_stamina_modifiers(stamina_depletion_, stamina_recharge_);
            }
            ImGui::SameLine();
            if (ImGui::Button(text(Text::RestoreStaminaModifiers))) game_features::reset_stamina_modifiers();
            ImGui::EndDisabled();
        }
        ImGui::SeparatorText(text(Text::PlayerWantedSection));
        ImGui::BeginDisabled(!game_features::wanted_level_available());
        if (ImGui::Button(text(Text::ClearWantedLevel))) game_features::clear_wanted_level();
        ImGui::EndDisabled();
        if (const auto wanted_level = game_features::player_wanted_level())
            ImGui::Text(text(Text::CurrentWantedLevel), *wanted_level);
        ImGui::BeginDisabled(!game_features::never_wanted_available() || game_features::never_wanted_pending());
        if (ImGui::Button(text(game_features::never_wanted_enabled() ?
                Text::DisableNeverWanted : Text::EnableNeverWanted)))
            game_features::toggle_never_wanted();
        ImGui::EndDisabled();
        for (std::size_t index = 0; index < std::size(player_policy_keys_); ++index) {
            const auto policy = static_cast<game_features::PlayerPolicy>(index);
            bool enabled = game_features::player_policy_enabled(policy);
            ImGui::BeginDisabled(!game_features::player_policy_available(policy));
            if (ImGui::Checkbox(text(player_policy_keys_[index]), &enabled))
                game_features::set_player_policy_enabled(policy, enabled);
            ImGui::EndDisabled();
        }
        ImGui::SliderInt(text(Text::WantedLevel), &wanted_level_, 0, 5);
        ImGui::BeginDisabled(!game_features::wanted_level_available());
        if (ImGui::Button(text(Text::SetWantedLevel))) {
            game_features::set_wanted_level(wanted_level_);
        }
        ImGui::EndDisabled();
        ImGui::SliderInt(text(Text::MaxWantedLevel), &max_wanted_level_, 0, 6);
        ImGui::BeginDisabled(!game_features::wanted_level_available());
        if (ImGui::Button(text(Text::ApplyWantedLevel))) {
            game_features::set_max_wanted_level(max_wanted_level_);
        }
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::PlayerEconomySection));
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::InputScalar(text(Text::CashAmount), ImGuiDataType_S64, &cash_amount_);
        ImGui::BeginDisabled(!player_progress::cash_transactions_available() ||
            player_progress::cash_busy() || cash_amount_ <= 0 || cash_amount_ > 10000000);
        if (ImGui::Button(text(Text::AddCash))) player_progress::add_cash(cash_amount_);
        ImGui::EndDisabled();
        const auto runtime_status = utf8(native_invoker::status());
        ImGui::TextWrapped(text(Text::NativeRuntime), runtime_status.c_str());
    }

    void draw_attributes_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::SeparatorText(text(Text::PlayerProgressSection));
        ImGui::TextWrapped("%s", text(Text::ProgressHelp));
        ImGui::RadioButton(text(Text::CharacterLucia), &progress_character_, 0);
        ImGui::SameLine();
        ImGui::RadioButton(text(Text::CharacterJason), &progress_character_, 1);
        const Text labels[]{Text::AttributeHealth, Text::AttributeStamina, Text::AttributeMelee, Text::AttributeFocus};
        for (int i = 0; i < 4; ++i)
            ImGui::SliderInt(text(labels[i]), &attribute_ranks_[progress_character_][i], 0, 100);
        ImGui::BeginDisabled(!player_progress::attributes_available());
        if (ImGui::Button(text(Text::ApplyAttributes)))
            player_progress::set_attributes(progress_character_, attribute_ranks_[progress_character_]);
        ImGui::EndDisabled();
        ImGui::SliderInt(text(Text::CriminalRecord), &criminal_record_[progress_character_], 0, 3);
        ImGui::BeginDisabled(!player_progress::criminal_record_available());
        if (ImGui::Button(text(Text::ApplyCriminalRecord)))
            player_progress::set_criminal_record(progress_character_, criminal_record_[progress_character_]);
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::RelationshipPoints));
        ImGui::SliderInt(text(Text::RelationshipPoints), &relationship_points_, 0, 100);
        ImGui::BeginDisabled(!player_progress::relationship_available());
        if (ImGui::Button(text(Text::ApplyRelationship))) player_progress::set_relationship(relationship_points_);
        ImGui::EndDisabled();
    }

    void draw_vehicle_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::SeparatorText(text(Text::VehicleStatusSection));
        if (ImGui::Checkbox(text(Text::VehicleSpeedometerOverlay), &overlay_enabled_))
            save_preference(L"VehicleSpeedometerOverlay", overlay_enabled_ ? 1u : 0u);
        if (ImGui::BeginCombo(text(Text::VehicleSpeedUnit),
                text(speed_unit_ == 0 ? Text::Mph : Text::Kmh))) {
            if (ImGui::Selectable(text(Text::Mph), speed_unit_ == 0)) {
                speed_unit_ = 0;
                save_preference(L"VehicleSpeedUnit", 0);
            }
            if (ImGui::Selectable(text(Text::Kmh), speed_unit_ == 1)) {
                speed_unit_ = 1;
                save_preference(L"VehicleSpeedUnit", 1);
            }
            ImGui::EndCombo();
        }
        if (const auto speed_kmh = trainer_features::current_vehicle_speed_kmh()) {
            const auto speed = speed_unit_ == 0 ? *speed_kmh * (1.0f / 1.609344f) : *speed_kmh;
            ImGui::Text(text(speed_unit_ == 0 ? Text::VehicleSpeedMph : Text::VehicleSpeedKmh), speed);
        }
        if (const auto condition = trainer_features::current_vehicle_engine_condition())
            ImGui::Text(text(Text::VehicleEngineCondition), condition->current, condition->maximum,
                100.0f * condition->current / condition->maximum);
        ImGui::SeparatorText(text(Text::SpawnVehicleSection));
        if (ImGui::BeginCombo(text(Text::SpawnCategory), spawn_category_ < 0 ? text(Text::SpawnAllCategories) :
                text(vehicle_spawn::category_name(static_cast<std::size_t>(spawn_category_))))) {
            if (ImGui::Selectable(text(Text::SpawnAllCategories), spawn_category_ < 0)) spawn_category_ = -1;
            for (std::size_t i = 0; i < vehicle_spawn::category_count(); ++i)
                if (ImGui::Selectable(text(vehicle_spawn::category_name(i)), spawn_category_ == static_cast<int>(i)))
                    spawn_category_ = static_cast<int>(i);
            ImGui::EndCombo();
        }
        ImGui::InputText(text(Text::SpawnSearch), spawn_search_, sizeof(spawn_search_));
        const auto matches = [this](std::size_t index) {
            return (spawn_category_ < 0 || vehicle_spawn::preset_category(index) == static_cast<std::size_t>(spawn_category_)) &&
                vehicle_spawn::preset_matches(index, spawn_search_);
        };
        const auto model_count = vehicle_spawn::preset_count();
        std::vector<std::size_t> matching_list;
        for (std::size_t i = 1; i < model_count; ++i)
            if (matches(i)) matching_list.push_back(i);
        const auto matching_models = static_cast<unsigned>(matching_list.size());
        ImGui::TextDisabled(text(Text::SpawnModelCount), matching_models,
            static_cast<unsigned>(model_count - 1));
        ImGui::BeginDisabled(!vehicle_spawn::runtime_catalog_available() ||
            vehicle_spawn::runtime_catalog_refresh_pending() || vehicle_spawn::busy());
        if (ImGui::Button(text(Text::RefreshRuntimeVehicleCatalog))) vehicle_spawn::refresh_runtime_catalog();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!vehicle_spawn::collect_nearby_vehicle_models_available());
        if (ImGui::Button(text(Text::CollectNearbyVehicleModels))) vehicle_spawn::collect_nearby_vehicle_models();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (vehicle_spawn::runtime_catalog_refresh_pending()) {
            ImGui::TextDisabled("%s", text(Text::RuntimeVehicleCatalogPending));
        } else {
            ImGui::TextDisabled(text(Text::RuntimeVehicleCatalogCount),
                static_cast<unsigned>(vehicle_spawn::runtime_catalog_count()));
        }
        // Vehicle list on the left, the selected vehicle's picture on the right.
        const float panel_height = std::clamp(ImGui::GetContentRegionAvail().x * 0.36f,
            240.0f * dpi_scale_, 380.0f * dpi_scale_);
        constexpr auto table_flags = ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV;
        if (ImGui::BeginTable("vehicle-picker", 2, table_flags)) {
            ImGui::TableSetupColumn("list", ImGuiTableColumnFlags_WidthStretch, 0.42f);
            ImGui::TableSetupColumn("picture", ImGuiTableColumnFlags_WidthStretch, 0.58f);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            if (ImGui::BeginChild("vehicle-list", ImVec2(0, panel_height), ImGuiChildFlags_Borders)) {
                if (ImGui::Selectable(text(Text::SpawnCurrentModel), spawn_preset_ == 0)) spawn_preset_ = 0;
                ImGui::Separator();
                if (!matching_models) ImGui::TextDisabled("%s", text(Text::SpawnNoMatches));
                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(matching_list.size()));
                if (spawn_preset_ > 0) {
                    const auto selected = std::find(matching_list.begin(), matching_list.end(), spawn_preset_);
                    if (selected != matching_list.end())
                        clipper.IncludeItemByIndex(static_cast<int>(selected - matching_list.begin()));
                }
                while (clipper.Step()) {
                    for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                        const auto i = matching_list[static_cast<std::size_t>(row)];
                        ImGui::PushID(static_cast<int>(i));
                        const bool has_picture = pictures_.has(vehicle_spawn::preset_internal_name(i));
                        if (!has_picture) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                        const bool marked = selected_vehicles_.count(i) != 0;
                        if (ImGui::Selectable(vehicle_spawn::preset_name(i, language_), spawn_preset_ == i || marked,
                                ImGuiSelectableFlags_AllowDoubleClick))
                            click_vehicle(i, matching_list);
                        if (!has_picture) ImGui::PopStyleColor();
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s", vehicle_spawn::preset_internal_name(i),
                            text(Text::VehiclePictureCardHint));
                        ImGui::PopID();
                    }
                }
            }
            ImGui::EndChild();
            if (selected_vehicles_.empty()) ImGui::TextDisabled("%s", text(Text::VehicleSelectionHint));
            else ImGui::Text(text(Text::VehicleSelectionCount), static_cast<unsigned>(selected_vehicles_.size()));
            ImGui::TableSetColumnIndex(1);
            if (ImGui::BeginChild("vehicle-picture", ImVec2(0, panel_height))) {
                const float picture_width = ImGui::GetContentRegionAvail().x;
                const float picture_height = std::min(picture_width * 9.0f / 16.0f,
                    panel_height - ImGui::GetFrameHeightWithSpacing() * 2.0f - ImGui::GetTextLineHeightWithSpacing());
                const char* internal_name = vehicle_spawn::preset_internal_name(spawn_preset_);
                draw_picture_box(internal_name, ImVec2(picture_width, std::max(picture_height, 60.0f)), false,
                    spawn_preset_ == 0 ? text(Text::SpawnCurrentModel) : text(Text::VehiclePictureMissing));
                ImGui::TextUnformatted(vehicle_spawn::preset_name(spawn_preset_, language_));
                if (spawn_preset_ > 0) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("(%s)", internal_name);
                }
                ImGui::BeginDisabled(spawn_preset_ == 0 || capture_at_ != 0);
                if (ImGui::Button(text(pictures_.has(internal_name) ? Text::VehiclePictureRetake : Text::VehiclePictureTake)))
                    schedule_picture_capture(spawn_preset_, 0);
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("%s", text(Text::VehiclePictureTakeHelp));
                ImGui::SameLine();
                {
                    std::vector<std::size_t> targets(selected_vehicles_.begin(), selected_vehicles_.end());
                    if (targets.empty() && spawn_preset_ > 0) targets.push_back(spawn_preset_);
                    unsigned deletable{};
                    for (const auto index : targets)
                        if (pictures_.has(vehicle_spawn::preset_internal_name(index))) ++deletable;
                    char delete_label[96]{};
                    if (selected_vehicles_.empty()) std::snprintf(delete_label, sizeof(delete_label), "%s",
                        text(Text::VehiclePictureDelete));
                    else std::snprintf(delete_label, sizeof(delete_label), text(Text::VehiclePictureDeleteSelected), deletable);
                    ImGui::BeginDisabled(!deletable || capture_at_ != 0);
                    if (ImGui::Button(delete_label)) {
                        unsigned removed{};
                        for (const auto index : targets)
                            if (pictures_.remove(vehicle_spawn::preset_internal_name(index))) ++removed;
                        game_features::report_status(removed ? Text::VehiclePictureDeleted : Text::ActionFailed);
                    }
                    ImGui::EndDisabled();
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                        ImGui::SetTooltip("%s", text(Text::VehiclePictureDeleteHelp));
                }
                ImGui::SameLine();
                if (ImGui::Button(text(Text::VehiclePictureOpenFolder)) && !pictures_.open_folder())
                    game_features::report_status(Text::ActionFailed);
                ImGui::SameLine();
                ImGui::TextDisabled(text(Text::VehiclePictureCount), static_cast<unsigned>(pictures_.count()));
            }
            ImGui::EndChild();
            ImGui::EndTable();
        }
        if (ImGui::Checkbox(text(Text::VehiclePictureAutoCapture), &picture_auto_capture_))
            save_preference(L"VehiclePictureAutoCapture", picture_auto_capture_ ? 1u : 0u);
        if (photo_state_ != PhotoState::Idle) {
            const auto total = photo_queue_.size();
            const auto current = std::min(photo_next_ + 1, total);
            ImGui::Text(text(Text::VehiclePhotoSessionProgress), static_cast<unsigned>(current),
                static_cast<unsigned>(total), current ? vehicle_spawn::preset_name(photo_queue_[current - 1], language_) : "");
            ImGui::ProgressBar(total ? static_cast<float>(photo_next_) / static_cast<float>(total) : 0.0f);
            if (ImGui::Button(text(Text::VehiclePhotoSessionStop))) stop_photo_session(Text::VehiclePhotoSessionStopped);
        } else {
            unsigned missing{};
            for (const auto index : matching_list)
                if (photo_retake_ || !pictures_.has(vehicle_spawn::preset_internal_name(index))) ++missing;
            ImGui::Checkbox(text(Text::VehiclePhotoRetake), &photo_retake_);
            ImGui::SetNextItemWidth(200.0f * dpi_scale_);
            if (ImGui::SliderFloat(text(Text::VehiclePhotoDistance), &photo_distance_, 5.0f, 30.0f, "%.0f m"))
                save_preference(L"VehiclePhotoDistance", static_cast<DWORD>(photo_distance_ + 0.5f));
            struct AnglePreset { Text label; float degrees; };
            constexpr AnglePreset angle_presets[]{
                {Text::VehiclePhotoAngleLeft, 90.0f}, {Text::VehiclePhotoAngleRight, 270.0f},
                {Text::VehiclePhotoAngleFront, 180.0f}, {Text::VehiclePhotoAngleRear, 0.0f},
                {Text::VehiclePhotoAngleFrontLeft, 135.0f}, {Text::VehiclePhotoAngleFrontRight, 225.0f},
            };
            const auto current_angle = std::find_if(std::begin(angle_presets), std::end(angle_presets),
                [this](const AnglePreset& preset) { return std::abs(preset.degrees - photo_angle_) < 0.5f; });
            ImGui::SetNextItemWidth(200.0f * dpi_scale_);
            if (ImGui::BeginCombo(text(Text::VehiclePhotoAngle), current_angle != std::end(angle_presets) ?
                    text(current_angle->label) : text(Text::VehiclePhotoAngleCustom))) {
                for (const auto& preset : angle_presets) {
                    if (ImGui::Selectable(text(preset.label), &preset == current_angle)) {
                        photo_angle_ = preset.degrees;
                        save_preference(L"VehiclePhotoAngle", static_cast<DWORD>(photo_angle_ + 0.5f));
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(200.0f * dpi_scale_);
            if (ImGui::SliderFloat(text(Text::VehiclePhotoRotation), &photo_angle_, 0.0f, 359.0f, "%.0f\xC2\xB0"))
                save_preference(L"VehiclePhotoAngle", static_cast<DWORD>(photo_angle_ + 0.5f));
            const bool use_selection = !selected_vehicles_.empty();
            const auto run_count = use_selection ? static_cast<unsigned>(selected_vehicles_.size()) : missing;
            ImGui::BeginDisabled(!run_count || !vehicle_spawn::available() || !vehicle_spawn::delete_last_spawned_available() ||
                vehicle_spawn::busy() || capture_at_ != 0);
            char label[160]{};
            std::snprintf(label, sizeof(label), text(use_selection ? Text::VehiclePhotoSessionStartSelected :
                photo_retake_ ? Text::VehiclePhotoSessionStartAll : Text::VehiclePhotoSessionStart), run_count);
            if (ImGui::Button(label)) {
                if (use_selection) {
                    // Selected vehicles are photographed even when they already have a picture.
                    std::vector<std::size_t> chosen;
                    for (const auto index : matching_list) if (selected_vehicles_.count(index)) chosen.push_back(index);
                    for (const auto index : selected_vehicles_)
                        if (std::find(chosen.begin(), chosen.end(), index) == chosen.end()) chosen.push_back(index);
                    const bool retake = photo_retake_;
                    photo_retake_ = true;
                    start_photo_session(game_, chosen);
                    photo_retake_ = retake;
                } else {
                    start_photo_session(game_, matching_list);
                }
            }
            ImGui::EndDisabled();
            if (use_selection) {
                ImGui::SameLine();
                if (ImGui::Button(text(Text::VehicleSelectionClear))) selected_vehicles_.clear();
            }
            ImGui::TextWrapped("%s", text(Text::VehiclePhotoSessionHelp));
        }
        ImGui::BeginDisabled(!vehicle_spawn::available() || vehicle_spawn::busy() || vehicle_spawn::unlock_pending());
        ImGui::BeginDisabled(!vehicle_spawn::seat_available());
        ImGui::Checkbox(text(Text::EnterSpawnedVehicle), &spawn_enter_vehicle_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!vehicle_spawn::unlocked_spawn_available());
        ImGui::Checkbox(text(Text::SpawnUnlocked), &spawn_unlocked_);
        ImGui::EndDisabled();
        ImGui::SliderFloat(text(Text::SpawnDistance), &spawn_distance_, 1.0f, 50.0f, "%.0f");
        if (ImGui::Button(text(Text::SpawnVehicle)))
            vehicle_spawn::spawn(spawn_preset_, spawn_distance_, spawn_enter_vehicle_, spawn_unlocked_);
        ImGui::EndDisabled();
        if (vehicle_spawn::busy() && ImGui::Button(text(Text::StopVehicleSpawn))) vehicle_spawn::cancel();
        ImGui::TextWrapped("%s", text(Text::SpawnHelp));
        ImGui::TextWrapped("%s", text(Text::SpawnSpecialHelp));
        ImGui::SeparatorText(text(Text::VehicleMaintenanceSection));
        ImGui::BeginDisabled(!game_features::vehicle_repair_available());
        if (ImGui::Button(text(Text::RepairVehicle))) game_features::repair_current_vehicle();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::burst_vehicle_tyres_available());
        if (ImGui::Button(text(Text::BurstVehicleTyres))) game_features::burst_current_vehicle_tyres();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::explode_vehicle_available());
        if (ImGui::Button(text(Text::ExplodeVehicle))) game_features::explode_current_vehicle();
        ImGui::EndDisabled();
        bool auto_repair = trainer_features::enabled(trainer_features::Toggle::AutoRepair);
        ImGui::BeginDisabled(!trainer_features::available(trainer_features::Toggle::AutoRepair));
        if (ImGui::Checkbox(text(Text::AutoRepair), &auto_repair))
            trainer_features::set_enabled(trainer_features::Toggle::AutoRepair, auto_repair);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!trainer_features::tracker_available() || trainer_features::tracker_pending());
        if (ImGui::Button(text(Text::RemoveTracker))) trainer_features::remove_vehicle_tracker();
        ImGui::EndDisabled();
        if (trainer_features::tracker_pending()) ImGui::TextDisabled("%s", text(Text::TrackerPending));
        ImGui::BeginDisabled(!vehicle_spawn::unlocked_spawn_available() || vehicle_spawn::unlock_pending() ||
            vehicle_spawn::busy());
        if (ImGui::Button(text(Text::UnlockCurrentVehicle))) vehicle_spawn::unlock_current_vehicle();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!vehicle_spawn::warp_nearest_available() ||
            vehicle_spawn::warp_nearest_pending() || vehicle_spawn::busy());
        if (ImGui::Button(text(Text::WarpNearestVehicle))) vehicle_spawn::warp_into_nearest_vehicle();
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::WarpNearestVehicleHelp));
        ImGui::SeparatorText(text(Text::VehiclePerformanceSection));
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        if (ImGui::SliderFloat(text(Text::VehicleBoostSpeed), &vehicle_boost_speed_, 5.0f, 150.0f, "%.0f m/s"))
            game_features::set_vehicle_boost_speed(vehicle_boost_speed_);
        ImGui::BeginDisabled(!game_features::vehicle_boost_available());
        if (ImGui::Button(text(Text::VehicleBoost))) game_features::boost_current_vehicle();
        ImGui::SameLine();
        if (ImGui::Button(text(Text::VehicleStop))) game_features::stop_current_vehicle();
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!game_features::set_vehicle_power_increase_available());
        if (ImGui::SliderFloat(text(Text::VehiclePowerIncrease), &vehicle_power_increase_, 0.5f, 10.0f, "%.1f"))
            game_features::set_vehicle_power_increase(vehicle_power_increase_);
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!game_features::set_vehicle_max_speed_available());
        if (ImGui::SliderFloat(text(Text::VehicleMaxSpeed), &vehicle_max_speed_, 5.0f, 300.0f, "%.0f m/s"))
            game_features::set_vehicle_max_speed(vehicle_max_speed_);
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!game_features::set_vehicle_steer_bias_available());
        if (ImGui::SliderFloat(text(Text::VehicleSteerBias), &vehicle_steer_bias_, -1.0f, 1.0f, "%.1f"))
            game_features::set_vehicle_steer_bias(vehicle_steer_bias_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_controls_available());
        if (ImGui::Button(text(Text::EngineOn))) game_features::set_vehicle_engine(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::EngineOff))) game_features::set_vehicle_engine(false);
        ImGui::BeginDisabled(!game_features::kill_vehicle_engine_available());
        if (ImGui::Button(text(Text::KillVehicleEngine))) game_features::kill_current_vehicle_engine();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_fuel_value_available());
        if (ImGui::Button(text(Text::FillVehicleFuel))) game_features::set_current_vehicle_fuel_value(1.0f);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::EmptyVehicleFuel))) game_features::set_current_vehicle_fuel_value(0.0f);
        ImGui::EndDisabled();
        bool infinite_fuel = game_features::infinite_fuel_enabled();
        ImGui::BeginDisabled(!game_features::infinite_fuel_available() && !infinite_fuel);
        if (ImGui::Checkbox(text(Text::InfiniteFuel), &infinite_fuel))
            game_features::set_infinite_fuel_enabled(infinite_fuel);
        ImGui::EndDisabled();
        if (ImGui::Button(text(Text::CleanVehicle))) game_features::clean_current_vehicle();
        if (ImGui::Button(text(Text::DirtyVehicle))) game_features::dirty_current_vehicle();
        if (ImGui::Button(text(Text::UprightVehicle))) game_features::upright_current_vehicle();
        bool auto_upright = game_features::auto_upright_enabled();
        ImGui::BeginDisabled(!game_features::auto_upright_available() && !auto_upright);
        if (ImGui::Checkbox(text(Text::AutoUprightVehicle), &auto_upright))
            game_features::set_auto_upright_enabled(auto_upright);
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::launch_vehicle_available());
        if (ImGui::Button(text(Text::LaunchVehicle))) game_features::launch_current_vehicle();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::mark_vehicle_owned_available());
        if (ImGui::Button(text(Text::MarkVehicleOwned))) game_features::mark_current_vehicle_owned();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::extinguish_vehicle_available());
        if (ImGui::Button(text(Text::VehicleExtinguish))) game_features::extinguish_current_vehicle();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_handbrake_available());
        if (ImGui::Button(text(Text::HandbrakeOn))) game_features::set_vehicle_handbrake(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::HandbrakeOff))) game_features::set_vehicle_handbrake(false);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_burnout_available());
        if (ImGui::Button(text(Text::BurnoutOn))) game_features::set_vehicle_burnout(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::BurnoutOff))) game_features::set_vehicle_burnout(false);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_alarm_available());
        if (ImGui::Button(text(Text::AlarmOn))) game_features::set_vehicle_alarm(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::AlarmOff))) game_features::set_vehicle_alarm(false);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_seatbelt_available());
        if (ImGui::Button(text(Text::SeatbeltOn))) game_features::set_vehicle_seatbelt(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::SeatbeltOff))) game_features::set_vehicle_seatbelt(false);
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::VehicleLightingDoorsSection));
        if (ImGui::BeginCombo(text(Text::VehicleLights), text(vehicle_light_mode_keys_[vehicle_light_mode_]))) {
            for (int mode = 0; mode < static_cast<int>(std::size(vehicle_light_mode_keys_)); ++mode) {
                if (ImGui::Selectable(text(vehicle_light_mode_keys_[mode]), vehicle_light_mode_ == mode))
                    vehicle_light_mode_ = mode;
            }
            ImGui::EndCombo();
        }
        ImGui::BeginDisabled(!game_features::vehicle_lights_available());
        if (ImGui::Button(text(Text::ApplyVehicleLights)))
            game_features::set_vehicle_lights(vehicle_light_mode_);
        ImGui::EndDisabled();
        if (ImGui::BeginCombo(text(Text::VehicleDoorLock), text(vehicle_door_lock_keys_[vehicle_door_lock_]))) {
            for (int status = 0; status < static_cast<int>(std::size(vehicle_door_lock_keys_)); ++status) {
                if (ImGui::Selectable(text(vehicle_door_lock_keys_[status]), vehicle_door_lock_ == status))
                    vehicle_door_lock_ = status;
            }
            ImGui::EndCombo();
        }
        ImGui::BeginDisabled(!game_features::set_vehicle_door_lock_available());
        if (ImGui::Button(text(Text::ApplyVehicleDoorLock)))
            game_features::set_vehicle_door_lock(vehicle_door_lock_);
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::VehicleDrivingSection));
        ImGui::BeginDisabled(!game_features::set_vehicle_fullbeam_available());
        if (ImGui::Checkbox(text(Text::VehicleFullbeam), &vehicle_fullbeam_))
            game_features::set_vehicle_fullbeam(vehicle_fullbeam_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_doors_available());
        if (ImGui::Button(text(Text::OpenVehicleDoors))) game_features::open_vehicle_doors();
        ImGui::SameLine();
        if (ImGui::Button(text(Text::CloseVehicleDoors))) game_features::close_vehicle_doors();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::break_vehicle_doors_available());
        if (ImGui::Button(text(Text::BreakVehicleDoors))) game_features::break_current_vehicle_doors();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_hazards_available());
        if (ImGui::Button(text(Text::HazardsOn))) game_features::set_vehicle_hazards(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::HazardsOff))) game_features::set_vehicle_hazards(false);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_interior_light_available());
        if (ImGui::Button(text(Text::InteriorLightOn))) game_features::set_vehicle_interior_light(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::InteriorLightOff))) game_features::set_vehicle_interior_light(false);
        ImGui::EndDisabled();
        bool vehicle_no_gravity = game_features::vehicle_no_gravity_enabled();
        ImGui::BeginDisabled(!game_features::vehicle_no_gravity_available() ||
            game_features::vehicle_no_gravity_pending());
        if (ImGui::Checkbox(text(Text::VehicleNoGravity), &vehicle_no_gravity))
            game_features::set_vehicle_no_gravity_enabled(vehicle_no_gravity);
        ImGui::EndDisabled();
        bool vehicle_invisible = trainer_features::enabled(trainer_features::Toggle::VehicleInvisible);
        ImGui::BeginDisabled(!trainer_features::available(trainer_features::Toggle::VehicleInvisible));
        if (ImGui::Checkbox(text(Text::VehicleInvisible), &vehicle_invisible))
            trainer_features::set_enabled(trainer_features::Toggle::VehicleInvisible, vehicle_invisible);
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::VehicleProtectionSection));
        ImGui::SeparatorText(text(Text::VehicleExtrasSection));
        ImGui::SliderInt(text(Text::VehicleExtraId), &vehicle_extra_id_, 0, 14);
        ImGui::BeginDisabled(!game_features::vehicle_extra_available());
        if (ImGui::Button(text(Text::ToggleVehicleExtra)))
            game_features::toggle_vehicle_extra(vehicle_extra_id_);
        ImGui::EndDisabled();
        bool protected_tyres = trainer_features::enabled(trainer_features::Toggle::BulletproofTyres);
        ImGui::BeginDisabled(!trainer_features::available(trainer_features::Toggle::BulletproofTyres));
        if (ImGui::Checkbox(text(Text::BulletproofTyres), &protected_tyres))
            trainer_features::set_enabled(trainer_features::Toggle::BulletproofTyres, protected_tyres);
        ImGui::EndDisabled();
        bool invincible_vehicle = trainer_features::enabled(trainer_features::Toggle::VehicleInvincible);
        ImGui::BeginDisabled(!trainer_features::available(trainer_features::Toggle::VehicleInvincible));
        if (ImGui::Checkbox(text(Text::VehicleInvincibility), &invincible_vehicle))
            trainer_features::set_enabled(trainer_features::Toggle::VehicleInvincible, invincible_vehicle);
        ImGui::EndDisabled();
        bool nitro = trainer_features::enabled(trainer_features::Toggle::Nitro);
        ImGui::BeginDisabled(!trainer_features::available(trainer_features::Toggle::Nitro));
        if (ImGui::Checkbox(text(Text::Nitro), &nitro))
            trainer_features::set_enabled(trainer_features::Toggle::Nitro, nitro);
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::NitroHelp));
    }

    void draw_weapons_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        draw_weapon_acquisition();
        ImGui::SeparatorText(text(Text::WeaponAmmoSection));
        const auto ammo_type_count = game_features::ammo_type_count();
        const auto ammo_type_label = game_features::ammo_type_name(ammo_type_index_);
        if (ImGui::BeginCombo(text(Text::AmmoType), ammo_type_label.empty() ? "" : ammo_type_label.data())) {
            for (std::size_t index = 0; index < ammo_type_count; ++index) {
                const auto label = game_features::ammo_type_name(index);
                if (ImGui::Selectable(label.data(), ammo_type_index_ == index)) ammo_type_index_ = index;
            }
            ImGui::EndCombo();
        }
        ImGui::SliderInt(text(Text::AmmoTypeAmount), &ammo_type_amount_, 0, 9999);
        ImGui::BeginDisabled(!game_features::set_ammo_by_type_available());
        if (ImGui::Button(text(Text::SetAmmoByType)))
            game_features::set_ammo_by_type(ammo_type_index_, ammo_type_amount_);
        ImGui::EndDisabled();
        const auto collection_count = game_features::weapon_collection_count();
        const auto collection_label = game_features::weapon_collection_name(weapon_collection_index_);
        if (ImGui::BeginCombo(text(Text::WeaponCollection), collection_label.empty() ? "" : collection_label.data())) {
            for (std::size_t index = 0; index < collection_count; ++index) {
                const auto label = game_features::weapon_collection_name(index);
                if (ImGui::Selectable(label.data(), weapon_collection_index_ == index))
                    weapon_collection_index_ = index;
            }
            ImGui::EndCombo();
        }
        ImGui::BeginDisabled(!game_features::give_weapon_collection_available());
        if (ImGui::Button(text(Text::GiveWeaponCollection)))
            game_features::give_weapon_collection(weapon_collection_index_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::weapon_collection_scan_available() ||
            game_features::weapon_collection_scan_pending());
        if (ImGui::Button(text(Text::GiveLargestWeaponCollection))) game_features::give_largest_weapon_collection();
        ImGui::EndDisabled();
        if (game_features::weapon_collection_scan_pending())
            ImGui::TextWrapped("%s", text(Text::WeaponCollectionScanning));
        ImGui::SeparatorText(text(Text::WeaponActionsSection));
        ImGui::BeginDisabled(!game_features::ammo_refill_available());
        if (ImGui::Button(text(Text::RefillCurrentWeapon))) game_features::refill_current_weapon();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::fill_best_weapon_clip_available());
        if (ImGui::Button(text(Text::FillBestWeaponClip))) game_features::fill_best_weapon_clip();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::weapon_drop_available());
        if (ImGui::Button(text(Text::DropCurrentWeapon))) game_features::drop_current_weapon();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::remove_all_ammo_available());
        if (ImGui::Button(text(Text::RemoveAllAmmo))) game_features::remove_all_ammo();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::hide_carried_weapons_available());
        if (ImGui::Button(text(Text::HideCarriedWeapons))) game_features::hide_carried_weapons();
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::WeaponModifiersSection));
        bool keep_weapons_on_death = game_features::keep_weapons_on_death_enabled();
        ImGui::BeginDisabled(!game_features::keep_weapons_on_death_available());
        if (ImGui::Checkbox(text(Text::KeepWeaponsOnDeath), &keep_weapons_on_death))
            game_features::set_keep_weapons_on_death_enabled(keep_weapons_on_death);
        ImGui::EndDisabled();
        bool auto_refill = game_features::auto_refill_enabled();
        ImGui::BeginDisabled(!game_features::auto_refill_available());
        if (ImGui::Checkbox(text(Text::AutoRefillAmmo), &auto_refill))
            game_features::set_auto_refill_enabled(auto_refill);
        ImGui::EndDisabled();
        bool infinite_ammo = game_features::infinite_ammo_enabled();
        ImGui::BeginDisabled(!game_features::infinite_ammo_available());
        if (ImGui::Checkbox(text(Text::InfiniteAmmoClip), &infinite_ammo)) game_features::set_infinite_ammo(infinite_ammo);
        ImGui::EndDisabled();
        bool infinite_ammo_stock = game_features::reference_infinite_ammo_enabled();
        ImGui::BeginDisabled(!game_features::reference_infinite_ammo_available());
        if (ImGui::Checkbox(text(Text::InfiniteAmmo), &infinite_ammo_stock))
            game_features::set_reference_infinite_ammo_enabled(infinite_ammo_stock);
        ImGui::EndDisabled();
    }

    void draw_session_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::Spacing();
        ImGui::TextUnformatted(text(Text::QqGroup));
        ImGui::Text("VIctory PID  %lu", GetCurrentProcessId());
        const auto path = gta6master_log::file_path();
        if (!path.empty()) {
            ImGui::Spacing();
            ImGui::TextUnformatted(text(Text::LogFile));
            const auto log_path = utf8(path);
            ImGui::TextWrapped("%s", log_path.c_str());
        }
    }

    void draw_logs_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto lines = gta6master_log::recent();
        ImGui::BeginChild("Log output", ImVec2(0, 0), ImGuiChildFlags_Borders);
        for (const auto& line : lines) {
            ImGui::TextWrapped("%s", line.c_str());
        }
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 8.0f) {
            ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();
    }

    void draw_scripts_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        lua_scripts::draw_manager_tab(language_);
    }

    void draw_settings_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto option_index = [](UINT key) {
            const auto found = std::find(std::begin(menu_hotkey_options), std::end(menu_hotkey_options), key);
            return found == std::end(menu_hotkey_options) ? 0 :
                static_cast<int>(found - std::begin(menu_hotkey_options));
        };
        int primary_index = option_index(menu_hotkey_primary_);
        int secondary_index = option_index(menu_hotkey_secondary_);
        int waypoint_index = option_index(waypoint_hotkey_);
        bool hotkey_conflict = false;
        if (ImGui::Combo(text(Text::MenuHotkeyPrimary), &primary_index,
                menu_hotkey_names, static_cast<int>(std::size(menu_hotkey_names)))) {
            const auto selected = menu_hotkey_options[primary_index];
            if (selected != menu_hotkey_secondary_ && selected != waypoint_hotkey_) {
                menu_hotkey_primary_ = selected;
                save_preference(L"MenuHotkeyPrimary", selected);
            } else hotkey_conflict = true;
        }
        if (ImGui::Combo(text(Text::MenuHotkeySecondary), &secondary_index,
                menu_hotkey_names, static_cast<int>(std::size(menu_hotkey_names)))) {
            const auto selected = menu_hotkey_options[secondary_index];
            if (selected != menu_hotkey_primary_ && selected != waypoint_hotkey_) {
                menu_hotkey_secondary_ = selected;
                save_preference(L"MenuHotkeySecondary", selected);
            } else hotkey_conflict = true;
        }
        if (ImGui::Combo(text(Text::WaypointHotkey), &waypoint_index,
                menu_hotkey_names, static_cast<int>(std::size(menu_hotkey_names)))) {
            const auto selected = menu_hotkey_options[waypoint_index];
            if (selected != menu_hotkey_primary_ && selected != menu_hotkey_secondary_) {
                waypoint_hotkey_ = selected;
                save_preference(L"WaypointHotkey", selected);
            } else hotkey_conflict = true;
        }
        if (hotkey_conflict) ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.30f, 1.0f),
            "%s", text(Text::HotkeyConflict));
        ImGui::TextWrapped("%s", text(Text::HotkeyHelp));
        ImGui::Separator();
        ImGui::TextWrapped("The menu opens where you last dragged it.");
        ImGui::BeginDisabled(!position_saved_);
        const bool reset = ImGui::Button("Reset Window Position");
        ImGui::EndDisabled();
        if (reset) {
            position_saved_ = false;
            save_preference(L"MenuPositionSaved", 0);
            place_menu(game_);
        }
    }

    HRESULT draw() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        pictures_.begin_frame();
        if (overlay_active_) {
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
            constexpr auto overlay_flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs;
            ImGui::Begin("gta6master-speedometer", nullptr, overlay_flags);
            if (photo_state_ != PhotoState::Idle) {
                const auto total = photo_queue_.size();
                const auto current = std::min(photo_next_ + 1, total);
                ImGui::Text(text(Text::VehiclePhotoOverlayCount), static_cast<unsigned>(current),
                    static_cast<unsigned>(total), static_cast<unsigned>(total - std::min(photo_next_, total)));
                ImGui::TextDisabled("%s", current ? vehicle_spawn::preset_name(photo_queue_[current - 1], language_) : "");
                ImGui::SameLine();
                ImGui::TextDisabled("%s", text(Text::VehiclePhotoOverlayStop));
            } else if (const auto speed_kmh = trainer_features::current_vehicle_speed_kmh()) {
                const auto speed = speed_unit_ == 0 ? *speed_kmh * (1.0f / 1.609344f) : *speed_kmh;
                ImGui::Text(text(speed_unit_ == 0 ? Text::VehicleSpeedMph : Text::VehicleSpeedKmh), speed);
            } else {
                ImGui::TextDisabled("%s", text(Text::SpeedometerNoVehicle));
            }
            if (const auto condition = photo_state_ == PhotoState::Idle ?
                    trainer_features::current_vehicle_engine_condition() : std::nullopt) {
                const auto percent = std::min(100, static_cast<int>(
                    condition->current * 100.0f / condition->maximum + 0.5f));
                ImGui::SameLine();
                ImGui::Text(text(Text::VehicleEnginePercent), percent);
            }
            ImGui::End();
            ImGui::Render();
            constexpr float overlay_background[] = {0.071f, 0.078f, 0.094f, 1.0f};
            device_context_->OMSetRenderTargets(1, target_.GetAddressOf(), nullptr);
            device_context_->ClearRenderTargetView(target_.Get(), overlay_background);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            return swap_chain_->Present(0, 0);
        }
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings;
        ImGui::Begin("gta6master", nullptr, flags);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.43f, 0.85f, 0.87f, 1.0f));
        ImGui::TextUnformatted(text(Text::AppTitle));
        ImGui::PopStyleColor();
        ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x -
            ImGui::CalcTextSize(text(Text::MenuHotkeys)).x);
        ImGui::TextDisabled("%s", text(Text::MenuHotkeys));
        ImGui::Separator();
        const float footer_height = 38.0f * dpi_scale_;
        const float page_height = std::max(140.0f,
            ImGui::GetContentRegionAvail().y - footer_height - ImGui::GetStyle().ItemSpacing.y);
        ImGui::BeginChild("MenuPages", ImVec2(0.0f, page_height), ImGuiChildFlags_Borders);
        if (ImGui::BeginTabBar("Sections", ImGuiTabBarFlags_FittingPolicyScroll)) {
            if (ImGui::BeginTabItem(text(Text::PlayerTab))) {
                draw_player_tab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::AttributesTab))) {
                draw_attributes_tab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::VehicleTab))) {
                draw_vehicle_tab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Current Vehicle")) {
                draw_vehicle_shop_tab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::WeaponsTab))) {
                draw_weapons_tab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::MapTab))) {
                draw_map();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::WorldTab))) {
                draw_world();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::SessionTab))) {
                draw_session_tab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::LogsTab))) {
                draw_logs_tab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::ScriptsTab))) {
                draw_scripts_tab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::SettingsTab))) {
                draw_settings_tab();
                ImGui::EndTabItem();
            }
            lua_scripts::draw_registered_tabs();
            ImGui::EndTabBar();
        }
        ImGui::EndChild();
        ImGui::Separator();
        ImGui::BeginChild("MenuStatus", ImVec2(0.0f, footer_height), ImGuiChildFlags_Borders);
        ImGui::TextWrapped("%s", text(game_features::status()));
        ImGui::EndChild();
        ImGui::End();
        ImGui::Render();

        constexpr float background[] = {0.071f, 0.078f, 0.094f, 1.0f};
        device_context_->OMSetRenderTargets(1, target_.GetAddressOf(), nullptr);
        device_context_->ClearRenderTargetView(target_.Get(), background);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        return swap_chain_->Present(0, 0);
    }

    HINSTANCE instance_;
    HWND window_{};
    bool overlay_enabled_{};
    bool overlay_active_{};
    int wanted_level_{};
    static constexpr Text player_policy_keys_[]{Text::DisableWantedSystem, Text::EveryoneIgnorePlayer,
        Text::PoliceIgnorePlayer};
    static constexpr Text random_world_keys_[]{Text::NoRandomPolice, Text::NoRandomTrains, Text::NoRandomBoats};
    int max_wanted_level_{5};
    int player_accuracy_{100};
    std::int64_t cash_amount_{999999};
    ULONGLONG next_health_refresh_{};
    ULONGLONG next_world_refresh_{};
    ULONGLONG next_location_load_{};
    std::vector<saved_locations::Location> locations_;
    std::string selected_location_;
    char location_name_[128]{};
    bool location_file_error_{};
    int clock_hour_{12};
    int clock_minute_{};
    int clock_preset_{};
    static constexpr Text clock_preset_keys_[]{Text::ClockPresetDawn, Text::ClockPresetMorning,
        Text::ClockPresetNoon, Text::ClockPresetAfternoon, Text::ClockPresetDusk, Text::ClockPresetMidnight};
    float wind_direction_{};
    float clock_speed_{1.0f};
    float time_scale_{1.0f};
    float world_area_radius_{30.0f};
    float teleport_step_{5.0f};
    float coordinate_x_{};
    float coordinate_y_{};
    float coordinate_z_{50.0f};
    float target_heading_{};
    bool coordinate_copy_pending_{};
    ULONGLONG coordinate_copy_started_{};
    int gravity_level_{};
    static constexpr Text gravity_level_keys_[]{Text::GravityNormal, Text::GravityLow,
        Text::GravityVeryLow, Text::GravityNone};
    float camera_shake_amplitude_{};
    float timecycle_strength_{1.0f};
    int world_explosion_type_{};
    float traffic_density_{1.0f};
    float pedestrian_density_{1.0f};
    float stamina_depletion_{1.0f};
    float noclip_speed_{10.0f};
    int progress_character_{};
    int attribute_ranks_[2][4]{{100, 100, 100, 100}, {100, 100, 100, 100}};
    int criminal_record_[2]{};
    int relationship_points_{50};
    std::size_t spawn_preset_{};
    int spawn_category_{-1};
    char spawn_search_[128]{};
    char ped_model_name_[64]{};
    float spawn_distance_{6.0f};
    float vehicle_boost_speed_{40.0f};
    float vehicle_power_increase_{1.0f};
    float vehicle_max_speed_{80.0f};
    float vehicle_steer_bias_{};
    bool spawn_enter_vehicle_{};
    bool spawn_unlocked_{};
    int speed_unit_{1};
    bool position_saved_{};
    POINT position_{};
    UINT menu_hotkey_primary_{VK_INSERT};
    UINT menu_hotkey_secondary_{VK_HOME};
    UINT waypoint_hotkey_{VK_END};
    const WeaponPreset* selected_weapon_{};
    int weapon_category_{-1};
    int weapon_ammo_amount_{30};
    std::size_t ammo_type_index_{};
    int ammo_type_amount_{250};
    std::size_t weapon_collection_index_{1};
    ImGuiTextFilter weapon_filter_;
    float stamina_recharge_{1.0f};
    float move_rate_{1.5f};
    float player_sweat_{};
    int player_max_health_{200};
    float health_recharge_multiplier_{1.0f};
    int player_opacity_{255};
    int player_vital_index_{};
    float player_vital_fraction_{1.0f};
    int vehicle_extra_id_{};
    int vehicle_light_mode_{};
    int vehicle_door_lock_{};
    bool vehicle_fullbeam_{};
    static constexpr Text vehicle_light_mode_keys_[]{Text::VehicleLightsNormal, Text::VehicleLightsOff,
        Text::VehicleLightsOn, Text::VehicleLightsOnThree};
    static constexpr Text vehicle_door_lock_keys_[]{Text::VehicleDoorLockNone, Text::VehicleDoorLockUnlocked,
        Text::VehicleDoorLockLocked, Text::VehicleDoorLockPlayer, Text::VehicleDoorLockPlayerInside};
    std::uint32_t selected_weather_{};
    bool class_registered_{};
    bool win32_ready_{};
    bool dx11_ready_{};
    bool chinese_font_available_{};
    i18n::Language language_{i18n::Language::English};
    int width_{};
    int height_{};
    int buffer_width_{};
    int buffer_height_{};
    float dpi_scale_{};
    ImGuiContext* context_{};
    ComPtr<IDXGISwapChain> swap_chain_;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> device_context_;
    ComPtr<ID3D11RenderTargetView> target_;
    vehicle_pictures::Library pictures_;
    bool picture_auto_capture_{true};
    std::uint32_t seen_spawn_serial_{};
    ULONGLONG capture_at_{};
    std::size_t capture_preset_{};
    bool capture_hidden_{};
    bool capture_reopen_menu_{};
    bool capture_reopen_overlay_{};
    enum class PhotoState { Idle, Spawn, WaitSpawn, WaitCapture };
    PhotoState photo_state_{PhotoState::Idle};
    std::vector<std::size_t> photo_queue_;
    std::size_t photo_next_{};
    std::size_t photo_saved_{};
    bool photo_retake_{};
    std::set<std::size_t> selected_vehicles_;
    std::size_t selection_anchor_{};
    float photo_distance_{10.0f};
    float photo_angle_{90.0f};
    std::uint32_t photo_serial_{};
    ULONGLONG photo_started_{};
    ULONGLONG photo_wait_until_{};
    ULONGLONG photo_settle_at_{};
    bool escape_armed_{};
    HWND game_{};
};

DWORD run_session(HINSTANCE instance) {
    gta6master_log::initialize();
    gta6master_log::write("gta6master session started in VIctory PID " +
        std::to_string(GetCurrentProcessId()) + ".");
    const auto pid = GetCurrentProcessId();
    Handle map(OpenFileMappingW(FILE_MAP_WRITE, FALSE, ipc_name(pid, L".state").c_str()));
    Handle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, ipc_name(pid, L".ready").c_str()));
    Handle stop(OpenEventW(SYNCHRONIZE, FALSE, ipc_name(pid, L".stop").c_str()));
    if (!map || !ready || !stop) {
        gta6master_log::write("Startup failed: loader IPC objects could not be opened.");
        gta6master_log::shutdown();
        return 1;
    }
    SessionView session(map.value, FILE_MAP_WRITE);
    if (!session.data) {
        gta6master_log::write("Startup failed: loader IPC memory could not be mapped.");
        gta6master_log::shutdown();
        return 1;
    }

    const auto report = [&](Startup status) {
        InterlockedExchange(&session.data->startup, static_cast<LONG>(status));
        SetEvent(ready.value);
    };
    const auto game = reinterpret_cast<HWND>(session.data->game_window);
    DWORD owner{};
    GetWindowThreadProcessId(game, &owner);
    if (owner != pid) {
        gta6master_log::write("Startup failed: game window owner does not match the VIctory PID.");
        report(Startup::InvalidWindow);
        gta6master_log::shutdown();
        return 1;
    }
    Menu menu(instance);
    if (!menu.initialize(game)) {
        gta6master_log::write("Startup failed: menu renderer initialization failed.");
        report(Startup::GraphicsError);
        gta6master_log::shutdown();
        return 1;
    }
    gta6master_log::write("gta6master menu initialized.");
    lua_scripts::initialize();
    report(Startup::Ready);
    std::thread runtime_thread([] { native_invoker::initialize(); });
    menu.run(game, stop.value);
    lua_scripts::shutdown();
    if (runtime_thread.joinable()) runtime_thread.join();
    if (!game_features::shutdown()) gta6master_log::write("Timed out restoring temporary trainer settings before unload.");
    gta6master_log::write("gta6master menu session is stopping.");
    const bool stopped = native_invoker::shutdown();
    if (!stopped) gta6master_log::write("Native hook shutdown failed; the DLL remains pinned.");
    gta6master_log::shutdown();
    return stopped ? 0 : 2;
}

DWORD WINAPI session_thread(void* instance) {
    const auto module = static_cast<HINSTANCE>(instance);
    const auto result = run_session(module);
    if (result == 2) {
        HMODULE pinned{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&session_thread), &pinned);
    }
    FreeLibraryAndExitThread(module, result);
}

} // namespace

BOOL APIENTRY DllMain(HINSTANCE instance, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        // Windows calls the worker after DLL_PROCESS_ATTACH returns. Keep all
        // window, graphics and session initialization outside the loader lock.
        const HANDLE thread = CreateThread(nullptr, 0, session_thread, instance, 0, nullptr);
        if (!thread) return FALSE;
        CloseHandle(thread);
    }
    return TRUE;
}
