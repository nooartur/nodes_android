#define NOMINMAX
#include "picture_identity.h"

#include <windows.h>
#include <gdiplus.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <limits>
#include <sstream>
#include <vector>

namespace
{
    constexpr int canvas_size = 1024;
    constexpr int preview_size = 128;
    constexpr int burn_in = 64;
    constexpr const char* algorithm_version = "deterministic-ifs-v1";

    struct AffineMap { double a, b, c, d, tx, ty; };
    struct Rgb { int r, g, b; };
    struct ParsedNode
    {
        std::array<int, 4> lengths{};
        std::array<int, 4> angles{};
        std::array<int, 4> colors{};
    };

    bool valid_node_id(const std::string& value)
    {
        return value.size() == 32 && std::all_of(value.begin(), value.end(), [](unsigned char ch) {
            return std::isxdigit(ch) != 0;
        });
    }

    int hex_value(const std::string& value)
    {
        return static_cast<int>(std::stoul(value, nullptr, 16));
    }

    ParsedNode parse_node(const std::string& node_id)
    {
        ParsedNode parsed;
        for (int i = 0; i < 4; ++i) {
            const std::string block = node_id.substr(static_cast<std::size_t>(i) * 8, 8);
            parsed.lengths[static_cast<std::size_t>(i)] = hex_value(block.substr(0, 3));
            parsed.angles[static_cast<std::size_t>(i)] = hex_value(block.substr(3, 3));
            parsed.colors[static_cast<std::size_t>(i)] = hex_value(block.substr(6, 2));
        }
        return parsed;
    }

    std::array<AffineMap, 4> build_maps(const ParsedNode& parsed)
    {
        const std::array<AffineMap, 4> basis = {
            AffineMap{0, 0, 0, .16, 0, 0},
            AffineMap{.85, .04, -.04, .85, 0, 1.60},
            AffineMap{.20, -.26, .23, .22, 0, 1.60},
            AffineMap{-.15, .28, .26, .24, 0, .44}
        };
        std::array<AffineMap, 4> maps{};
        for (int i = 0; i < 4; ++i) {
            const double scale = .94 + parsed.lengths[static_cast<std::size_t>(i)] / 4095.0 * .10;
            const double delta = (-7.0 + parsed.angles[static_cast<std::size_t>(i)] / 4095.0 * 14.0) * 3.14159265358979323846 / 180.0;
            const double cs = std::cos(delta);
            const double sn = std::sin(delta);
            const AffineMap& map = basis[static_cast<std::size_t>(i)];
            maps[static_cast<std::size_t>(i)] = {
                scale * (cs * map.a - sn * map.c), scale * (cs * map.b - sn * map.d),
                scale * (sn * map.a + cs * map.c), scale * (sn * map.b + cs * map.d),
                map.tx, map.ty
            };
        }
        return maps;
    }

    int byte_value(double value)
    {
        return std::clamp(static_cast<int>(std::lround(value)), 0, 255);
    }

    Rgb correct_color(Rgb rgb)
    {
        double r = rgb.r / 255.0, g = rgb.g / 255.0, b = rgb.b / 255.0;
        double maximum = std::max({ r, g, b });
        double minimum = std::min({ r, g, b });
        double delta = maximum - minimum;
        double hue = 0;
        if (delta != 0) {
            if (maximum == r) hue = 60.0 * std::fmod((g - b) / delta, 6.0);
            else if (maximum == g) hue = 60.0 * ((b - r) / delta + 2.0);
            else hue = 60.0 * ((r - g) / delta + 4.0);
        }
        if (hue < 0) hue += 360.0;
        double saturation = maximum == 0 ? 0 : delta / maximum;
        saturation = std::max(.62, saturation);
        maximum = std::max(.72, maximum);
        double chroma = maximum * saturation;
        double part = chroma * (1.0 - std::abs(std::fmod(hue / 60.0, 2.0) - 1.0));
        double m = maximum - chroma;
        double rr = 0, gg = 0, bb = 0;
        if (hue < 60) { rr = chroma; gg = part; }
        else if (hue < 120) { rr = part; gg = chroma; }
        else if (hue < 180) { gg = chroma; bb = part; }
        else if (hue < 240) { gg = part; bb = chroma; }
        else if (hue < 300) { rr = part; bb = chroma; }
        else { rr = chroma; bb = part; }
        return { byte_value((rr + m) * 255), byte_value((gg + m) * 255), byte_value((bb + m) * 255) };
    }

    std::array<Rgb, 4> build_palette(const ParsedNode& parsed)
    {
        std::array<Rgb, 4> palette{};
        for (int i = 0; i < 4; ++i) {
            palette[static_cast<std::size_t>(i)] = correct_color({
                parsed.colors[static_cast<std::size_t>(i)],
                parsed.colors[static_cast<std::size_t>((i + 1) % 4)],
                parsed.colors[static_cast<std::size_t>((i + 2) % 4)]
            });
        }
        return palette;
    }

    uint64_t fnv1a64(const std::string& value)
    {
        uint64_t hash = 14695981039346656037ull;
        for (unsigned char ch : value) { hash ^= ch; hash *= 1099511628211ull; }
        return hash == 0 ? 0x9E3779B97F4A7C15ull : hash;
    }

    int pick_transform(uint64_t& state)
    {
        state ^= state << 13; state ^= state >> 7; state ^= state << 17;
        const double value = state / static_cast<double>(std::numeric_limits<uint64_t>::max());
        return value < .025 ? 0 : value < .740 ? 1 : value < .870 ? 2 : 3;
    }

    void apply(const AffineMap& map, double& x, double& y)
    {
        const double next_x = map.a * x + map.b * y + map.tx;
        y = map.c * x + map.d * y + map.ty;
        x = next_x;
    }

    int encoder_clsid(const wchar_t* mime, CLSID& clsid)
    {
        UINT count = 0, bytes = 0;
        Gdiplus::GetImageEncodersSize(&count, &bytes);
        if (bytes == 0) return -1;
        std::vector<unsigned char> storage(bytes);
        auto* info = reinterpret_cast<Gdiplus::ImageCodecInfo*>(storage.data());
        if (Gdiplus::GetImageEncoders(count, bytes, info) != Gdiplus::Ok) return -1;
        for (UINT i = 0; i < count; ++i) {
            if (info[i].MimeType && std::wcscmp(info[i].MimeType, mime) == 0) { clsid = info[i].Clsid; return static_cast<int>(i); }
        }
        return -1;
    }

    bool save_bitmap(Gdiplus::Bitmap& bitmap, const std::filesystem::path& path)
    {
        CLSID png{};
        if (encoder_clsid(L"image/png", png) < 0) return false;
        const std::filesystem::path temporary = path.wstring() + L".tmp";
        if (bitmap.Save(temporary.c_str(), &png, nullptr) != Gdiplus::Ok) return false;
        std::error_code ec;
        std::filesystem::remove(path, ec);
        std::filesystem::rename(temporary, path, ec);
        return !ec;
    }

    void add_density(std::vector<uint16_t>& layer, int x, int y)
    {
        if (x < 0 || x >= canvas_size || y < 0 || y >= canvas_size) return;
        uint16_t& value = layer[static_cast<std::size_t>(y) * canvas_size + x];
        if (value != std::numeric_limits<uint16_t>::max()) ++value;
    }

    bool render_png(const std::string& node_id, uint64_t log_bytes, int point_count,
        const std::filesystem::path& large_path, const std::filesystem::path& preview_path)
    {
        const ParsedNode parsed = parse_node(node_id);
        const auto maps = build_maps(parsed);
        const auto palette = build_palette(parsed);
        const uint64_t seed = fnv1a64(node_id + ":ifs-v1");
        uint64_t state = seed;
        double x = 0, y = 0;
        double min_x = std::numeric_limits<double>::max(), max_x = std::numeric_limits<double>::lowest();
        double min_y = std::numeric_limits<double>::max(), max_y = std::numeric_limits<double>::lowest();
        for (int n = 0; n < point_count + burn_in; ++n) {
            const int kind = pick_transform(state);
            apply(maps[static_cast<std::size_t>(kind)], x, y);
            if (n < burn_in) continue;
            min_x = std::min(min_x, x); max_x = std::max(max_x, x);
            min_y = std::min(min_y, y); max_y = std::max(max_y, y);
        }
        const double pad_x = std::max(.001, (max_x - min_x) * .07);
        const double pad_y = std::max(.001, (max_y - min_y) * .07);
        min_x -= pad_x; max_x += pad_x; min_y -= pad_y; max_y += pad_y;
        const double fit = std::min((canvas_size - 2.0) / (max_x - min_x), (canvas_size - 2.0) / (max_y - min_y));
        const double offset_x = (canvas_size - (max_x - min_x) * fit) / 2.0;
        const double offset_y = (canvas_size - (max_y - min_y) * fit) / 2.0;

        std::array<std::vector<uint16_t>, 4> density;
        for (auto& layer : density) layer.resize(static_cast<std::size_t>(canvas_size) * canvas_size);
        state = seed; x = y = 0;
        for (int n = 0; n < point_count + burn_in; ++n) {
            const int kind = pick_transform(state);
            apply(maps[static_cast<std::size_t>(kind)], x, y);
            if (n < burn_in) continue;
            const int px = static_cast<int>(std::lround((x - min_x) * fit + offset_x));
            const int py = static_cast<int>(std::lround((max_y - y) * fit + offset_y));
            add_density(density[static_cast<std::size_t>(kind)], px, py);
            add_density(density[static_cast<std::size_t>(kind)], px + 1, py);
            add_density(density[static_cast<std::size_t>(kind)], px, py + 1);
        }

        std::vector<uint32_t> pixels(static_cast<std::size_t>(canvas_size) * canvas_size);
        for (std::size_t index = 0; index < pixels.size(); ++index) {
            double red = 0, green = 0, blue = 0, alpha = 0;
            for (int kind = 0; kind < 4; ++kind) {
                const uint16_t count = density[static_cast<std::size_t>(kind)][index];
                if (!count) continue;
                const double energy = 1.0 - std::exp(-count * .68);
                const Rgb& color = palette[static_cast<std::size_t>(kind)];
                red += energy * color.r; green += energy * color.g; blue += energy * color.b; alpha += energy * .86;
            }
            const uint32_t a = byte_value(std::pow(std::min(1.0, alpha), .86) * 255.0);
            const uint32_t r = byte_value(std::pow(std::min(1.0, red / 255.0), .82) * 255.0);
            const uint32_t g = byte_value(std::pow(std::min(1.0, green / 255.0), .82) * 255.0);
            const uint32_t b = byte_value(std::pow(std::min(1.0, blue / 255.0), .82) * 255.0);
            pixels[index] = a << 24 | r << 16 | g << 8 | b;
        }

        Gdiplus::Bitmap bitmap(canvas_size, canvas_size, PixelFormat32bppARGB);
        Gdiplus::Rect rect(0, 0, canvas_size, canvas_size);
        Gdiplus::BitmapData data{};
        if (bitmap.LockBits(&rect, Gdiplus::ImageLockModeWrite, PixelFormat32bppARGB, &data) != Gdiplus::Ok) return false;
        for (int row = 0; row < canvas_size; ++row) {
            auto* target = static_cast<unsigned char*>(data.Scan0) + static_cast<std::ptrdiff_t>(row) * data.Stride;
            std::memcpy(target, pixels.data() + static_cast<std::size_t>(row) * canvas_size, canvas_size * sizeof(uint32_t));
        }
        bitmap.UnlockBits(&data);
        if (!save_bitmap(bitmap, large_path)) return false;

        Gdiplus::Bitmap preview(preview_size, preview_size, PixelFormat32bppARGB);
        Gdiplus::Graphics graphics(&preview);
        graphics.Clear(Gdiplus::Color(0, 0, 0, 0));
        graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        graphics.DrawImage(&bitmap, 0, 0, preview_size, preview_size);
        return save_bitmap(preview, preview_path);
    }
}

uint64_t picture_identity_log_bytes(const std::string& node_id)
{
    std::error_code ec;
    const auto size = std::filesystem::file_size(node_id + ".log", ec);
    return ec ? 0 : static_cast<uint64_t>(size);
}

PictureIdentityArtifact ensure_picture_identity(
    const std::string& node_id, uint64_t log_bytes, bool simulated, bool force)
{
    PictureIdentityArtifact result;
    result.node_id = node_id;
    result.log_bytes = log_bytes;
    if (!valid_node_id(node_id)) { result.error = "node_id must contain 32 hexadecimal characters"; return result; }
    const std::string stem = simulated ? "picture_identity_simulated" : "picture_identity";
    result.large_path = stem + ".png";
    result.preview_path = stem + "_preview.png";
    const std::filesystem::path cache_path = stem + ".cache";
    const double growth = std::log2(1.0 + static_cast<double>(log_bytes));
    result.point_count = std::clamp(static_cast<int>(1600.0 * growth * growth), 4096, canvas_size * canvas_size);

    if (!force && std::filesystem::exists(result.large_path) && std::filesystem::exists(result.preview_path)) {
        std::ifstream cache(cache_path);
        std::string algorithm, cached_node; uint64_t cached_bytes = 0; int cached_points = 0;
        cache >> algorithm >> cached_node >> cached_bytes >> cached_points;
        if (algorithm == algorithm_version && cached_node == node_id && cached_bytes == log_bytes) {
            result.point_count = cached_points; result.success = true; return result;
        }
    }
    if (!render_png(node_id, log_bytes, result.point_count, result.large_path, result.preview_path)) {
        result.error = "PNG rendering failed"; return result;
    }
    std::ofstream cache(cache_path, std::ios::trunc);
    cache << algorithm_version << ' ' << node_id << ' ' << log_bytes << ' ' << result.point_count << '\n';
    result.success = true;
    return result;
}


