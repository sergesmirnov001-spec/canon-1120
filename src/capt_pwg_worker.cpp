#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <setupapi.h>
#include <winioctl.h>

#include "UsbPrintStreambuf.hpp"
#include "libcapt/BasicCaptPrinter.hpp"
#include "libcapt/Compression/ScoaStreambuf.hpp"
#include "libcapt/Protocol/Enums.hpp"
#include "libcapt/Protocol/PageParams.hpp"
#include "libcapt/Utility/BufferedPage.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <fstream>
#include <iostream>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace Capt;
using namespace std::literals::chrono_literals;

class UsbGlobalLock {
public:
    UsbGlobalLock() {
        handle = CreateMutexW(nullptr, FALSE, L"Global\\CanonCAPTUSB");
        if (!handle) handle = CreateMutexW(nullptr, FALSE, L"Local\\CanonCAPTUSB");
        if (handle) {
            WaitForSingleObject(handle, 60000);
        }
    }
    ~UsbGlobalLock() {
        if (handle) {
            ReleaseMutex(handle);
            CloseHandle(handle);
        }
    }
    UsbGlobalLock(const UsbGlobalLock&) = delete;
    UsbGlobalLock& operator=(const UsbGlobalLock&) = delete;
private:
    HANDLE handle = nullptr;
};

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

static bool parsePageRanges(const std::wstring& text, std::set<int>& out) {
    if (text.empty()) return true;
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && (text[i] == L',' || std::iswspace(text[i]))) ++i;
        if (i >= text.size()) break;
        wchar_t* end = nullptr;
        long first = std::wcstol(text.c_str() + i, &end, 10);
        if (end == text.c_str() + i || first < 1 || first > 10000) return false;
        i = static_cast<size_t>(end - text.c_str());
        long last = first;
        if (i < text.size() && text[i] == L'-') {
            ++i;
            last = std::wcstol(text.c_str() + i, &end, 10);
            if (end == text.c_str() + i || last < first || last > 10000) return false;
            i = static_cast<size_t>(end - text.c_str());
        }
        for (long page = first; page <= last; ++page) {
            out.insert(static_cast<int>(page));
        }
    }
    return !out.empty();
}

// If the PWG already contains only the selected pages (some drivers filter
// before submission), page numbers can point past the decoded page count.
// In that case print everything instead of nothing.
static std::vector<size_t> selectPages(size_t pageCount, const std::set<int>& ranges) {
    std::vector<size_t> selected;
    if (ranges.empty() || static_cast<int>(pageCount) < *ranges.rbegin()) {
        selected.reserve(pageCount);
        for (size_t i = 0; i < pageCount; ++i) selected.push_back(i);
        return selected;
    }
    for (size_t i = 0; i < pageCount; ++i) {
        if (ranges.count(static_cast<int>(i + 1)) != 0) selected.push_back(i);
    }
    return selected;
}

// Fit the raster into the Canon-1120 printable area measured from Windows XP
// captures: 4736 x 6778 at 600 dpi, origin 112/120 on a 4960 x 7015 sheet.
static bool fitToPrintable(DecodedPage& page) {
    constexpr uint32_t kTargetWidth = 4736;
    constexpr uint32_t kTargetHeight = 6778;
    if (page.width == 0 || page.height == 0) return false;

    const uint32_t srcLine = (page.width + 7) / 8;
    const uint32_t dstLine = (kTargetWidth + 7) / 8;
    std::vector<uint8_t> fitted(static_cast<size_t>(dstLine) * kTargetHeight, 0);

    const double scale = std::min(
        static_cast<double>(kTargetWidth) / page.width,
        static_cast<double>(kTargetHeight) / page.height);
    const uint32_t dstWidth = std::max(1u, static_cast<uint32_t>(page.width * scale));
    const uint32_t dstHeight = std::max(1u, static_cast<uint32_t>(page.height * scale));
    const uint32_t offsetX = (kTargetWidth - dstWidth) / 2;
    const uint32_t offsetY = (kTargetHeight - dstHeight) / 2;

    for (uint32_t y = 0; y < dstHeight; ++y) {
        const uint32_t srcY = static_cast<uint32_t>(
            static_cast<uint64_t>(y) * page.height / dstHeight);
        const uint8_t* srcRow = page.bitmap.data() + static_cast<size_t>(srcY) * srcLine;
        uint8_t* dstRow = fitted.data() + static_cast<size_t>(y + offsetY) * dstLine;
        for (uint32_t x = 0; x < dstWidth; ++x) {
            const uint32_t srcX = static_cast<uint32_t>(
                static_cast<uint64_t>(x) * page.width / dstWidth);
            if ((srcRow[srcX / 8] & (0x80u >> (srcX & 7))) != 0) {
                const uint32_t outX = x + offsetX;
                dstRow[outX / 8] |= static_cast<uint8_t>(0x80u >> (outX & 7));
            }
        }
    }

    page.bitmap = std::move(fitted);
    page.width = kTargetWidth;
    page.height = kTargetHeight;
    page.params.MarginLeft = 112;
    page.params.MarginTop = 120;
    page.params.ImageLineSize = static_cast<uint16_t>(dstLine);
    page.params.ImageLines = static_cast<uint16_t>(kTargetHeight);
    page.params.PaperWidth = 4960;
    page.params.PaperHeight = 7015;
    return true;
}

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
        if (page.width > 20000 || page.height > 30000) {
            error = "PWG dimensions are too large";
            return std::nullopt;
        }
        const uint64_t decodedBytes =
            static_cast<uint64_t>((page.width + 7) / 8) * page.height;
        if (decodedBytes > 256ull * 1024 * 1024) {
            error = "PWG bitmap is too large";
            return std::nullopt;
        }
        if (pages.size() >= 1000) {
            error = "too many PWG pages";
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
        if (path.find(L"VID_04A9&PID_262B") != std::wstring::npos ||
            path.find(L"vid_04a9&pid_262b") != std::wstring::npos) {
            SetupDiDestroyDeviceInfoList(devices);
            return path;
        }
    }
    SetupDiDestroyDeviceInfoList(devices);
    return L"";
}

static bool printPages(const std::vector<DecodedPage>& pages, const std::wstring& devicePath,
    const std::set<int>& ranges, bool fit) {
    UsbGlobalLock usbLock;
    UsbPrintStreambuf transport;
    if (!transport.Open(devicePath.c_str())) {
        std::fprintf(stderr, "cannot open USBPRINT device (Win32 %lu)\n", GetLastError());
        return false;
    }
    std::iostream printerStream(&transport);
    BasicCaptPrinter<DummyStopToken> printer(printerStream);
    DummyStopSource stopSource;
    DummyStopToken stopToken(stopSource);

    struct CaptSessionGuard {
        BasicCaptPrinter<DummyStopToken>& printer;
        bool reserved = false;
        bool online = false;
        ~CaptSessionGuard() {
            if (online) {
                try { printer.GoOffline(); } catch (...) {}
            }
            if (reserved) {
                try { printer.ReleaseUnit(); } catch (...) {}
            }
        }
    } session{printer};

    try {
        bool reserved = false;
        for (int wait = 0; wait < 300; ++wait) {
            ExtendedStatus status;
            try {
                status = printer.GetStatus();
            } catch (const std::exception& e) {
                std::fprintf(stderr, "status retry: %s\n", e.what());
                std::this_thread::sleep_for(1s);
                continue;
            }
            std::fprintf(stderr, "status basic=0x%02X paper=0x%02X engine=0x%04X\n",
                static_cast<unsigned>(status.Basic), status.PaperAvailableBits,
                static_cast<unsigned>(status.Engine));

            if (!reserved) {
                try {
                    printer.ReserveUnit();
                    reserved = true;
                    session.reserved = true;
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
            reserved = true;
            session.reserved = true;
        }
        printer.ClearError();
        const std::vector<size_t> selected = selectPages(pages.size(), ranges);
        if (selected.empty()) {
            std::fprintf(stderr, "no pages selected\n");
            return false;
        }
        std::puts("CAPT_WORKER_PROGRESS 1");
        std::fflush(stdout);
        for (size_t outIndex = 0; outIndex < selected.size(); ++outIndex) {
            const DecodedPage& source = pages[selected[outIndex]];
            DecodedPage fitted;
            const DecodedPage* page = &source;
            if (fit) {
                fitted = source;
                if (!fitToPrintable(fitted)) {
                    std::fprintf(stderr, "page fit failed\n");
                    return false;
                }
                page = &fitted;
            }
            const unsigned pageNumber = static_cast<unsigned>(outIndex);
            std::printf("NATIVE_STREAM_PAGE_BEGIN %u\n", pageNumber);
            std::fflush(stdout);
            for (int attempt = 0; attempt < 3; ++attempt) {
                if (printer.GoOnline(pageNumber)) {
                    session.online = true;
                    break;
                }
                std::this_thread::sleep_for(1s);
                if (attempt == 2) {
                    std::fprintf(stderr, "cannot bring printer online\n");
                    return false;
                }
            }
            MemoryStreambuf raster(const_cast<std::vector<uint8_t>&>(page->bitmap));
            Compression::ScoaStreambuf scoa(raster, page->params.ImageLineSize, page->params.ImageLines);
            Utility::BufferedPage buffered(pageNumber, page->params, &scoa);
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
        if (session.online) {
            try { printer.GoOffline(); } catch (...) {}
            session.online = false;
        }
        if (session.reserved) {
            try { printer.ReleaseUnit(); } catch (...) {}
            session.reserved = false;
        }
        std::printf("NATIVE_STREAM_COMPLETED pages=%zu\n", selected.size());
        std::fflush(stdout);
        return true;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "CAPT exception: %s\n", e.what());
        return false;
    }
}

static int printStatus() {
    UsbGlobalLock usbLock;
    std::wstring devicePath = findPrinterPath();
    if (devicePath.empty()) {
        std::puts("STATUS device=none");
        return 5;
    }
    UsbPrintStreambuf transport;
    if (!transport.Open(devicePath.c_str())) {
        std::printf("STATUS device=open-failed error=%lu\n", GetLastError());
        return 6;
    }
    std::iostream printerStream(&transport);
    BasicCaptPrinter<DummyStopToken> printer(printerStream);
    for (int attempt = 0; attempt < 3; ++attempt) {
        try {
            auto status = printer.GetStatus();
            std::printf("STATUS basic=0x%02X paper=0x%02X engine=0x%04X ready=%d\n",
                static_cast<unsigned>(status.Basic),
                static_cast<unsigned>(status.PaperAvailableBits),
                static_cast<unsigned>(status.Engine),
                status.Ready() ? 1 : 0);
            std::printf("DEVICE=%ls\n", devicePath.c_str());
            return 0;
        } catch (const std::exception& e) {
            if (attempt == 2) {
                std::printf("STATUS error=%s\n", e.what());
                return 6;
            }
            std::this_thread::sleep_for(1s);
        }
    }
    return 6;
}

int wmain(int argc, wchar_t** argv) {
    std::wstring pwgPath;
    std::wstring rangeText;
    bool fit = false;
    bool status = false;
    bool dryRun = false;
    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];
        if (arg == L"--native-pwg-session-stream" && i + 1 < argc) {
            pwgPath = argv[++i];
            continue;
        }
        if (arg == L"--page-ranges" && i + 1 < argc) {
            rangeText = argv[++i];
            continue;
        }
        if (arg == L"--fit") {
            fit = true;
            continue;
        }
        if (arg == L"--status") {
            status = true;
            continue;
        }
        if (arg == L"--dry-run") {
            dryRun = true;
            continue;
        }
        if (arg.size() > 4 && arg.substr(arg.size() - 4) == L".pwg") {
            pwgPath = arg;
            break;
        }
    }
    if (status) {
        return printStatus();
    }
    if (pwgPath.empty()) {
        std::fprintf(stderr, "usage: %ls --native-pwg-session-stream file.pwg [--page-ranges 1-3,5] [--fit] [--dry-run]\n", argv[0]);
        std::fprintf(stderr, "       %ls --status\n", argv[0]);
        return 2;
    }

    std::set<int> ranges;
    if (!parsePageRanges(rangeText, ranges)) {
        std::fprintf(stderr, "invalid --page-ranges value\n");
        return 2;
    }

    std::ifstream input(pwgPath, std::ios::binary);
    if (!input) {
        std::fprintf(stderr, "cannot open PWG file\n");
        return 3;
    }
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (data.size() > 200ull * 1024 * 1024) {
        std::fprintf(stderr, "PWG file is too large\n");
        return 3;
    }
    std::string error;
    auto pages = decodePwg(data, error);
    if (!pages) {
        std::fprintf(stderr, "PWG decode failed: %s\n", error.c_str());
        return 4;
    }
    std::fprintf(stderr, "decoded %zu page(s)\n", pages->size());
    if (dryRun) {
        std::vector<size_t> selected = selectPages(pages->size(), ranges);
        if (selected.empty()) {
            std::fprintf(stderr, "no pages selected\n");
            return 4;
        }
        if (fit) {
            for (size_t index : selected) {
                DecodedPage copy = (*pages)[index];
                if (!fitToPrintable(copy)) {
                    std::fprintf(stderr, "page fit failed\n");
                    return 4;
                }
            }
        }
        std::printf("DRY_RUN pages=%zu selected=%zu fit=%d\n",
            pages->size(), selected.size(), fit ? 1 : 0);
        return 0;
    }
    std::wstring devicePath = findPrinterPath();
    if (devicePath.empty()) {
        std::fprintf(stderr, "USBPRINT device not found\n");
        return 5;
    }
    std::fwprintf(stderr, L"device: %ls\n", devicePath.c_str());
    if (!printPages(*pages, devicePath, ranges, fit)) {
        return 6;
    }
    return 0;
}
