#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <vector>
#include <string>
#include <stdexcept>

static uint32_t be32(const std::vector<uint8_t>& data, size_t offset) {
    return (static_cast<uint32_t>(data[offset]) << 24) |
           (static_cast<uint32_t>(data[offset + 1]) << 16) |
           (static_cast<uint32_t>(data[offset + 2]) << 8) |
           static_cast<uint32_t>(data[offset + 3]);
}

static uint32_t le32(const std::vector<uint8_t>& data, size_t offset) {
    return static_cast<uint32_t>(data[offset]) |
           (static_cast<uint32_t>(data[offset + 1]) << 8) |
           (static_cast<uint32_t>(data[offset + 2]) << 16) |
           (static_cast<uint32_t>(data[offset + 3]) << 24);
}

struct PageInfo {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t bitsPerPixel = 0;
    uint32_t bytesPerLine = 0;
    uint32_t colorSpace = 0;
    uint32_t compression = 0;
    uint32_t xdpi = 0;
    uint32_t ydpi = 0;
};

static bool decodePackBits(const std::vector<uint8_t>& data, size_t& pos, uint8_t* out, size_t outSize, bool reversed) {
    size_t produced = 0;
    while (produced < outSize) {
        if (pos >= data.size()) {
            return false;
        }
        int code = data[pos++];
        if (code == 128) {
            continue;
        }
        bool isRepeat = reversed ? (code < 128) : (code > 128);
        size_t count = static_cast<size_t>(code < 128 ? code + 1 : 257 - code);
        if (isRepeat) {
            if (pos >= data.size() || produced + count > outSize) {
                return false;
            }
            std::memset(out + produced, data[pos++], count);
            produced += count;
        } else {
            if (pos + count > data.size() || produced + count > outSize) {
                return false;
            }
            std::memcpy(out + produced, data.data() + pos, count);
            pos += count;
            produced += count;
        }
    }
    return true;
}

int main(int argc, char* argv[]) {
    if (argc < 3 || argc > 4) {
        std::printf("Usage: %s input.pwg output.pbm [reverse]\n", argv[0]);
        return 1;
    }
    bool reversed = (argc == 4);
    std::ifstream file(argv[1], std::ios::binary);
    if (!file) {
        std::printf("Cannot open %s\n", argv[1]);
        return 1;
    }
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (data.size() < 1800) {
        std::printf("File too short\n");
        return 1;
    }
    if (std::memcmp(data.data(), "RaS2", 4) != 0) {
        std::printf("Not a PWG/CUPS v2 raster file\n");
        return 1;
    }
    size_t header = 4;
    PageInfo page;
    page.xdpi = be32(data, header + 276);
    page.ydpi = be32(data, header + 280);
    page.width = be32(data, header + 372);
    page.height = be32(data, header + 376);
    page.bitsPerPixel = be32(data, header + 388);
    page.bytesPerLine = be32(data, header + 392);
    page.colorSpace = be32(data, header + 400);
    page.compression = be32(data, header + 404);

    std::printf("width=%u height=%u bpp=%u bytesPerLine=%u colorSpace=%u compression=%u dpi=%ux%u\n",
        page.width, page.height, page.bitsPerPixel, page.bytesPerLine,
        page.colorSpace, page.compression, page.xdpi, page.ydpi);

    if (page.bitsPerPixel != 8 && page.bitsPerPixel != 1) {
        std::printf("Unsupported bpp\n");
        return 1;
    }
    if (page.width == 0 || page.height == 0 || page.bytesPerLine == 0) {
        std::printf("Invalid dimensions\n");
        return 1;
    }

    const size_t outLineSize = (page.width + 7) / 8;
    std::vector<uint8_t> bitmap(outLineSize * page.height, 0);
    std::vector<uint8_t> row(page.bytesPerLine);
    size_t pos = header + 1796;
    uint32_t line = 0;
    while (line < page.height) {
        if (pos >= data.size()) {
            std::printf("Unexpected EOF at line %u pos %zu\n", line, pos);
            return 1;
        }
        uint8_t repeat = data[pos++];
        if (page.compression == 0) {
            if (pos + row.size() > data.size()) {
                std::printf("Unexpected EOF in raw row at line %u pos %zu\n", line, pos);
                return 1;
            }
            std::memcpy(row.data(), data.data() + pos, row.size());
            pos += row.size();
        } else if (!decodePackBits(data, pos, row.data(), row.size(), reversed)) {
            std::printf("PackBits decode failed at line %u pos %zu\n", line, pos);
            return 1;
        }
        uint32_t copies = static_cast<uint32_t>(repeat) + 1;
        for (uint32_t r = 0; r < copies && line < page.height; ++r, ++line) {
            uint8_t* dst = bitmap.data() + static_cast<size_t>(line) * outLineSize;
            if (page.bitsPerPixel == 8) {
                for (uint32_t x = 0; x < page.width; ++x) {
                    if (row[x] < 128) {
                        dst[x / 8] |= static_cast<uint8_t>(0x80u >> (x & 7));
                    }
                }
            } else {
                std::memcpy(dst, row.data(), outLineSize);
            }
        }
    }
    std::printf("Decoded %u lines, consumed %zu of %zu bytes\n", line, pos, data.size());

    std::ofstream out(argv[2], std::ios::binary);
    if (!out) {
        std::printf("Cannot write %s\n", argv[2]);
        return 1;
    }
    out << "P4\n" << page.width << " " << page.height << "\n";
    out.write(reinterpret_cast<const char*>(bitmap.data()), static_cast<std::streamsize>(bitmap.size()));
    return out.good() ? 0 : 1;
}
