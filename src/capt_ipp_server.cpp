// Local IPP print service for Canon LBP-810/1120.
//
// Receives PWG Raster from Microsoft IPP Class Driver, runs
// capt_pwg_worker.exe, and reports correct job/page counts back to Windows.
//
// Console: capt_ipp_server.exe --console --port 18632
// Service: sc.exe create CanonCAPTIPP ... capt_ipp_server.exe --service

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "ws2_32.lib")

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

// ---------------------------------------------------------------------------
// Globals
// ---------------------------------------------------------------------------

static std::atomic<bool> g_stop{false};
static std::atomic<int> g_nextJob{1};
static uint16_t g_port = 20631;
static std::string g_printerName = "Canon LBP-810-1120 IPP";
static std::wstring g_workerPath;
static std::wstring g_workDir;
static Clock::time_point g_startTime = Clock::now();
static std::string g_uuid;

struct JobInfo {
    int id = 0;
    std::string name = "document";
    std::string user = "windows";
    int state = 3; // 3 pending, 4 processing, 9 completed, 8 aborted, 7 canceled
    int copies = 1;
    int pages = 0;
    int sheets = 0;
    std::string reasons = "none";
    std::time_t created = 0;
    std::time_t completed = 0;
};

static std::mutex g_jobsMutex;
static std::map<int, JobInfo> g_jobs;

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

static uint16_t be16(const uint8_t* p) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}
static uint32_t be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}
static void put16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(static_cast<uint8_t>(x >> 8));
    v.push_back(static_cast<uint8_t>(x));
}
static void put32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>(x >> 24));
    v.push_back(static_cast<uint8_t>(x >> 16));
    v.push_back(static_cast<uint8_t>(x >> 8));
    v.push_back(static_cast<uint8_t>(x));
}
static std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}
static std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(::tolower(static_cast<unsigned char>(c)));
    return s;
}
static std::wstring widen(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
static std::string narrow(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
static std::string nowIso() {
    std::time_t t = std::time(nullptr);
    char buf[64]{};
    std::tm tm{};
    localtime_s(&tm, &t);
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", &tm);
    return buf;
}

static std::mutex g_logMutex;
static void logLine(const std::string& text) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    std::error_code ec;
    fs::create_directories(g_workDir, ec);
    std::ofstream out(fs::path(g_workDir) / "server.log", std::ios::app);
    out << nowIso() << " " << text << "\n";
}

// ---------------------------------------------------------------------------
// IPP encoding
// ---------------------------------------------------------------------------

class IppBuilder {
public:
    std::vector<uint8_t> data;

    void header(uint16_t status, uint32_t requestId) {
        data.push_back(1);
        data.push_back(1);
        put16(data, status);
        put32(data, requestId);
    }
    void group(uint8_t tag) { data.push_back(tag); }
    void end() { data.push_back(0x03); }

    void attr(uint8_t tag, const std::string& name, const std::vector<uint8_t>& value) {
        data.push_back(tag);
        put16(data, static_cast<uint16_t>(name.size()));
        data.insert(data.end(), name.begin(), name.end());
        put16(data, static_cast<uint16_t>(value.size()));
        data.insert(data.end(), value.begin(), value.end());
    }
    void str(uint8_t tag, const std::string& name, const std::string& value) {
        attr(tag, name, std::vector<uint8_t>(value.begin(), value.end()));
    }
    void integer(const std::string& name, int value) {
        std::vector<uint8_t> v;
        put32(v, static_cast<uint32_t>(value));
        attr(0x21, name, v);
    }
    void boolean(const std::string& name, bool value) {
        attr(0x22, name, std::vector<uint8_t>{static_cast<uint8_t>(value ? 1 : 0)});
    }
    void enumeration(const std::string& name, int value) {
        std::vector<uint8_t> v;
        put32(v, static_cast<uint32_t>(value));
        attr(0x23, name, v);
    }
    void range(const std::string& name, int lo, int hi) {
        std::vector<uint8_t> v;
        put32(v, static_cast<uint32_t>(lo));
        put32(v, static_cast<uint32_t>(hi));
        attr(0x33, name, v);
    }
    void resolution(const std::string& name, int xdpi, int ydpi) {
        std::vector<uint8_t> v;
        put32(v, static_cast<uint32_t>(xdpi));
        put32(v, static_cast<uint32_t>(ydpi));
        v.push_back(3); // dpi
        attr(0x32, name, v);
    }
};

static std::vector<uint8_t> ippError(uint32_t requestId, uint16_t status) {
    IppBuilder b;
    b.header(status, requestId);
    b.group(0x01);
    b.str(0x47, "attributes-charset", "utf-8");
    b.str(0x48, "attributes-natural-language", "en-us");
    b.end();
    return b.data;
}

// ---------------------------------------------------------------------------
// IPP request parsing
// ---------------------------------------------------------------------------

struct IppRequest {
    uint16_t op = 0;
    uint32_t requestId = 0;
    std::map<std::string, std::vector<uint8_t>> attrs;
    size_t dataPos = 0;
};

static bool parseIpp(const std::vector<uint8_t>& body, IppRequest& out) {
    if (body.size() < 8) return false;
    out.op = be16(body.data() + 2);
    out.requestId = be32(body.data() + 4);
    size_t pos = 8;
    while (pos < body.size()) {
        uint8_t tag = body[pos++];
        if (tag == 0x03) {
            out.dataPos = pos;
            return true;
        }
        if (tag >= 0x01 && tag <= 0x05) continue; // delimiter tags
        if (pos + 2 > body.size()) return false;
        uint16_t nameLen = be16(body.data() + pos);
        pos += 2;
        if (pos + nameLen + 2 > body.size()) return false;
        std::string name(reinterpret_cast<const char*>(body.data() + pos), nameLen);
        pos += nameLen;
        uint16_t valueLen = be16(body.data() + pos);
        pos += 2;
        if (pos + valueLen > body.size()) return false;
        out.attrs[name] = std::vector<uint8_t>(body.begin() + pos, body.begin() + pos + valueLen);
        pos += valueLen;
    }
    return false;
}

static std::string attrString(const IppRequest& r, const std::string& name, const std::string& def = "") {
    auto it = r.attrs.find(name);
    if (it == r.attrs.end()) return def;
    return std::string(it->second.begin(), it->second.end());
}
static int attrInt(const IppRequest& r, const std::string& name, int def = 0) {
    auto it = r.attrs.find(name);
    if (it == r.attrs.end() || it->second.size() < 4) return def;
    return static_cast<int>(be32(it->second.data()));
}

static int requestJobId(const IppRequest& r) {
    int id = attrInt(r, "job-id", 0);
    if (id > 0) return id;
    std::string uri = attrString(r, "job-uri");
    size_t p = uri.rfind("/job-");
    if (p != std::string::npos) return std::atoi(uri.c_str() + p + 5);
    return 0;
}

// ---------------------------------------------------------------------------
// Job helpers
// ---------------------------------------------------------------------------

static JobInfo* findJob(int id) {
    auto it = g_jobs.find(id);
    return it == g_jobs.end() ? nullptr : &it->second;
}

static void addJobAttributes(IppBuilder& b, const JobInfo& job) {
    b.group(0x02);
    b.str(0x45, "job-uri", "ipp://127.0.0.1:" + std::to_string(g_port) + "/ipp/print/job-" + std::to_string(job.id));
    b.integer("job-id", job.id);
    b.enumeration("job-state", job.state);
    b.str(0x44, "job-state-reasons", job.reasons);
    b.integer("copies", job.copies);
    b.str(0x42, "job-name", job.name);
    b.str(0x42, "job-originating-user-name", job.user);
    b.str(0x45, "job-printer-uri", "ipp://127.0.0.1:" + std::to_string(g_port) + "/ipp/print");
    b.integer("job-impressions", job.pages);
    b.integer("job-impressions-completed", job.pages);
    b.integer("job-media-sheets-completed", job.sheets);
    b.integer("job-k-octets", 0);
    b.integer("time-at-creation", static_cast<int>(job.created));
    if (job.completed) b.integer("time-at-completed", static_cast<int>(job.completed));
    b.end();
}

static void addPrinterAttributes(IppBuilder& b) {
    b.group(0x01);
    b.str(0x47, "attributes-charset", "utf-8");
    b.str(0x48, "attributes-natural-language", "en-us");

    b.group(0x04);
    const std::string base = "ipp://127.0.0.1:" + std::to_string(g_port);
    b.str(0x45, "printer-uri-supported", base + "/ipp/print");
    b.str(0x44, "uri-security-supported", "none");
    b.str(0x44, "uri-authentication-supported", "none");
    b.str(0x42, "printer-name", g_printerName);
    b.str(0x41, "printer-info", "Canon LBP-810/1120 CAPT IPP");
    b.str(0x41, "printer-make-and-model", "Canon LBP-810-1120");
    b.str(0x41, "printer-location", "Local USB via CAPT IPP, port " + std::to_string(g_port));
    b.str(0x41, "printer-device-id", "MFG:Canon;MDL:LBP-1120;CMD:CAPT;SN:CAPTIPP-" + std::to_string(g_port) + ";");
    b.enumeration("printer-state", 3); // idle
    b.str(0x44, "printer-state-reasons", "none");
    b.boolean("printer-is-accepting-jobs", true);
    b.integer("queued-job-count", 0);
    b.integer("printer-up-time", static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - g_startTime).count()));
    b.str(0x45, "printer-uuid", "urn:uuid:" + g_uuid);
    b.str(0x44, "ipp-versions-supported", "1.1");
    b.str(0x44, "ipp-versions-supported", "2.0");
    b.boolean("multiple-document-jobs-supported", false);
    b.boolean("color-supported", false);
    b.str(0x44, "compression-supported", "none");
    b.str(0x49, "document-format-supported", "image/pwg-raster");
    b.str(0x49, "document-format-default", "image/pwg-raster");
    // Only request 8-bit sGray. The 1-bit PWG path has inverted polarity on
    // some Windows builds; sGray is known-good with our decoder.
    b.str(0x44, "pwg-raster-document-type-supported", "sgray_8");
    b.resolution("pwg-raster-document-resolution-supported", 600, 600);
    b.resolution("printer-resolution-supported", 600, 600);
    b.resolution("printer-resolution-default", 600, 600);
    b.str(0x44, "media-supported", "iso_a4_210x297mm");
    b.str(0x44, "media-supported", "na_letter_8.5x11in");
    b.str(0x44, "media-default", "iso_a4_210x297mm");
    b.str(0x44, "media-ready", "iso_a4_210x297mm");
    b.str(0x44, "sides-supported", "one-sided");
    b.str(0x44, "sides-default", "one-sided");
    b.str(0x44, "print-color-mode-supported", "monochrome");
    b.str(0x44, "print-color-mode-default", "monochrome");
    b.enumeration("print-quality-supported", 4);
    b.enumeration("print-quality-default", 4);
    b.range("copies-supported", 1, 99);
    b.integer("copies-default", 1);
    b.enumeration("operations-supported", 0x0002); // Print-Job
    b.enumeration("operations-supported", 0x0004); // Validate-Job
    b.enumeration("operations-supported", 0x0005); // Create-Job
    b.enumeration("operations-supported", 0x0006); // Send-Document
    b.enumeration("operations-supported", 0x0008); // Cancel-Job
    b.enumeration("operations-supported", 0x0009); // Get-Job-Attributes
    b.enumeration("operations-supported", 0x000A); // Get-Jobs
    b.enumeration("operations-supported", 0x000B); // Get-Printer-Attributes
    b.end();
}

// ---------------------------------------------------------------------------
// HTTP socket helpers
// ---------------------------------------------------------------------------

class SocketReader {
public:
    explicit SocketReader(SOCKET s) : s(s) {}
    bool readLine(std::string& line) {
        line.clear();
        for (;;) {
            char c;
            if (!readExact(&c, 1)) return false;
            if (c == '\n') {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                return true;
            }
            line.push_back(c);
            if (line.size() > 65536) return false;
        }
    }
    bool readExact(void* dst, size_t n) {
        uint8_t* p = static_cast<uint8_t*>(dst);
        while (n) {
            if (pos < len) {
                size_t take = std::min(n, len - pos);
                std::memcpy(p, buf + pos, take);
                pos += take;
                p += take;
                n -= take;
                continue;
            }
            int r = recv(s, reinterpret_cast<char*>(buf), sizeof(buf), 0);
            if (r <= 0) return false;
            pos = 0;
            len = static_cast<size_t>(r);
        }
        return true;
    }
    bool readTo(std::vector<uint8_t>& out, size_t n) {
        out.resize(n);
        return n == 0 || readExact(out.data(), n);
    }
private:
    SOCKET s;
    uint8_t buf[8192];
    size_t pos = 0;
    size_t len = 0;
};

static bool readHttpRequest(SOCKET s, std::string& path, std::vector<uint8_t>& body) {
    SocketReader r(s);
    std::string line;
    if (!r.readLine(line)) return false;
    std::string method;
    {
        size_t a = line.find(' ');
        size_t b = line.find(' ', a + 1);
        if (a == std::string::npos || b == std::string::npos) return false;
        method = line.substr(0, a);
        path = line.substr(a + 1, b - a - 1);
    }
    if (method != "POST") return false;

    std::map<std::string, std::string> headers;
    for (;;) {
        if (!r.readLine(line)) return false;
        if (line.empty()) break;
        size_t c = line.find(':');
        if (c == std::string::npos) continue;
        std::string key = lower(trim(line.substr(0, c)));
        std::string value = trim(line.substr(c + 1));
        headers[key] = value;
    }

    auto expect = headers.find("expect");
    if (expect != headers.end() && lower(expect->second).find("100-continue") != std::string::npos) {
        const char* cont = "HTTP/1.1 100 Continue\r\n\r\n";
        send(s, cont, static_cast<int>(std::strlen(cont)), 0);
    }

    auto te = headers.find("transfer-encoding");
    if (te != headers.end() && lower(te->second).find("chunked") != std::string::npos) {
        for (;;) {
            if (!r.readLine(line)) return false;
            size_t semi = line.find(';');
            if (semi != std::string::npos) line = line.substr(0, semi);
            unsigned long chunk = std::strtoul(line.c_str(), nullptr, 16);
            if (chunk == 0) {
                // trailers
                while (r.readLine(line) && !line.empty()) {}
                break;
            }
            std::vector<uint8_t> part;
            if (!r.readTo(part, chunk)) return false;
            body.insert(body.end(), part.begin(), part.end());
            if (!r.readLine(line)) return false; // trailing CRLF
            if (body.size() > 200u * 1024u * 1024u) return false;
        }
    } else {
        auto cl = headers.find("content-length");
        if (cl == headers.end()) return false;
        unsigned long long n = std::strtoull(cl->second.c_str(), nullptr, 10);
        if (n > 200ull * 1024 * 1024) return false;
        if (!r.readTo(body, static_cast<size_t>(n))) return false;
    }
    return true;
}

static void sendHttp(SOCKET s, const std::vector<uint8_t>& ipp) {
    std::string head = "HTTP/1.1 200 OK\r\nContent-Type: application/ipp\r\nContent-Length: " +
        std::to_string(ipp.size()) + "\r\nConnection: close\r\n\r\n";
    send(s, head.data(), static_cast<int>(head.size()), 0);
    if (!ipp.empty()) send(s, reinterpret_cast<const char*>(ipp.data()), static_cast<int>(ipp.size()), 0);
}

// ---------------------------------------------------------------------------
// Worker execution
// ---------------------------------------------------------------------------

struct WorkerResult {
    bool ok = false;
    int pages = 0;
    std::string log;
};

static WorkerResult runWorker(const fs::path& pwg, int copies) {
    WorkerResult result;
    if (copies < 1) copies = 1;
    for (int copy = 0; copy < copies; ++copy) {
        fs::path logPath = pwg;
        logPath += L".log";
        std::wstring cmd = L"cmd.exe /d /s /c \"\"";
        cmd += g_workerPath;
        cmd += L"\" --native-pwg-session-stream \"";
        cmd += pwg.wstring();
        cmd += L"\" > \"";
        cmd += logPath.wstring();
        cmd += L"\" 2>&1\"";

        logLine("worker copy " + std::to_string(copy + 1) + "/" + std::to_string(copies) +
            " pwg=" + narrow(pwg.wstring()));
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
        cmdBuf.push_back(L'\0');
        if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            result.log = "CreateProcess failed: " + std::to_string(GetLastError());
            return result;
        }
        DWORD wait = WaitForSingleObject(pi.hProcess, 330000);
        DWORD code = 1;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (wait != WAIT_OBJECT_0) {
            result.log = "worker timeout";
            return result;
        }
        std::string text;
        {
            std::ifstream in(logPath, std::ios::binary);
            text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        result.log = text;
        logLine("worker exit=" + std::to_string(code) + " output=" + text.substr(0, 500));
        if (code != 0) return result;

        int pages = 1;
        size_t p = text.find("NATIVE_STREAM_COMPLETED pages=");
        if (p != std::string::npos) {
            p += std::strlen("NATIVE_STREAM_COMPLETED pages=");
            pages = std::atoi(text.c_str() + p);
            if (pages < 1) pages = 1;
        }
        result.pages += pages;
        std::error_code ec;
        fs::remove(logPath, ec);
    }
    result.ok = true;
    return result;
}

// ---------------------------------------------------------------------------
// IPP operations
// ---------------------------------------------------------------------------

// The request body is needed for Print-Job/Send-Document.
static std::vector<uint8_t> handleIpp(const std::vector<uint8_t>& body, const std::string& path) {
    IppRequest req;
    if (!parseIpp(body, req)) return ippError(0, 0x0400);

    logLine("IPP op=" + std::to_string(req.op) + " req=" + std::to_string(req.requestId) +
        " job=" + std::to_string(requestJobId(req)) +
        " copies=" + std::to_string(attrInt(req, "copies", 1)) +
        " format=" + attrString(req, "document-format", "") +
        " body=" + std::to_string(body.size()) +
        " data=" + std::to_string(body.size() > req.dataPos ? body.size() - req.dataPos : 0));

    if (req.op == 0x000B) {
        IppBuilder b;
        b.header(0x0000, req.requestId);
        addPrinterAttributes(b);
        return b.data;
    }
    if (req.op == 0x0004) {
        IppBuilder b;
        b.header(0x0000, req.requestId);
        b.group(0x01);
        b.str(0x47, "attributes-charset", "utf-8");
        b.str(0x48, "attributes-natural-language", "en-us");
        b.end();
        return b.data;
    }
    if (req.op == 0x0009) { // Get-Job-Attributes
        int id = requestJobId(req);
        std::lock_guard<std::mutex> lock(g_jobsMutex);
        JobInfo* job = findJob(id);
        if (!job) return ippError(req.requestId, 0x0406);
        IppBuilder b;
        b.header(0x0000, req.requestId);
        b.group(0x01);
        b.str(0x47, "attributes-charset", "utf-8");
        b.str(0x48, "attributes-natural-language", "en-us");
        addJobAttributes(b, *job);
        return b.data;
    }
    if (req.op == 0x0008) { // Cancel-Job
        int id = requestJobId(req);
        std::lock_guard<std::mutex> lock(g_jobsMutex);
        JobInfo* job = findJob(id);
        if (job) {
            job->state = 7;
            job->reasons = "job-canceled-by-user";
            job->completed = std::time(nullptr);
        }
        IppBuilder b;
        b.header(0x0000, req.requestId);
        b.group(0x01);
        b.str(0x47, "attributes-charset", "utf-8");
        b.str(0x48, "attributes-natural-language", "en-us");
        b.end();
        return b.data;
    }
    if (req.op == 0x000A) { // Get-Jobs
        IppBuilder b;
        b.header(0x0000, req.requestId);
        b.group(0x01);
        b.str(0x47, "attributes-charset", "utf-8");
        b.str(0x48, "attributes-natural-language", "en-us");
        std::lock_guard<std::mutex> lock(g_jobsMutex);
        for (const auto& [id, job] : g_jobs) {
            b.group(0x02);
            b.str(0x45, "job-uri", "ipp://127.0.0.1:" + std::to_string(g_port) + "/ipp/print/job-" + std::to_string(id));
            b.integer("job-id", id);
            b.enumeration("job-state", job.state);
            b.str(0x44, "job-state-reasons", job.reasons);
        }
        b.end();
        return b.data;
    }

    if (req.op == 0x0005) { // Create-Job
        std::lock_guard<std::mutex> lock(g_jobsMutex);
        int id = g_nextJob.fetch_add(1);
        JobInfo job;
        job.id = id;
        job.name = attrString(req, "job-name", "document");
        job.user = attrString(req, "requesting-user-name", "windows");
        job.state = 3;
        job.copies = std::clamp(attrInt(req, "copies", 1), 1, 99);
        job.reasons = "job-queued";
        job.created = std::time(nullptr);
        g_jobs[id] = job;
        IppBuilder b;
        b.header(0x0000, req.requestId);
        b.group(0x01);
        b.str(0x47, "attributes-charset", "utf-8");
        b.str(0x48, "attributes-natural-language", "en-us");
        addJobAttributes(b, job);
        return b.data;
    }

    if (req.op == 0x0006) { // Send-Document
        int id = requestJobId(req);
        if (id <= 0) return ippError(req.requestId, 0x0400);
        int copies = 1;
        {
            std::lock_guard<std::mutex> lock(g_jobsMutex);
            JobInfo* job = findJob(id);
            if (!job) return ippError(req.requestId, 0x0406);
            job->state = 4;
            job->reasons = "job-printing";
            copies = job->copies;
        }

        fs::create_directories(g_workDir);
        fs::path pwg = fs::path(g_workDir) / (L"job-" + std::to_wstring(id) + L".pwg");
        {
            std::ofstream out(pwg, std::ios::binary);
            out.write(reinterpret_cast<const char*>(body.data() + req.dataPos),
                static_cast<std::streamsize>(body.size() - req.dataPos));
        }
        WorkerResult wr = runWorker(pwg, copies);
        std::error_code ec;
        fs::remove(pwg, ec);
        std::lock_guard<std::mutex> lock(g_jobsMutex);
        JobInfo* job = findJob(id);
        if (job) {
            job->completed = std::time(nullptr);
            if (wr.ok) {
                job->state = 9;
                job->reasons = "job-completed-successfully";
                job->pages = wr.pages;
                job->sheets = wr.pages;
            } else {
                job->state = 8;
                job->reasons = "job-stopped";
            }
        }
        IppBuilder b;
        b.header(wr.ok ? 0x0000 : 0x0507, req.requestId);
        b.group(0x01);
        b.str(0x47, "attributes-charset", "utf-8");
        b.str(0x48, "attributes-natural-language", "en-us");
        if (job) addJobAttributes(b, *job);
        return b.data;
    }

    if (req.op == 0x0002) { // Print-Job
        std::string format = attrString(req, "document-format", "image/pwg-raster");
        if (format != "image/pwg-raster") return ippError(req.requestId, 0x0406);
        int copies = attrInt(req, "copies", 1);
        if (copies < 1) copies = 1;
        if (copies > 99) copies = 99;

        int id = 0;
        {
            std::lock_guard<std::mutex> lock(g_jobsMutex);
            id = g_nextJob.fetch_add(1);
            JobInfo job;
            job.id = id;
            job.name = attrString(req, "job-name", "document");
            job.user = attrString(req, "requesting-user-name", "windows");
            job.state = 4;
            job.copies = copies;
            job.reasons = "job-printing";
            job.created = std::time(nullptr);
            g_jobs[id] = job;
        }

        fs::create_directories(g_workDir);
        fs::path pwg = fs::path(g_workDir) / (L"job-" + std::to_wstring(id) + L".pwg");
        {
            std::ofstream out(pwg, std::ios::binary);
            out.write(reinterpret_cast<const char*>(body.data() + req.dataPos),
                static_cast<std::streamsize>(body.size() - req.dataPos));
        }
        WorkerResult wr = runWorker(pwg, copies);
        std::error_code ec;
        fs::remove(pwg, ec);
        JobInfo jobCopy;
        {
            std::lock_guard<std::mutex> lock(g_jobsMutex);
            JobInfo* job = findJob(id);
            if (job) {
                job->completed = std::time(nullptr);
                if (wr.ok) {
                    job->state = 9;
                    job->reasons = "job-completed-successfully";
                    job->pages = wr.pages;
                    job->sheets = wr.pages;
                } else {
                    job->state = 8;
                    job->reasons = "job-stopped";
                }
                jobCopy = *job;
            }
        }
        IppBuilder b;
        b.header(wr.ok ? 0x0000 : 0x0507, req.requestId);
        b.group(0x01);
        b.str(0x47, "attributes-charset", "utf-8");
        b.str(0x48, "attributes-natural-language", "en-us");
        addJobAttributes(b, jobCopy);
        return b.data;
    }

    return ippError(req.requestId, 0x0503);
}

// ---------------------------------------------------------------------------
// HTTP connection handler
// ---------------------------------------------------------------------------

static void handleClient(SOCKET client) {
    std::string path;
    std::vector<uint8_t> body;
    if (!readHttpRequest(client, path, body)) {
        closesocket(client);
        return;
    }
    std::vector<uint8_t> response = handleIpp(body, path);
    if (response.empty()) response = ippError(0, 0x0500);
    sendHttp(client, response);
    shutdown(client, SD_SEND);
    closesocket(client);
}

// ---------------------------------------------------------------------------
// Server
// ---------------------------------------------------------------------------

static bool startWinsock() {
    WSADATA wsa{};
    return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
}

static void runServer() {
    if (!startWinsock()) {
        std::fprintf(stderr, "WSAStartup failed\n");
        return;
    }
    SOCKET listenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenSocket == INVALID_SOCKET) {
        std::fprintf(stderr, "socket failed\n");
        WSACleanup();
        return;
    }
    BOOL yes = TRUE;
    setsockopt(listenSocket, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(g_port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(listenSocket, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        std::fprintf(stderr, "bind 127.0.0.1:%u failed: %d\n", g_port, WSAGetLastError());
        closesocket(listenSocket);
        WSACleanup();
        return;
    }
    if (listen(listenSocket, 16) == SOCKET_ERROR) {
        std::fprintf(stderr, "listen failed\n");
        closesocket(listenSocket);
        WSACleanup();
        return;
    }
    std::printf("CAPT IPP server listening on 127.0.0.1:%u\n", g_port);
    std::fflush(stdout);

    while (!g_stop.load()) {
        fd_set set;
        FD_ZERO(&set);
        FD_SET(listenSocket, &set);
        timeval tv{0, 500000};
        int sel = select(0, &set, nullptr, nullptr, &tv);
        if (sel <= 0) continue;
        SOCKET client = accept(listenSocket, nullptr, nullptr);
        if (client == INVALID_SOCKET) continue;
        std::thread(handleClient, client).detach();
    }

    closesocket(listenSocket);
    WSACleanup();
    std::printf("CAPT IPP server stopped\n");
}

// ---------------------------------------------------------------------------
// Windows service wrapper
// ---------------------------------------------------------------------------

static SERVICE_STATUS_HANDLE g_statusHandle = nullptr;
static SERVICE_STATUS g_status{};
static HANDLE g_stopEvent = nullptr;

static void reportStatus(DWORD state, DWORD win32ExitCode = NO_ERROR, DWORD waitHint = 0) {
    if (!g_statusHandle) return;
    g_status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_status.dwCurrentState = state;
    g_status.dwWin32ExitCode = win32ExitCode;
    g_status.dwWaitHint = waitHint;
    g_status.dwControlsAccepted = (state == SERVICE_START_PENDING) ? 0 : SERVICE_ACCEPT_STOP;
    SetServiceStatus(g_statusHandle, &g_status);
}

static DWORD WINAPI serviceCtrlHandler(DWORD control, DWORD, void*, void*) {
    if (control == SERVICE_CONTROL_STOP) {
        reportStatus(SERVICE_STOP_PENDING, NO_ERROR, 5000);
        g_stop.store(true);
        if (g_stopEvent) SetEvent(g_stopEvent);
    }
    return NO_ERROR;
}

static void WINAPI serviceMain(DWORD, wchar_t**) {
    g_statusHandle = RegisterServiceCtrlHandlerExW(L"CanonCAPTIPP", serviceCtrlHandler, nullptr);
    if (!g_statusHandle) return;
    reportStatus(SERVICE_START_PENDING, NO_ERROR, 5000);
    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    reportStatus(SERVICE_RUNNING);
    runServer();
    if (g_stopEvent) CloseHandle(g_stopEvent);
    reportStatus(SERVICE_STOPPED);
}

// ---------------------------------------------------------------------------
// Entry point
// ---------------------------------------------------------------------------

static std::wstring moduleDir() {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return fs::path(path).parent_path().wstring();
}

// Resources embedded into the exe: 101 = worker, 102 = install script,
// 103 = uninstall script. Extracted under a content-hashed name.
static std::wstring extractEmbedded(int id, const fs::path& dir,
    const std::wstring& prefix, const std::wstring& extension) {
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10)); // RT_RCDATA
    if (!res) return {};
    DWORD size = SizeofResource(nullptr, res);
    HGLOBAL handle = LoadResource(nullptr, res);
    if (!handle || size == 0) return {};
    const void* data = LockResource(handle);
    if (!data) return {};

    uint32_t hash = 2166136261u;
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (DWORD i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 16777619u;
    }
    wchar_t name[128]{};
    swprintf_s(name, L"%s_%08x.%s", prefix.c_str(), hash, extension.c_str());
    fs::path target = dir / name;
    std::error_code ec;
    if (fs::exists(target, ec) && fs::file_size(target, ec) == size) {
        return target.wstring();
    }

    fs::create_directories(dir, ec);
    fs::path temp = target;
    temp += L".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) return {};
        out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        if (!out) return {};
    }
    fs::rename(temp, target, ec);
    if (ec) {
        fs::remove(temp, ec);
        return {};
    }
    return target.wstring();
}

static std::wstring ensureEmbeddedWorker(const fs::path& dir) {
    return extractEmbedded(101, dir, L"capt_pwg_worker", L"exe");
}

static bool isElevated() {
    BOOL admin = FALSE;
    PSID group = nullptr;
    SID_IDENTIFIER_AUTHORITY authority = SECURITY_NT_AUTHORITY;
    if (AllocateAndInitializeSid(&authority, 2,
            SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
            0, 0, 0, 0, 0, 0, &group)) {
        CheckTokenMembership(nullptr, group, &admin);
        FreeSid(group);
    }
    return admin != FALSE;
}

static DWORD runAndWait(const std::wstring& command, DWORD* exitCode) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buf(command.begin(), command.end());
    buf.push_back(L'\0');
    if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, 0,
            nullptr, nullptr, &si, &pi)) {
        return GetLastError();
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (exitCode) *exitCode = code;
    return 0;
}

static DWORD relaunchElevated(const std::wstring& exe, const std::wstring& args, DWORD* exitCode) {
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) return GetLastError();
    if (sei.hProcess) {
        WaitForSingleObject(sei.hProcess, INFINITE);
        DWORD code = 1;
        GetExitCodeProcess(sei.hProcess, &code);
        CloseHandle(sei.hProcess);
        if (exitCode) *exitCode = code;
    }
    return 0;
}

static int runInstaller(bool uninstall) {
    wchar_t self[MAX_PATH]{};
    GetModuleFileNameW(nullptr, self, MAX_PATH);

    if (!isElevated()) {
        std::wstring args = uninstall ? L"--uninstall-elevated" : L"--install-elevated";
        DWORD code = 1;
        DWORD err = relaunchElevated(self, args, &code);
        if (err) {
            std::fprintf(stderr, "Elevation failed (%lu). Run this exe as administrator.\n", err);
            return 1;
        }
        return static_cast<int>(code);
    }

    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    fs::path dir = fs::path(temp) / L"CanonCAPTIPP";
    std::wstring script = uninstall
        ? extractEmbedded(103, dir, L"uninstall-ipp-server", L"ps1")
        : extractEmbedded(102, dir, L"install-ipp-server", L"ps1");
    if (script.empty()) {
        std::fprintf(stderr, "Embedded install script not found.\n");
        return 1;
    }

    std::wstring command = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + script + L"\"";
    if (!uninstall) {
        command += L" -ServerPath \"" + std::wstring(self) + L"\"";
    }
    DWORD code = 1;
    DWORD err = runAndWait(command, &code);
    if (err) {
        std::fprintf(stderr, "Failed to start PowerShell (%lu).\n", err);
        return 1;
    }
    return static_cast<int>(code);
}

int wmain(int argc, wchar_t** argv) {
    bool service = false;
    bool install = false;
    bool uninstall = false;
    std::string workerOverride;
    std::string workOverride;
    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--service") service = true;
        else if (a == L"--console") service = false;
        else if (a == L"--install" || a == L"--install-elevated") install = true;
        else if (a == L"--uninstall" || a == L"--uninstall-elevated") uninstall = true;
        else if (a == L"--port" && i + 1 < argc) g_port = static_cast<uint16_t>(_wtoi(argv[++i]));
        else if (a == L"--worker" && i + 1 < argc) workerOverride = narrow(argv[++i]);
        else if (a == L"--workdir" && i + 1 < argc) workOverride = narrow(argv[++i]);
        else if (a == L"--printer-name" && i + 1 < argc) g_printerName = narrow(argv[++i]);
    }

    if (install) return runInstaller(false);
    if (uninstall) return runInstaller(true);

    std::wstring dir = moduleDir();
    if (!workOverride.empty()) {
        g_workDir = widen(workOverride);
    } else {
        wchar_t temp[MAX_PATH]{};
        GetTempPathW(MAX_PATH, temp);
        g_workDir = (fs::path(temp) / L"CanonCAPTIPP").wstring();
    }
    std::error_code ec;
    fs::create_directories(g_workDir, ec);

    if (!workerOverride.empty()) {
        g_workerPath = widen(workerOverride);
    } else {
        std::wstring embedded = ensureEmbeddedWorker(fs::path(g_workDir));
        if (!embedded.empty()) {
            g_workerPath = embedded;
        } else {
            fs::path p = fs::path(dir) / L"capt_pwg_worker.exe";
            if (!fs::exists(p)) p = fs::path(dir) / L"capt_usb_worker.exe";
            g_workerPath = p.wstring();
        }
    }

    // Stable printer UUID from the machine/port.
    char uuid[64]{};
    std::snprintf(uuid, sizeof(uuid), "00000000-0000-4000-8000-%012llx",
        static_cast<unsigned long long>(std::hash<std::string>{}("CanonLBP8101120" + std::to_string(g_port))) & 0xFFFFFFFFFFFFull);
    g_uuid = uuid;

    if (service) {
        SERVICE_TABLE_ENTRYW table[] = {
            { const_cast<LPWSTR>(L"CanonCAPTIPP"), serviceMain },
            { nullptr, nullptr }
        };
        if (!StartServiceCtrlDispatcherW(table)) {
            std::fprintf(stderr, "StartServiceCtrlDispatcher failed: %lu\n", GetLastError());
            return 1;
        }
        return 0;
    }

    std::printf("CAPT IPP server\n");
    std::printf("  port:   %u\n", g_port);
    std::printf("  name:   %s\n", g_printerName.c_str());
    std::printf("  worker: %s\n", narrow(g_workerPath).c_str());
    std::printf("  work:   %s\n", narrow(g_workDir).c_str());
    std::fflush(stdout);

    runServer();
    return 0;
}
