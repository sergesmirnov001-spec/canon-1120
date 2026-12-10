#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cwchar>

static void appendLog(const wchar_t* path, const wchar_t* text) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"a, ccs=UTF-8") == 0 && f != nullptr) {
        std::fwprintf(f, L"%ls", text);
        std::fclose(f);
    }
}

int wmain(int argc, wchar_t** argv) {
    const wchar_t* logPath = L"C:\\ProgramData\\CanonCAPTDriver\\acceptance\\worker-invocation.log";
    wchar_t buffer[8192];
    std::swprintf(buffer, 8192, L"=== invocation ===\n");
    appendLog(logPath, buffer);
    std::swprintf(buffer, 8192, L"commandLine=%ls\n", GetCommandLineW());
    appendLog(logPath, buffer);
    for (int i = 0; i < argc; ++i) {
        std::swprintf(buffer, 8192, L"argv[%d]=%ls\n", i, argv[i]);
        appendLog(logPath, buffer);
    }
    wchar_t cwd[MAX_PATH]{};
    GetCurrentDirectoryW(MAX_PATH, cwd);
    std::swprintf(buffer, 8192, L"cwd=%ls\n", cwd);
    appendLog(logPath, buffer);
    std::swprintf(buffer, 8192, L"stdinType=%lu stdoutType=%lu stderrType=%lu\n",
        GetFileType(GetStdHandle(STD_INPUT_HANDLE)),
        GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)),
        GetFileType(GetStdHandle(STD_ERROR_HANDLE)));
    appendLog(logPath, buffer);
    if (argc >= 3) {
        Sleep(10000);
        WIN32_FILE_ATTRIBUTE_DATA attributes{};
        if (GetFileAttributesExW(argv[2], GetFileExInfoStandard, &attributes)) {
            ULARGE_INTEGER size{};
            size.LowPart = attributes.nFileSizeLow;
            size.HighPart = attributes.nFileSizeHigh;
            std::swprintf(buffer, 8192, L"after wait size=%llu\n", size.QuadPart);
            appendLog(logPath, buffer);
        }
        const wchar_t* capture = L"C:\\ProgramData\\CanonCAPTDriver\\acceptance\\captured-job.pwg";
        if (CopyFileW(argv[2], capture, FALSE)) {
            std::swprintf(buffer, 8192, L"copied %ls -> %ls\n", argv[2], capture);
        } else {
            std::swprintf(buffer, 8192, L"copy failed %lu: %ls\n", GetLastError(), argv[2]);
        }
        appendLog(logPath, buffer);
    }
    std::fwprintf(stderr, L"WORKER_LOGGER argc=%d\n", argc);
    return 0;
}
