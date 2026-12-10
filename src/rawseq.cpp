#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <usbprint.h>
#include <cstdio>
#include <cstdint>

static HANDLE gHandle = INVALID_HANDLE_VALUE;
static HANDLE gEvent = nullptr;

static bool readExact(unsigned char* dst, DWORD want, DWORD timeoutMs) {
    DWORD total = 0;
    while (total < want) {
        OVERLAPPED ov{};
        ov.hEvent = gEvent;
        ResetEvent(gEvent);
        DWORD got = 0;
        BOOL ok = ReadFile(gHandle, dst + total, want - total, &got, &ov);
        if (!ok) {
            if (GetLastError() != ERROR_IO_PENDING) {
                std::printf("read error %lu\n", GetLastError());
                return false;
            }
            if (WaitForSingleObject(gEvent, timeoutMs) != WAIT_OBJECT_0) {
                CancelIoEx(gHandle, &ov);
                std::printf("read timeout\n");
                return false;
            }
            if (!GetOverlappedResult(gHandle, &ov, &got, FALSE)) {
                std::printf("overlapped error %lu\n", GetLastError());
                return false;
            }
        }
        if (got == 0) {
            return false;
        }
        total += got;
    }
    return true;
}

static bool writeAll(const unsigned char* src, DWORD count) {
    OVERLAPPED ov{};
    ov.hEvent = gEvent;
    ResetEvent(gEvent);
    DWORD sent = 0;
    BOOL ok = WriteFile(gHandle, src, count, &sent, &ov);
    if (!ok) {
        if (GetLastError() != ERROR_IO_PENDING) {
            std::printf("write error %lu\n", GetLastError());
            return false;
        }
        if (WaitForSingleObject(gEvent, 5000) != WAIT_OBJECT_0) {
            CancelIoEx(gHandle, &ov);
            std::printf("write timeout\n");
            return false;
        }
        if (!GetOverlappedResult(gHandle, &ov, &sent, FALSE)) {
            std::printf("write overlapped error %lu\n", GetLastError());
            return false;
        }
    }
    return sent == count;
}

static void printPacket(const unsigned char* p, DWORD n) {
    std::printf("  packet len=%lu :", n);
    for (DWORD i = 0; i < n; ++i) {
        std::printf(" %02X", p[i]);
    }
    std::printf("\n");
}

static bool readPacket(int timeoutMs) {
    unsigned char prefix[6];
    if (!readExact(prefix, 6, timeoutMs)) {
        return false;
    }
    std::uint16_t total = prefix[2] | (static_cast<std::uint16_t>(prefix[3]) << 8);
    if (total < 6 || total > 4096) {
        std::printf("  bad total=%u prefix:", total);
        for (int i = 0; i < 6; ++i) std::printf(" %02X", prefix[i]);
        std::printf("\n");
        return false;
    }
    unsigned char packet[4096];
    for (int i = 0; i < 6; ++i) packet[i] = prefix[i];
    if (total > 6 && !readExact(packet + 6, total - 6, timeoutMs)) {
        return false;
    }
    printPacket(packet, total);
    return true;
}

static void sendCmd(const unsigned char* cmd, DWORD len, const char* name) {
    std::printf("CMD %s:", name);
    for (DWORD i = 0; i < len; ++i) std::printf(" %02X", cmd[i]);
    std::printf("\n");
    if (!writeAll(cmd, len)) {
        std::printf("  write failed\n");
        return;
    }
    for (int i = 0; i < 3; ++i) {
        if (!readPacket(2000)) {
            std::printf("  no packet\n");
            break;
        }
    }
}

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::printf("Usage: %s devicepath\n", argv[0]);
        return 1;
    }
    gEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    gHandle = CreateFileA(argv[1], GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (gHandle == INVALID_HANDLE_VALUE) {
        std::printf("open failed %lu\n", GetLastError());
        return 1;
    }
    unsigned char protocol = 0;
    DWORD returned = 0;
    DeviceIoControl(gHandle, IOCTL_USBPRINT_GET_PROTOCOL, nullptr, 0, &protocol, sizeof(protocol), &returned, nullptr);
    std::printf("protocol=%u\n", protocol);
    if (protocol != 2) {
        unsigned char set = 2;
        DeviceIoControl(gHandle, IOCTL_USBPRINT_SET_PROTOCOL, &set, sizeof(set), nullptr, 0, &returned, nullptr);
    }

    const unsigned char a0a0[] = {0xA0, 0xA0, 0x04, 0x00};
    const unsigned char a1a1[] = {0xA1, 0xA1, 0x04, 0x00};
    const unsigned char a2a0[] = {0xA0, 0xA2, 0x04, 0x00};
    const unsigned char a2e0[] = {0xA0, 0xE0, 0x04, 0x00};
    const unsigned char a1a0[] = {0xA1, 0xA0, 0x04, 0x00};

    sendCmd(a0a0, sizeof(a0a0), "A0A0");
    sendCmd(a1a1, sizeof(a1a1), "A1A1");
    sendCmd(a2a0, sizeof(a2a0), "A0A2");
    sendCmd(a2e0, sizeof(a2e0), "A0E0");
    sendCmd(a1a0, sizeof(a1a0), "A1A0");

    CloseHandle(gHandle);
    CloseHandle(gEvent);
    return 0;
}
