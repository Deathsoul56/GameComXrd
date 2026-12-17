// Compares a native 8-bit PCX from the 1998 GAMECOM.EXE with a BMP dumped by gamecom-cli.
// Colours are compared by luminance rank, so the reference's grey palette and our LCD palette
// can be compared without pretending that they use the same RGB values.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace {

struct Color {
    std::uint8_t r = 0, g = 0, b = 0;
    bool operator<(const Color& other) const { return std::tie(r, g, b) < std::tie(other.r, other.g, other.b); }
};

struct Image {
    int width = 0, height = 0;
    std::vector<Color> pixels;
};

std::uint16_t u16(const std::vector<std::uint8_t>& d, std::size_t at) {
    return static_cast<std::uint16_t>(d[at] | (d[at + 1] << 8));
}
std::uint32_t u32(const std::vector<std::uint8_t>& d, std::size_t at) {
    return static_cast<std::uint32_t>(d[at]) | (static_cast<std::uint32_t>(d[at + 1]) << 8) |
           (static_cast<std::uint32_t>(d[at + 2]) << 16) | (static_cast<std::uint32_t>(d[at + 3]) << 24);
}

std::vector<std::uint8_t> readFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("cannot open " + path);
    const std::streamoff size = file.tellg();
    file.seekg(0);
    std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
    if (size && !file.read(reinterpret_cast<char*>(data.data()), size)) throw std::runtime_error("cannot read " + path);
    return data;
}

Image readPcx(const std::string& path) {
    const auto d = readFile(path);
    if (d.size() < 897 || d[0] != 10 || d[2] != 1 || d[3] != 8 || d[65] != 1 || d[d.size() - 769] != 12)
        throw std::runtime_error(path + ": expected a single-plane 8-bit RLE PCX with a VGA palette");
    Image out;
    out.width = u16(d, 8) - u16(d, 4) + 1;
    out.height = u16(d, 10) - u16(d, 6) + 1;
    const int bytesPerLine = u16(d, 66);
    if (out.width <= 0 || out.height <= 0 || bytesPerLine < out.width) throw std::runtime_error(path + ": bad dimensions");
    out.pixels.resize(static_cast<std::size_t>(out.width) * out.height);
    std::size_t at = 128;
    for (int y = 0; y < out.height; ++y) {
        std::vector<std::uint8_t> row;
        row.reserve(bytesPerLine);
        while (row.size() < static_cast<std::size_t>(bytesPerLine)) {
            if (at >= d.size() - 769) throw std::runtime_error(path + ": truncated pixel data");
            unsigned value = d[at++];
            unsigned count = 1;
            if ((value & 0xC0) == 0xC0) {
                count = value & 0x3F;
                if (at >= d.size() - 769) throw std::runtime_error(path + ": truncated RLE run");
                value = d[at++];
            }
            while (count-- && row.size() < static_cast<std::size_t>(bytesPerLine)) row.push_back(static_cast<std::uint8_t>(value));
        }
        for (int x = 0; x < out.width; ++x) {
            const std::size_t palette = d.size() - 768 + row[x] * 3;
            out.pixels[static_cast<std::size_t>(y) * out.width + x] = {d[palette], d[palette + 1], d[palette + 2]};
        }
    }
    return out;
}

Image readBmp(const std::string& path) {
    const auto d = readFile(path);
    if (d.size() < 54 || d[0] != 'B' || d[1] != 'M' || u16(d, 26) != 1)
        throw std::runtime_error(path + ": expected an uncompressed Windows BMP");
    const std::uint32_t offset = u32(d, 10);
    const int width = static_cast<std::int32_t>(u32(d, 18));
    const int signedHeight = static_cast<std::int32_t>(u32(d, 22));
    const int bpp = u16(d, 28);
    if (width <= 0 || signedHeight == 0 || (bpp != 24 && bpp != 32) || u32(d, 30) != 0)
        throw std::runtime_error(path + ": only 24/32-bit uncompressed BMP is supported");
    Image out;
    out.width = width;
    out.height = signedHeight < 0 ? -signedHeight : signedHeight;
    out.pixels.resize(static_cast<std::size_t>(out.width) * out.height);
    const std::size_t stride = (static_cast<std::size_t>(width) * bpp / 8 + 3) & ~std::size_t(3);
    for (int y = 0; y < out.height; ++y) {
        const int sourceY = signedHeight > 0 ? out.height - 1 - y : y;
        const std::size_t row = offset + static_cast<std::size_t>(sourceY) * stride;
        if (row + static_cast<std::size_t>(width) * bpp / 8 > d.size()) throw std::runtime_error(path + ": truncated pixels");
        for (int x = 0; x < width; ++x) {
            const std::size_t p = row + static_cast<std::size_t>(x) * bpp / 8;
            out.pixels[static_cast<std::size_t>(y) * width + x] = {d[p + 2], d[p + 1], d[p]};
        }
    }
    return out;
}

std::vector<int> luminanceRanks(const Image& image) {
    std::map<Color, int> luminance;
    for (const Color& c : image.pixels) luminance[c] = (299 * c.r + 587 * c.g + 114 * c.b) / 1000;
    std::vector<std::pair<Color, int>> sorted(luminance.begin(), luminance.end());
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    std::map<Color, int> rank;
    for (std::size_t i = 0; i < sorted.size(); ++i) rank[sorted[i].first] = static_cast<int>(i);
    std::vector<int> result;
    result.reserve(image.pixels.size());
    for (const Color& c : image.pixels) result.push_back(rank[c]);
    return result;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        std::string oldPath, newPath, diffPath;
        double maxDifferent = 0.0;
        int cropX = 0, cropY = 0, cropW = -1, cropH = -1;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--old" && i + 1 < argc) oldPath = argv[++i];
            else if (arg == "--new" && i + 1 < argc) newPath = argv[++i];
            else if (arg == "--max-different" && i + 1 < argc) maxDifferent = std::stod(argv[++i]);
            else if (arg == "--diff-ppm" && i + 1 < argc) diffPath = argv[++i];
            else if (arg == "--crop" && i + 4 < argc) {
                cropX = std::stoi(argv[++i]);
                cropY = std::stoi(argv[++i]);
                cropW = std::stoi(argv[++i]);
                cropH = std::stoi(argv[++i]);
            } else {
                std::fprintf(stderr, "usage: reference_compare --old reference.pcx --new ours.bmp [--max-different RATIO] [--crop X Y W H] [--diff-ppm PATH]\n");
                return 64;
            }
        }
        const Image oldImage = readPcx(oldPath);
        const Image newImage = readBmp(newPath);
        if (newImage.width % oldImage.width != 0 || newImage.height % oldImage.height != 0) {
            std::fprintf(stderr, "dimensions are not integer multiples: old %dx%d, new %dx%d\n", oldImage.width, oldImage.height,
                         newImage.width, newImage.height);
            return 65;
        }
        const int scaleX = newImage.width / oldImage.width;
        const int scaleY = newImage.height / oldImage.height;
        const auto oldRank = luminanceRanks(oldImage);
        const auto newRank = luminanceRanks(newImage);
        if (cropW < 0) cropW = oldImage.width - cropX;
        if (cropH < 0) cropH = oldImage.height - cropY;
        if (cropX < 0 || cropY < 0 || cropW <= 0 || cropH <= 0 || cropX + cropW > oldImage.width || cropY + cropH > oldImage.height)
            throw std::runtime_error("crop is outside the reference image");
        std::ofstream diff;
        if (!diffPath.empty()) {
            diff.open(diffPath, std::ios::binary);
            diff << "P6\n" << cropW << " " << cropH << "\n255\n";
        }
        std::uint64_t different = 0, error = 0;
        for (int y = cropY; y < cropY + cropH; ++y) {
            for (int x = cropX; x < cropX + cropW; ++x) {
                const int a = oldRank[static_cast<std::size_t>(y) * oldImage.width + x];
                const int b = newRank[static_cast<std::size_t>(y * scaleY) * newImage.width + x * scaleX];
                const int delta = std::abs(a - b);
                if (delta) ++different;
                error += delta;
                if (diff) {
                    const unsigned char pixel[3] = {static_cast<unsigned char>(delta ? 255 : 0), 0, 0};
                    diff.write(reinterpret_cast<const char*>(pixel), 3);
                }
            }
        }
        const std::uint64_t pixels = static_cast<std::uint64_t>(cropW) * cropH;
        const double ratio = static_cast<double>(different) / pixels;
        std::printf("old=%dx%d new=%dx%d crop=%d,%d,%d,%d pixels=%llu different=%llu (%.6f) mean_rank_error=%.6f max=%.6f\n",
                    oldImage.width, oldImage.height, newImage.width, newImage.height, cropX, cropY, cropW, cropH,
                    static_cast<unsigned long long>(pixels), static_cast<unsigned long long>(different), ratio,
                    static_cast<double>(error) / pixels, maxDifferent);
        return ratio <= maxDifferent ? 0 : 2;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "reference_compare: %s\n", e.what());
        return 1;
    }
}
