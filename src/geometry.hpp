#pragma once
#include <algorithm>
#include <cmath>

struct VideoLayout {
    float x = 0, y = 0, width = 0, height = 0, aspect = 0;
};

inline VideoLayout fit_video(float viewport_width, float viewport_height, float advertised_aspect,
                            unsigned base_width, unsigned base_height, unsigned frame_width,
                            unsigned frame_height, unsigned rotation = 0, bool aspect_already_rotated = false) {
    VideoLayout result;
    if (!(viewport_width > 0 && viewport_height > 0) ||
        !std::isfinite(viewport_width) || !std::isfinite(viewport_height)) return result;
    double aspect = advertised_aspect;
    bool explicit_aspect = aspect > 0 && std::isfinite(aspect);
    if (!(aspect > 0) || !std::isfinite(aspect)) {
        // Libretro defines an unspecified aspect as base_width / base_height,
        // not the size of a potentially upscaled/interlaced video callback.
        if (base_width && base_height) aspect = double(base_width) / base_height;
        else if (frame_width && frame_height) aspect = double(frame_width) / frame_height;
        else return result;
    }
    if ((rotation & 1) && !(explicit_aspect && aspect_already_rotated)) aspect = 1 / aspect;
    double width = viewport_width, height = viewport_height;
    if (width / height > aspect) width = height * aspect;
    else height = width / aspect;
    result.width = float(width); result.height = float(height);
    result.x = (viewport_width - result.width) / 2;
    result.y = (viewport_height - result.height) / 2;
    result.aspect = float(aspect);
    return result;
}

// Keep the existing 1280×720 reference coordinates for menu content and input,
// but allow rows to narrow and lists to grow instead of shrinking a landscape
// canvas into the middle of a portrait window. Text is never horizontally scaled.
struct MenuLayout {
    float scale = 1, x_scale = 1, ox = 0, oy = 0, bottom = 620;
    float left = 0, right = 1280, viewport_bottom = 720;

    static MenuLayout fit(float width, float height) {
        MenuLayout result;
        if (!(width > 0 && height > 0) || !std::isfinite(width) || !std::isfinite(height)) return result;
        result.scale = std::min(std::max(width, height) / 1280.f, std::min(width, height) / 720.f);
        float logical_width = width / result.scale;
        float row_width = std::min(800.f, logical_width - 64.f);
        result.x_scale = row_width / 800.f;
        result.ox = (width - 1280 * result.scale * result.x_scale) / 2;
        result.oy = std::min((height - 720 * result.scale) / 2, 40 * result.scale);
        result.left = -result.ox / (result.scale * result.x_scale);
        result.right = (width - result.ox) / (result.scale * result.x_scale);
        result.viewport_bottom = (height - result.oy) / result.scale;
        result.bottom = std::max(620.f, result.viewport_bottom - 100);
        return result;
    }

    float x(float value) const { return ox + value * scale * x_scale; }
    float y(float value) const { return oy + value * scale; }
};
