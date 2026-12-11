#pragma once

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include "pet_size.h"

class SpriteRenderer {
    using Factory = Microsoft::WRL::ComPtr<IWICImagingFactory>;

    struct DecodedFrame {
        int resource = 0;
        std::uint64_t lastUsed = 0;
        std::vector<BYTE> pixels;
    };

public:
    explicit SpriteRenderer(HINSTANCE instance) : instance_(instance) {}

    SpriteRenderer(const SpriteRenderer&) = delete;
    SpriteRenderer& operator=(const SpriteRenderer&) = delete;

    ~SpriteRenderer() {
        ReleaseBitmap();
        if (dc_) DeleteDC(dc_);
    }

    bool Initialize(SIZE size) {
        const auto result = CoCreateInstance(CLSID_WICImagingFactory, nullptr,
            CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory_.GetAddressOf()));
        if (FAILED(result)) return false;
        dc_ = CreateCompatibleDC(nullptr);
        return dc_ && ReplaceBitmap(size, nullptr, 0, nullptr);
    }

    bool ResizeAndPresent(HWND window, int resource, SIZE size, POINT destination) {
        if (size.cx == size_.cx && size.cy == size_.cy) return Present(window, resource, &destination);
        return ReplaceBitmap(size, window, resource, &destination);
    }

    SIZE Size() const { return size_; }

    void TrimCache() {
        for (auto& cached : cache_) cached = {};
    }

    bool Present(HWND window, int resource, POINT* destination = nullptr) {
        if (resource != presentedResource_) {
            presentedResource_ = 0;
            if (cacheSlots_) {
                const auto* frame = GetFrame(resource);
                if (!frame) return false;
                std::memcpy(dibPixels_, frame->pixels.data(), frame->pixels.size());
            } else if (!Decode(resource, size_, static_cast<BYTE*>(dibPixels_))) {
                return false;
            }
            presentedResource_ = resource;
        }
        return UpdateWindow(window, size_, destination);
    }

private:
    static UINT PixelBytes(SIZE size) {
        if (size.cx <= 0 || size.cy <= 0) return 0;
        const auto bytes = static_cast<std::uint64_t>(size.cx) * size.cy * 4;
        return bytes <= std::numeric_limits<UINT>::max() ? static_cast<UINT>(bytes) : 0;
    }

    bool ReplaceBitmap(SIZE requested, HWND window, int resource, POINT* destination) {
        const auto bytes = PixelBytes(requested);
        if (!bytes) return false;

        BITMAPINFO information{};
        information.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        information.bmiHeader.biWidth = requested.cx;
        information.bmiHeader.biHeight = -requested.cy;
        information.bmiHeader.biPlanes = 1;
        information.bmiHeader.biBitCount = 32;
        information.bmiHeader.biCompression = BI_RGB;
        void* pixels = nullptr;
        const auto bitmap = CreateDIBSection(dc_, &information, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!bitmap) return false;
        const auto previous = SelectObject(dc_, bitmap);
        if (!previous || previous == HGDI_ERROR) {
            DeleteObject(bitmap);
            return false;
        }

        if (window && (!Decode(resource, requested, static_cast<BYTE*>(pixels)) ||
                !UpdateWindow(window, requested, destination))) {
            SelectObject(dc_, previous);
            DeleteObject(bitmap);
            return false;
        }

        if (bitmap_) DeleteObject(bitmap_);
        else previousBitmap_ = previous;
        bitmap_ = bitmap;
        dibPixels_ = pixels;
        size_ = requested;
        presentedResource_ = window ? resource : 0;
        TrimCache();
        // Leave unusually large frames in the display bitmap instead of retaining duplicate copies.
        constexpr std::size_t cacheBudget = 8 * 1024 * 1024;
        cacheSlots_ = std::min(cache_.size(), cacheBudget / bytes);
        return true;
    }

    bool UpdateWindow(HWND window, SIZE size, POINT* destination) const {
        POINT source{};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        return UpdateLayeredWindow(window, nullptr, destination, &size, dc_, &source, 0, &blend, ULW_ALPHA);
    }

    void ReleaseBitmap() {
        if (!bitmap_) return;
        SelectObject(dc_, previousBitmap_);
        DeleteObject(bitmap_);
        bitmap_ = nullptr;
    }

    const DecodedFrame* GetFrame(int resource) {
        DecodedFrame* oldest = &cache_.front();
        for (std::size_t index = 0; index < cacheSlots_; ++index) {
            auto& entry = cache_[index];
            if (entry.resource == resource) {
                entry.lastUsed = ++access_;
                return &entry;
            }
            if (entry.lastUsed < oldest->lastUsed) oldest = &entry;
        }
        oldest->resource = 0;
        oldest->pixels.resize(PixelBytes(size_));
        if (!Decode(resource, size_, oldest->pixels.data())) return nullptr;
        oldest->resource = resource;
        oldest->lastUsed = ++access_;
        return oldest;
    }

    bool Decode(int resource, SIZE size, BYTE* output) {
        using Microsoft::WRL::ComPtr;
        const auto location = FindResourceW(instance_, MAKEINTRESOURCEW(resource), RT_RCDATA);
        if (!location) return false;
        const auto encodedSize = SizeofResource(instance_, location);
        const auto encoded = static_cast<BYTE*>(LockResource(LoadResource(instance_, location)));
        if (!encoded || !encodedSize) return false;

        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        if (FAILED(factory_->CreateStream(&stream)) ||
            FAILED(stream->InitializeFromMemory(encoded, encodedSize)) ||
            FAILED(factory_->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
            FAILED(decoder->GetFrame(0, &frame)) ||
            FAILED(factory_->CreateFormatConverter(&converter)) ||
            FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
            return false;
        }

        IWICBitmapSource* source = converter.Get();
        ComPtr<IWICBitmapScaler> scaled;
        const auto width = static_cast<UINT>(size.cx);
        const auto height = static_cast<UINT>(size.cy);
        if (size.cx != PetSize::Cell.cx || size.cy != PetSize::Cell.cy) {
            if (FAILED(factory_->CreateBitmapScaler(&scaled)) ||
                FAILED(scaled->Initialize(source, width, height, WICBitmapInterpolationModeFant))) {
                return false;
            }
            source = scaled.Get();
        }

        const UINT stride = width * 4;
        return SUCCEEDED(source->CopyPixels(nullptr, stride, PixelBytes(size), output));
    }

    HINSTANCE instance_;
    Factory factory_;
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ previousBitmap_ = nullptr;
    void* dibPixels_ = nullptr;
    SIZE size_{};
    int presentedResource_ = 0;
    // Six slots keep the idle and sleep loops warm without retaining other animations.
    std::array<DecodedFrame, 6> cache_{};
    std::size_t cacheSlots_ = 0;
    std::uint64_t access_ = 0;
};
