#pragma once

#include <windows.h>
#include <cstdio>
#include <vector>

// Read the composed desktop after JGE has presented. This is test-only and
// measures the actual window contents without a second application renderer.
struct Capture {
    uint32_t width = 0, height = 0;
    std::vector<uint32_t> pixels;

    bool read(HWND window) {
        RECT size{};
        POINT point{};
        GetClientRect(window, &size);
        ClientToScreen(window, &point);
        width = uint32_t(size.right);
        height = uint32_t(size.bottom);
        if (!width || !height)
            return false;
        BITMAPINFO info{{sizeof(BITMAPINFOHEADER), LONG(width), -LONG(height), 1, 32, BI_RGB}};
        void *bytes = nullptr;
        HDC screen = GetDC(nullptr);
        HDC copy = CreateCompatibleDC(screen);
        HBITMAP bitmap = CreateDIBSection(copy, &info, DIB_RGB_COLORS, &bytes, nullptr, 0);
        bool drawn = false;
        if (bitmap && copy && screen) {
            const auto old = SelectObject(copy, bitmap);
            drawn = BitBlt(copy, 0, 0, int(width), int(height), screen, point.x, point.y, SRCCOPY | CAPTUREBLT);
            if (drawn) {
                const auto *first = static_cast<const uint32_t *>(bytes);
                pixels.assign(first, first + size_t(width) * height);
            }
            SelectObject(copy, old);
        }
        DeleteObject(bitmap);
        DeleteDC(copy);
        ReleaseDC(nullptr, screen);
        return drawn;
    }

    uint32_t rgb(unsigned x, unsigned y) const { return pixels[y * width + x] & 0xffffff; }
    bool save(const char *path) const {
        FILE *file = nullptr;
        if (fopen_s(&file, path, "wb") || !file)
            return false;
        BITMAPFILEHEADER header{0x4d42, DWORD(sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER) + pixels.size() * 4),
                                0, 0, sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER)};
        const BITMAPINFOHEADER format{sizeof(format), LONG(width), -LONG(height), 1, 32, BI_RGB};
        const bool written = fwrite(&header, sizeof(header), 1, file) == 1 &&
            fwrite(&format, sizeof(format), 1, file) == 1 && fwrite(pixels.data(), 4, pixels.size(), file) == pixels.size();
        return fclose(file) == 0 && written;
    }
};
