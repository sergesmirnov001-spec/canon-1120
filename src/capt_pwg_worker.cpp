#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <winioctl.h>

#include "UsbPrintStreambuf.hpp"
#include "libcapt/BasicCaptPrinter.hpp"
#include "libcapt/Compression/ScoaStreambuf.hpp"
#include "libcapt/Protocol/Enums.hpp"
#include "libcapt/Protocol/PageParams.hpp"
#include "libcapt/Utility/BufferedPage.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace Capt;
using namespace std::literals::chrono_literals;

class DummyStopSource {
private:
    std::atomic<bool> stopReq{false};
public:
    bool stop_requested() const noexcept { return this->stopReq.load(); }
    bool request_stop() noexcept { return this->stopReq.exchange(true); }
};

class DummyStopToken {
private:
    DummyStopSource* src = nullptr;
public:
    DummyStopToken() noexcept = default;
    explicit DummyStopToken(DummyStopSource& src) noexcept : src(&src) {}
    bool stop_requested() const noexcept { return this->src != nullptr && this->src->stop_requested(); }
};

class MemoryStreambuf : public std::streambuf {
private:
    char* begin = nullptr;
    char* end = nullptr;
public:
    explicit MemoryStreambuf(std::vector<uint8_t>& data) {
        this->begin = reinterpret_cast<char*>(data.data());
        this->end = this->begin + data.size();
        this->setg(this->begin, this->begin, this->end);
    }
};

static uint32_t be32(const std::vector<uint8_t>& data, size_t offset) {
    if (offset + 4 > data.size()) {
        throw std::runtime_error("PWG header truncated");
    }
    return (static_cast<uint32_t>(data[offset]) << 24) |
           (static_cast<uint32_t>(data[offset + 1]) << 16) |
           (static_cast<uint32_t>(data[offset + 2]) << 8) |
           static_cast<uint32_t>(data[offset + 3]);
}

struct DecodedPage {
    PageParams params;
    std::vector<uint8_t> bitmap;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t bitsPerPixel = 0;
    uint32_t colorSpace = 0;
    uint32_t compression = 0;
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
        size_t fullCount = static_cast<size_t>(code < 128 ? code + 1 : 257 - code);
        size_t writeCount = fullCount;
        if (produced + writeCount > outSize) {
            writeCount = outSize - produced;
        }
        if (isRepeat) {
            if (pos >= data.size()) {
                return false;
            }
            std::memset(out + produced, data[pos++], writeCount);
            produced += writeCount;
        } else {
            if (pos + fullCount > data.size()) {
                return false;
            }
            std::memcpy(out + produced, data.data() + pos, writeCount);
            pos += fullCount;
            produced += writeCount;
        }
    }
    return true;
}

static bool decodePageRows(const std::vector<uint8_t>& data, size_t start, const DecodedPage& page,
    uint32_t sourceRowSize, std::vector<uint8_t>& bitmap, size_t& endPos, bool reversed, bool padMissing) {
    const size_t outLineSize = (page.width + 7) / 8;
    bitmap.assign(outLineSize * page.height, 0);
    std::vector<uint8_t> row(sourceRowSize);
    size_t pos = start;
    uint32_t line = 0;
    while (line < page.height) {
        if (pos >= data.size()) {
            std::fprintf(stderr, "eof at line %u pos %zu\n", line, pos);
            if (padMissing) {
                break;
            }
            return false;
        }
        uint8_t repeat = data[pos++];
        if (!decodePackBits(data, pos, row.data(), row.size(), reversed)) {
            std::fprintf(stderr, "row decode failed at line %u pos %zu\n", line, pos);
            return false;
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
            } else if (page.bitsPerPixel == 1) {
                std::memcpy(dst, row.data(), outLineSize);
            } else {
                return false;
            }
        }
    }
    if (line < page.height && padMissing) {
        line = page.height;
    }
    endPos = pos;
    std::fprintf(stderr, "decode end line=%u/%u pos=%zu\n", line, page.height, pos);
    return line == page.height;
}

static std::optional<std::vector<DecodedPage>> decodePwg(const std::vector<uint8_t>& data, std::string& error) {
    std::vector<DecodedPage> pages;
    size_t pos = 0;
    while (pos + 4 <= data.size()) {
        if (std::memcmp(data.data() + pos, "RaS2", 4) != 0) {
            break;
        }
        if (pos + 1800 > data.size()) {
            error = "truncated PWG header";
            return std::nullopt;
        }
        size_t header = pos + 4;
        DecodedPage page;
        page.width = be32(data, header + 372);
        page.height = be32(data, header + 376);
        page.bitsPerPixel = be32(data, header + 388);
        uint32_t bytesPerLine = be32(data, header + 392);
        page.colorSpace = be32(data, header + 400);
        page.compression = be32(data, header + 404);
        uint32_t xdpi = be32(data, header + 276);
        uint32_t ydpi = be32(data, header + 280);
        std::fprintf(stderr, "page %zu: w=%u h=%u bpp=%u bpl=%u cs=%u comp=%u\n",
            pages.size(), page.width, page.height, page.bitsPerPixel, bytesPerLine,
            page.colorSpace, page.compression);
        if (page.width == 0 || page.height == 0 || bytesPerLine == 0) {
            error = "invalid PWG dimensions";
            return std::nullopt;
        }
        if (xdpi != 600 || ydpi != 600) {
            error = "PWG is not 600 dpi";
            return std::nullopt;
        }
        if (page.bitsPerPixel != 1 && page.bitsPerPixel != 8) {
            error = "unsupported PWG bits per pixel";
            return std::nullopt;
        }
        if (page.bitsPerPixel == 8 && bytesPerLine < page.width) {
            error = "invalid 8-bit row size";
            return std::nullopt;
        }
        if (page.bitsPerPixel == 1 && bytesPerLine < (page.width + 7) / 8) {
            error = "invalid 1-bit row size";
            return std::nullopt;
        }
        page.params = PageParams{
            .PaperSize = 0x09,
            .TonerDensity = 0x3f,
            .Mode = 0,
            .Resolution = ResolutionIdx::RES_600,
            .SmoothEnable = true,
            .TonerSaving = false,
            .MarginLeft = 1,
            .MarginTop = 1,
            .ImageLineSize = static_cast<uint16_t>((page.width + 7) / 8),
            .ImageLines = static_cast<uint16_t>(page.height),
            .PaperWidth = 4960,
            .PaperHeight = 7014,
        };
        size_t endPos = header + 1796;
        std::vector<uint8_t> bitmap;
        // Windows/CUPS PWG streams use the reversed PackBits variant:
        // code < 128 = repeat, code > 128 = literal.
        bool ok = decodePageRows(data, endPos, page, bytesPerLine, bitmap, endPos, true, false);
        if (!ok) {
            size_t retry = header + 1796;
            ok = decodePageRows(data, retry, page, bytesPerLine, bitmap, retry, false, false);
            endPos = retry;
        }
        if (!ok) {
            error = "PWG row decode failed";
            return std::nullopt;
        }
        page.bitmap = std::move(bitmap);
        pages.push_back(std::move(page));
        pos = endPos;
        if (pos + 4 > data.size() || std::memcmp(data.data() + pos, "RaS2", 4) != 0) {
            break;
        }
    }
    if (pages.empty()) {
        error = "no PWG pages";
        return std::nullopt;
    }
    return pages;
}

static std::wstring findPrinterPath() {
    static const GUID usbPrintGuid = {
        0x28d78fad, 0x5a12, 0x11d1, {0xae, 0x5b, 0x00, 0x00, 0xf8, 0x03, 0xa8, 0xc2}
    };
    HDEVINFO devices = SetupDiGetClassDevsW(&usbPrintGuid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devices == INVALID_HANDLE_VALUE) {
        return L"";
    }
    std::wstring fallback;
    for (DWORD index = 0; ; ++index) {
        SP_DEVICE_INTERFACE_DATA interfaceData{};
        interfaceData.cbSize = sizeof(interfaceData);
        if (!SetupDiEnumDeviceInterfaces(devices, nullptr, &usbPrintGuid, index, &interfaceData)) {
            break;
        }
        DWORD needed = 0;
        SetupDiGetDeviceInterfaceDetailW(devices, &interfaceData, nullptr, 0, &needed, nullptr);
        if (needed == 0) {
            continue;
        }
        std::vector<uint8_t> buffer(needed);
        auto detail = reinterpret_cast<PSP_DEVICE_INTERFACE_DETAIL_DATA_W>(buffer.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(devices, &interfaceData, detail, needed, nullptr, nullptr)) {
            continue;
        }
        std::wstring path = detail->DevicePath;
        if (fallback.empty()) {
            fallback = path;
        }
        if (path.find(L"VID_04A9&PID_262B") != std::wstring::npos ||
            path.find(L"vid_04a9&pid_262b") != std::wstring::npos) {
            SetupDiDestroyDeviceInfoList(devices);
            return path;
        }
    }
    SetupDiDestroyDeviceInfoList(devices);
    return fallback;
}

static bool printPages(const std::vector<DecodedPage>& pages, const std::wstring& devicePath) {
    UsbPrintStreambuf transport;
    if (!transport.Open(devicePath.c_str())) {
        std::fprintf(stderr, "cannot open USBPRINT device (Win32 %lu)\n", GetLastError());
        return false;
    }
    std::iostream printerStream(&transport);
    BasicCaptPrinter<DummyStopToken> printer(printerStream);
    DummyStopSource stopSource;
    DummyStopToken stopToken(stopSource);

    try {
        bool reserved = false;
        for (int wait = 0; wait < 300; ++wait) {
            auto status = printer.GetStatus();
            std::fprintf(stderr, "status basic=0x%02X paper=0x%02X engine=0x%04X\n",
                static_cast<unsigned>(status.Basic), status.PaperAvailableBits,
                static_cast<unsigned>(status.Engine));

            if (!reserved) {
                try {
                    printer.ReserveUnit();
                    reserved = true;
                } catch (const std::exception& e) {
                    std::fprintf(stderr, "reserve not ready: %s\n", e.what());
                }
            }

            if (reserved && (status.ClearErrorNeeded() || status.Misprint())) {
                try {
                    printer.ClearError(&status);
                    status = printer.GetStatus();
                } catch (const std::exception& e) {
                    std::fprintf(stderr, "clear error failed: %s\n", e.what());
                }
            }

            const char* reason = nullptr;
            if ((status.Engine & EngineReadyStatus::JAM) != 0) {
                reason = "media-jam";
            } else if ((status.Engine & EngineReadyStatus::DOOR_OPEN) != 0) {
                reason = "door-open";
            } else if ((status.Engine & EngineReadyStatus::NO_PRINT_PAPER) != 0) {
                reason = "media-empty";
            } else if (!status.Ready()) {
                reason = "none";
            }
            if (reason == nullptr && status.Ready()) {
                break;
            }
            std::printf("CAPT_WORKER_WAIT %s\n", reason != nullptr ? reason : "none");
            std::fflush(stdout);
            std::this_thread::sleep_for(1s);
            if (wait == 299) {
                return false;
            }
        }
        if (!reserved) {
            printer.ReserveUnit();
        }
        printer.ClearError();
        std::puts("CAPT_WORKER_PROGRESS 1");
        std::fflush(stdout);
        for (size_t i = 0; i < pages.size(); ++i) {
            const DecodedPage& page = pages[i];
            const unsigned pageNumber = static_cast<unsigned>(i);
            std::printf("NATIVE_STREAM_PAGE_BEGIN %u\n", pageNumber);
            std::fflush(stdout);
            for (int attempt = 0; attempt < 3; ++attempt) {
                if (printer.GoOnline(pageNumber)) {
                    break;
                }
                std::this_thread::sleep_for(1s);
                if (attempt == 2) {
                    std::fprintf(stderr, "cannot bring printer online\n");
                    return false;
                }
            }
            MemoryStreambuf raster(const_cast<std::vector<uint8_t>&>(page.bitmap));
            Compression::ScoaStreambuf scoa(raster, page.params.ImageLineSize, page.params.ImageLines);
            Utility::BufferedPage buffered(pageNumber, page.params, &scoa);
            if (!printer.WriteVideoData(buffered.Params, buffered)) {
                std::fprintf(stderr, "video write failed for page %u\n", pageNumber);
                return false;
            }
            std::puts("CAPT_WORKER_PROGRESS 2");
            std::fflush(stdout);
            std::this_thread::sleep_for(1s);
            auto end = printer.WaitPrintEnd(stopToken);
            if (!end) {
                std::fprintf(stderr, "print wait interrupted\n");
                return false;
            }
            if (end->VideoDataError()) {
                std::fprintf(stderr, "printer reported video data error\n");
                return false;
            }
            std::printf("NATIVE_STREAM_PAGE_CONFIRMED %u\n", pageNumber);
            std::fflush(stdout);
        }
        printer.GoOffline();
        printer.ReleaseUnit();
        std::printf("NATIVE_STREAM_COMPLETED pages=%zu\n", pages.size());
        std::fflush(stdout);
        return true;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "CAPT exception: %s\n", e.what());
        return false;
    }
}

int wmain(int argc, wchar_t** argv) {
    std::wstring pwgPath;
    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];
        if (arg == L"--native-pwg-session-stream" && i + 1 < argc) {
            pwgPath = argv[++i];
            break;
        }
        if (arg.size() > 4 && arg.substr(arg.size() - 4) == L".pwg") {
            pwgPath = arg;
            break;
        }
    }
    if (pwgPath.empty()) {
        std::fprintf(stderr, "usage: %ls --native-pwg-session-stream file.pwg\n", argv[0]);
        return 2;
    }

    std::ifstream input(pwgPath, std::ios::binary);
    if (!input) {
        std::fprintf(stderr, "cannot open PWG file\n");
        return 3;
    }
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    std::string error;
    auto pages = decodePwg(data, error);
    if (!pages) {
        std::fprintf(stderr, "PWG decode failed: %s\n", error.c_str());
        return 4;
    }
    std::fprintf(stderr, "decoded %zu page(s)\n", pages->size());
    std::wstring devicePath = findPrinterPath();
    if (devicePath.empty()) {
        std::fprintf(stderr, "USBPRINT device not found\n");
        return 5;
    }
    std::fwprintf(stderr, L"device: %ls\n", devicePath.c_str());
    if (!printPages(*pages, devicePath)) {
        return 6;
    }
    return 0;
}
