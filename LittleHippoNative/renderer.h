#pragma once

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

class SpriteRenderer {
    using Factory = Microsoft::WRL::ComPtr<IWICImagingFactory>;

    struct DecodedFrame {
        int resource = 0;
        std::uint64_t lastUsed = 0;
        std::vector<BYTE> pixels;
    };

public:
    static constexpr int CellWidth = 192;
    static constexpr int CellHeight = 208;

    explicit SpriteRenderer(HINSTANCE instance) : instance_(instance) {}

    SpriteRenderer(const SpriteRenderer&) = delete;
    SpriteRenderer& operator=(const SpriteRenderer&) = delete;

    ~SpriteRenderer() {
        ReleaseBitmap();
        if (dc_) DeleteDC(dc_);
    }

    bool Initialize(UINT dpi) {
        const auto result = CoCreateInstance(CLSID_WICImagingFactory, nullptr,
            CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory_.GetAddressOf()));
        if (FAILED(result)) return false;
        dc_ = CreateCompatibleDC(nullptr);
        return dc_ && Resize(dpi);
    }

    bool Resize(UINT dpi) {
        const SIZE requested{MulDiv(CellWidth, dpi, 96), MulDiv(CellHeight, dpi, 96)};
        if (bitmap_ && requested.cx == size_.cx && requested.cy == size_.cy) return true;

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

        ReleaseBitmap();
        bitmap_ = bitmap;
        dibPixels_ = pixels;
        previousBitmap_ = SelectObject(dc_, bitmap_);
        size_ = requested;
        for (auto& cached : cache_) cached = {};
        return true;
    }

    SIZE Size() const { return size_; }

    bool Present(HWND window, int resource) {
        const auto* frame = GetFrame(resource);
        if (!frame) return false;
        std::memcpy(dibPixels_, frame->pixels.data(), frame->pixels.size());

        POINT source{};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        return UpdateLayeredWindow(window, nullptr, nullptr, &size_, dc_, &source, 0, &blend, ULW_ALPHA);
    }

private:
    void ReleaseBitmap() {
        if (!bitmap_) return;
        SelectObject(dc_, previousBitmap_);
        DeleteObject(bitmap_);
        bitmap_ = nullptr;
    }

    const DecodedFrame* GetFrame(int resource) {
        DecodedFrame* oldest = &cache_.front();
        for (auto& entry : cache_) {
            if (entry.resource == resource) {
                entry.lastUsed = ++access_;
                return &entry;
            }
            if (entry.lastUsed < oldest->lastUsed) oldest = &entry;
        }
        oldest->resource = 0;
        if (!Decode(resource, oldest->pixels)) return nullptr;
        oldest->resource = resource;
        oldest->lastUsed = ++access_;
        return oldest;
    }

    bool Decode(int resource, std::vector<BYTE>& output) {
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
        const auto width = static_cast<UINT>(size_.cx);
        const auto height = static_cast<UINT>(size_.cy);
        if (width != CellWidth || height != CellHeight) {
            if (FAILED(factory_->CreateBitmapScaler(&scaled)) ||
                FAILED(scaled->Initialize(source, width, height, WICBitmapInterpolationModeFant))) {
                return false;
            }
            source = scaled.Get();
        }

        const UINT stride = width * 4;
        const UINT byteCount = stride * height;
        output.resize(byteCount);
        return SUCCEEDED(source->CopyPixels(nullptr, stride, byteCount, output.data()));
    }

    HINSTANCE instance_;
    Factory factory_;
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ previousBitmap_ = nullptr;
    void* dibPixels_ = nullptr;
    SIZE size_{};
    // Six slots keep the idle and sleep loops warm without retaining other animations.
    std::array<DecodedFrame, 6> cache_{};
    std::uint64_t access_ = 0;
};
