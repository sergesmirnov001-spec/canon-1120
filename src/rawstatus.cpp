#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <usbprint.h>
#include <cstdio>
#include <cstdint>

static void printHex(const unsigned char* data, DWORD size) {
    for (DWORD i = 0; i < size; ++i) {
        std::printf("%02X ", data[i]);
    }
    std::printf("\n");
}

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::printf("Usage: %s devicepath\n", argv[0]);
        return 1;
    }
    HANDLE h = CreateFileA(argv[1], GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        std::printf("open failed: %lu\n", GetLastError());
        return 1;
    }
    std::puts("opened");

    unsigned char protocol = 0;
    DWORD returned = 0;
    BOOL ok = DeviceIoControl(h, IOCTL_USBPRINT_GET_PROTOCOL, nullptr, 0, &protocol, sizeof(protocol), &returned, nullptr);
    std::printf("GET_PROTOCOL ok=%d err=%lu returned=%lu protocol=%u\n", ok, GetLastError(), returned, protocol);
    unsigned char setProtocol = 2;
    ok = DeviceIoControl(h, IOCTL_USBPRINT_SET_PROTOCOL, &setProtocol, sizeof(setProtocol), nullptr, 0, &returned, nullptr);
    std::printf("SET_PROTOCOL(2) ok=%d err=%lu returned=%lu\n", ok, GetLastError(), returned);
    ok = DeviceIoControl(h, IOCTL_USBPRINT_GET_PROTOCOL, nullptr, 0, &protocol, sizeof(protocol), &returned, nullptr);
    std::printf("GET_PROTOCOL2 ok=%d err=%lu returned=%lu protocol=%u\n", ok, GetLastError(), returned, protocol);

    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    OVERLAPPED ov{};
    ov.hEvent = event;

    const unsigned char cmd[] = {0xA0, 0xA0, 0x04, 0x00};
    DWORD written = 0;
    ResetEvent(event);
    ok = WriteFile(h, cmd, sizeof(cmd), &written, &ov);
    DWORD err = GetLastError();
    if (!ok && err == ERROR_IO_PENDING) {
        WaitForSingleObject(event, 2000);
        ok = GetOverlappedResult(h, &ov, &written, FALSE);
        err = GetLastError();
    }
    std::printf("write ok=%d err=%lu written=%lu\n", ok, err, written);

    for (int i = 0; i < 6; ++i) {
        unsigned char buffer[256]{};
        DWORD read = 0;
        ResetEvent(event);
        ov = {};
        ov.hEvent = event;
        ok = ReadFile(h, buffer, sizeof(buffer), &read, &ov);
        err = GetLastError();
        if (!ok && err == ERROR_IO_PENDING) {
            DWORD wait = WaitForSingleObject(event, 2000);
            if (wait == WAIT_OBJECT_0) {
                ok = GetOverlappedResult(h, &ov, &read, FALSE);
                err = GetLastError();
            } else {
                std::printf("read %d wait=%lu timeout\n", i, wait);
                CancelIoEx(h, &ov);
                continue;
            }
        }
        std::printf("read %d ok=%d err=%lu bytes=%lu : ", i, ok, err, read);
        if (read) printHex(buffer, read);
        else std::printf("\n");
        Sleep(100);
    }

    CloseHandle(event);
    CloseHandle(h);
    return 0;
}
