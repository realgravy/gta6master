#pragma once
// Vehicle pictures for the spawn menu. Pictures are ordinary image files named after the
// model's internal name (for example "buffalo.png") in %LOCALAPPDATA%\gta6master\vehicle_pictures.
// The menu can take them from the game window, and users can drop in their own PNG/JPG/BMP files.
// Everything here runs on the menu thread.

#include <d3d11.h>
#include <wrl/client.h>
#include <cstdint>
#include <string>
#include <unordered_map>

#include <imgui.h>

namespace vehicle_pictures {

struct Picture {
    ImTextureID texture{};
    float width{}, height{};
    explicit operator bool() const noexcept { return texture != ImTextureID{}; }
};

class Library {
public:
    bool initialize(ID3D11Device* device);
    void shutdown();

    // Call once per drawn frame: rescans the folder now and then and resets the load budget.
    void begin_frame();
    // Returns the picture for a model internal name, loading it if the per-frame budget allows.
    Picture get(const char* internal_name);
    bool has(const char* internal_name);
    std::size_t count() const noexcept { return files_.size(); }

    // Saves the game window's current view as the picture for this model.
    bool capture(HWND game, const char* internal_name);
    // Moves every picture file of this model to the Recycle Bin.
    bool remove(const char* internal_name);
    bool open_folder() const;
    const std::wstring& folder() const noexcept { return folder_; }

private:
    struct File {
        std::wstring path;
        std::uint64_t write_time{};
    };
    struct Texture {
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
        float width{}, height{};
        std::uint64_t write_time{};
        bool failed{};
    };

    void rescan();
    bool load(const File& file, Texture& texture);

    ID3D11Device* device_{};
    void* factory_{}; // IWICImagingFactory*
    bool com_initialized_{};
    std::wstring folder_;
    std::unordered_map<std::string, File> files_;
    std::unordered_map<std::string, Texture> textures_;
    std::uint64_t next_scan_{};
    int load_budget_{};
};

std::string key(const char* internal_name);

} // namespace vehicle_pictures
