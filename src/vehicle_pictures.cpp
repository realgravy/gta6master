#include "vehicle_pictures.hpp"
#include "logger.hpp"

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <wincodec.h>
#include <algorithm>
#include <cctype>
#include <cwctype>
#include <vector>

namespace vehicle_pictures {
namespace {

using Microsoft::WRL::ComPtr;

constexpr UINT max_texture_width = 480;
constexpr UINT max_saved_width = 640;
constexpr int loads_per_frame = 2;
constexpr ULONGLONG rescan_interval_ms = 2000;
constexpr const wchar_t* extensions[]{L".png", L".jpg", L".jpeg", L".bmp"};

std::string narrow(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
        nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(std::max(size, 0)), '\0');
    if (size > 0) WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
        result.data(), size, nullptr, nullptr);
    return result;
}

std::wstring widen(const std::string& text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring result(static_cast<std::size_t>(std::max(size, 0)), L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), result.data(), size);
    return result;
}

std::wstring picture_folder() {
    DWORD size = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (!size) return {};
    std::wstring local(size, L'\0');
    size = GetEnvironmentVariableW(L"LOCALAPPDATA", local.data(), size);
    if (!size || size >= local.size()) return {};
    local.resize(size);
    return local + L"\\gta6master\\vehicle_pictures";
}

bool ensure_folder(const std::wstring& folder) {
    if (folder.empty()) return false;
    const auto parent = folder.substr(0, folder.find_last_of(L'\\'));
    for (const auto& directory : {parent, folder}) {
        if (!CreateDirectoryW(directory.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
    }
    return true;
}

std::uint64_t file_time(const FILETIME& time) {
    return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

// Mostly black or empty frames mean the capture method could not see the game's swap chain.
bool looks_blank(const std::uint8_t* bgra, int width, int height) {
    const std::size_t pixels = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    std::size_t sampled{}, lit{};
    for (std::size_t i = 0; i < pixels; i += 97) {
        const auto* pixel = bgra + i * 4;
        ++sampled;
        if (std::max({pixel[0], pixel[1], pixel[2]}) > 20) ++lit;
    }
    return sampled == 0 || lit * 50 < sampled;
}

IWICImagingFactory* wic(void* factory) { return static_cast<IWICImagingFactory*>(factory); }

} // namespace

std::string key(const char* internal_name) {
    std::string result;
    for (const char* c = internal_name ? internal_name : ""; *c; ++c) {
        const auto ch = static_cast<unsigned char>(*c);
        result.push_back(std::isalnum(ch) || ch == '-' || ch == '_' ? static_cast<char>(std::tolower(ch)) : '_');
    }
    return result;
}

bool Library::initialize(ID3D11Device* device) {
    device_ = device;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    com_initialized_ = SUCCEEDED(com);
    IWICImagingFactory* factory{};
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&factory)))) {
        gta6master_log::write("Vehicle pictures are unavailable: the Windows Imaging Component could not start.");
        return false;
    }
    factory_ = factory;
    folder_ = picture_folder();
    if (!ensure_folder(folder_)) gta6master_log::write("Could not create the vehicle pictures folder.");
    rescan();
    return true;
}

void Library::shutdown() {
    textures_.clear();
    files_.clear();
    if (factory_) wic(factory_)->Release();
    factory_ = nullptr;
    if (com_initialized_) CoUninitialize();
    com_initialized_ = false;
    device_ = nullptr;
}

void Library::begin_frame() {
    load_budget_ = loads_per_frame;
    if (GetTickCount64() >= next_scan_) rescan();
}

void Library::rescan() {
    next_scan_ = GetTickCount64() + rescan_interval_ms;
    files_.clear();
    if (folder_.empty()) return;
    WIN32_FIND_DATAW entry{};
    const HANDLE find = FindFirstFileW((folder_ + L"\\*").c_str(), &entry);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring name = entry.cFileName;
        const auto dot = name.find_last_of(L'.');
        if (dot == std::wstring::npos || dot == 0) continue;
        std::wstring extension = name.substr(dot);
        for (auto& c : extension) c = static_cast<wchar_t>(std::towlower(c));
        if (std::none_of(std::begin(extensions), std::end(extensions),
                [&](const wchar_t* known) { return extension == known; })) continue;
        const auto stem = key(narrow(name.substr(0, dot)).c_str());
        const auto written = file_time(entry.ftLastWriteTime);
        auto& file = files_[stem];
        // When several files share a model name, the newest one wins.
        if (file.path.empty() || written > file.write_time) file = {folder_ + L"\\" + name, written};
    } while (FindNextFileW(find, &entry));
    FindClose(find);
}

bool Library::has(const char* internal_name) { return files_.count(key(internal_name)) != 0; }

Picture Library::get(const char* internal_name) {
    if (!factory_ || !device_) return {};
    const auto name = key(internal_name);
    const auto file = files_.find(name);
    if (file == files_.end()) {
        textures_.erase(name);
        return {};
    }
    auto texture = textures_.find(name);
    if (texture == textures_.end() || texture->second.write_time != file->second.write_time) {
        if (load_budget_ <= 0) {
            // Keep showing the old picture until the new one is loaded.
            if (texture != textures_.end() && texture->second.view)
                return {reinterpret_cast<ImTextureID>(texture->second.view.Get()),
                    texture->second.width, texture->second.height};
            return {};
        }
        --load_budget_;
        Texture loaded{};
        loaded.write_time = file->second.write_time;
        loaded.failed = !load(file->second, loaded);
        if (loaded.failed) gta6master_log::write("Could not read vehicle picture " + narrow(file->second.path) + ".");
        texture = textures_.insert_or_assign(name, std::move(loaded)).first;
    }
    if (texture->second.failed || !texture->second.view) return {};
    return {reinterpret_cast<ImTextureID>(texture->second.view.Get()), texture->second.width, texture->second.height};
}

bool Library::load(const File& file, Texture& texture) {
    auto* factory = wic(factory_);
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(factory->CreateDecoderFromFilename(file.path.c_str(), nullptr, GENERIC_READ,
            WICDecodeMetadataCacheOnDemand, &decoder)) || FAILED(decoder->GetFrame(0, &frame))) return false;
    UINT width{}, height{};
    if (FAILED(frame->GetSize(&width, &height)) || !width || !height) return false;
    ComPtr<IWICBitmapSource> source = frame;
    if (width > max_texture_width) {
        ComPtr<IWICBitmapScaler> scaler;
        const UINT scaled_height = std::max(1u, static_cast<UINT>(
            static_cast<std::uint64_t>(height) * max_texture_width / width));
        if (FAILED(factory->CreateBitmapScaler(&scaler)) ||
            FAILED(scaler->Initialize(frame.Get(), max_texture_width, scaled_height,
                WICBitmapInterpolationModeFant))) return false;
        source = scaler;
        width = max_texture_width;
        height = scaled_height;
    }
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(source.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
            nullptr, 0.0, WICBitmapPaletteTypeCustom))) return false;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * 4);
    if (FAILED(converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(pixels.size()), pixels.data())))
        return false;

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{pixels.data(), width * 4, 0};
    ComPtr<ID3D11Texture2D> resource;
    if (FAILED(device_->CreateTexture2D(&desc, &data, &resource)) ||
        FAILED(device_->CreateShaderResourceView(resource.Get(), nullptr, &texture.view))) return false;
    texture.width = static_cast<float>(width);
    texture.height = static_cast<float>(height);
    return true;
}

bool Library::capture(HWND game, const char* internal_name) {
    const auto name = key(internal_name);
    if (!factory_ || name.empty() || !IsWindow(game) || !ensure_folder(folder_)) return false;
    RECT client{};
    if (!GetClientRect(game, &client)) return false;
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width < 64 || height < 64) return false;

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height; // top-down
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits{};
    const HDC memory = CreateCompatibleDC(nullptr);
    if (!memory) return false;
    const HBITMAP bitmap = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap || !bits) {
        DeleteDC(memory);
        return false;
    }
    const auto previous = SelectObject(memory, bitmap);
    const auto* pixels = static_cast<std::uint8_t*>(bits);
    // PrintWindow sees the game even under other windows; it can return black for some
    // swap chains, so fall back to copying what is on screen.
    constexpr UINT print_client_only = 0x1, print_full_content = 0x2;
    bool captured = PrintWindow(game, memory, print_client_only | print_full_content) && (GdiFlush(), true) &&
        !looks_blank(pixels, width, height);
    if (!captured) {
        POINT origin{};
        ClientToScreen(game, &origin);
        const HDC screen = GetDC(nullptr);
        captured = screen && BitBlt(memory, 0, 0, width, height, screen, origin.x, origin.y, SRCCOPY | CAPTUREBLT) &&
            (GdiFlush(), true) && !looks_blank(pixels, width, height);
        if (screen) ReleaseDC(nullptr, screen);
    }

    bool saved = false;
    if (captured) {
        // Centre crop in 16:9, nudged down a little: the spawned vehicle sits ahead of the player
        // and the corners hold the HUD.
        int crop_width = width * 72 / 100;
        int crop_height = crop_width * 9 / 16;
        if (crop_height > height * 80 / 100) {
            crop_height = height * 80 / 100;
            crop_width = crop_height * 16 / 9;
        }
        const int crop_x = (width - crop_width) / 2;
        const int crop_y = std::clamp((height - crop_height) / 2 + height / 25, 0, height - crop_height);
        std::vector<std::uint8_t> crop(static_cast<std::size_t>(crop_width) * crop_height * 4);
        for (int y = 0; y < crop_height; ++y) {
            const auto* row = pixels + (static_cast<std::size_t>(crop_y + y) * width + crop_x) * 4;
            auto* out = crop.data() + static_cast<std::size_t>(y) * crop_width * 4;
            std::copy(row, row + static_cast<std::size_t>(crop_width) * 4, out);
            for (int x = 0; x < crop_width; ++x) out[x * 4 + 3] = 255;
        }

        auto* factory = wic(factory_);
        const auto path = folder_ + L"\\" + widen(name) + L".png";
        const auto temporary = path + L".tmp";
        ComPtr<IWICBitmap> image;
        ComPtr<IWICBitmapSource> source;
        ComPtr<IWICBitmapScaler> scaler;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> encoder;
        ComPtr<IWICBitmapFrameEncode> frame;
        UINT out_width = static_cast<UINT>(crop_width), out_height = static_cast<UINT>(crop_height);
        bool ok = SUCCEEDED(factory->CreateBitmapFromMemory(out_width, out_height, GUID_WICPixelFormat32bppBGRA,
            out_width * 4, static_cast<UINT>(crop.size()), crop.data(), &image));
        if (ok) source = image;
        if (ok && out_width > max_saved_width) {
            out_height = std::max(1u, out_height * max_saved_width / out_width);
            out_width = max_saved_width;
            ok = SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
                SUCCEEDED(scaler->Initialize(image.Get(), out_width, out_height, WICBitmapInterpolationModeFant));
            if (ok) source = scaler;
        }
        WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
        ok = ok && SUCCEEDED(factory->CreateStream(&stream)) &&
            SUCCEEDED(stream->InitializeFromFilename(temporary.c_str(), GENERIC_WRITE)) &&
            SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
            SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
            SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) &&
            SUCCEEDED(frame->Initialize(nullptr)) &&
            SUCCEEDED(frame->SetSize(out_width, out_height)) &&
            SUCCEEDED(frame->SetPixelFormat(&format)) &&
            SUCCEEDED(frame->WriteSource(source.Get(), nullptr)) &&
            SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
        frame.Reset();
        encoder.Reset();
        stream.Reset();
        saved = ok && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
        if (!saved) DeleteFileW(temporary.c_str());
        else gta6master_log::write("Saved vehicle picture " + narrow(path) + ".");
    } else {
        gta6master_log::write("Vehicle picture capture returned an empty frame.");
    }

    SelectObject(memory, previous);
    DeleteObject(bitmap);
    DeleteDC(memory);
    if (saved) rescan();
    return saved;
}

bool Library::remove(const char* internal_name) {
    const auto name = key(internal_name);
    if (name.empty() || folder_.empty()) return false;
    // Collect every file for this model, whatever its extension, as a double-null-terminated list.
    std::wstring paths;
    WIN32_FIND_DATAW entry{};
    const HANDLE find = FindFirstFileW((folder_ + L"\\*").c_str(), &entry);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            const std::wstring file = entry.cFileName;
            const auto dot = file.find_last_of(L'.');
            if (dot == std::wstring::npos || key(narrow(file.substr(0, dot)).c_str()) != name) continue;
            std::wstring extension = file.substr(dot);
            for (auto& c : extension) c = static_cast<wchar_t>(std::towlower(c));
            if (std::none_of(std::begin(extensions), std::end(extensions),
                    [&](const wchar_t* known) { return extension == known; })) continue;
            paths += folder_ + L"\\" + file;
            paths.push_back(L'\0');
        } while (FindNextFileW(find, &entry));
        FindClose(find);
    }
    if (paths.empty()) return false;
    paths.push_back(L'\0');
    SHFILEOPSTRUCTW operation{};
    operation.wFunc = FO_DELETE;
    operation.pFrom = paths.c_str();
    operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    const bool removed = SHFileOperationW(&operation) == 0 && !operation.fAnyOperationsAborted;
    textures_.erase(name);
    rescan();
    if (removed) gta6master_log::write("Moved vehicle picture " + name + " to the Recycle Bin.");
    return removed;
}

bool Library::open_folder() const {
    if (!ensure_folder(folder_)) return false;
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", folder_.c_str(), nullptr, nullptr,
        SW_SHOWNORMAL)) > 32;
}

} // namespace vehicle_pictures
