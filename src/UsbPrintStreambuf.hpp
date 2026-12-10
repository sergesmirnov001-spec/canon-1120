#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <usbprint.h>
#include <streambuf>
#include <vector>
#include <cstddef>
#include <cstdint>
#include <cstdio>

class UsbPrintStreambuf : public std::streambuf {
private:
    HANDLE handle = INVALID_HANDLE_VALUE;
    HANDLE ioEvent = nullptr;
    std::vector<char_type> writeBuffer;
    std::vector<char_type> packet;
    std::size_t packetPos = 0;
    char_type currentRead = 0;

    bool readBytes(char_type* destination, DWORD wanted, DWORD& received, DWORD timeoutMs = 10000) {
        OVERLAPPED overlapped{};
        overlapped.hEvent = this->ioEvent;
        ResetEvent(this->ioEvent);
        received = 0;
        BOOL ok = ReadFile(this->handle, destination, wanted, &received, &overlapped);
        if (!ok) {
            if (GetLastError() != ERROR_IO_PENDING) {
                return false;
            }
            if (WaitForSingleObject(this->ioEvent, timeoutMs) != WAIT_OBJECT_0) {
                CancelIoEx(this->handle, &overlapped);
                return false;
            }
            if (!GetOverlappedResult(this->handle, &overlapped, &received, FALSE)) {
                return false;
            }
        }
        return true;
    }

    bool readExact(char_type* destination, std::size_t wanted, DWORD timeoutMs = 10000) {
        std::size_t total = 0;
        while (total < wanted) {
            DWORD received = 0;
            DWORD chunk = static_cast<DWORD>(wanted - total);
            if (!this->readBytes(destination + total, chunk, received, timeoutMs) || received == 0) {
                return false;
            }
            total += received;
        }
        return true;
    }

    void drainPending() {
        for (;;) {
            char_type prefix[6];
            DWORD received = 0;
            if (!this->readBytes(prefix, 6, received, 200) || received != 6) {
                return;
            }
            std::uint16_t total =
                static_cast<std::uint8_t>(prefix[2]) |
                (static_cast<std::uint16_t>(static_cast<std::uint8_t>(prefix[3])) << 8);
            if (total < 6 || total > 65535) {
                return;
            }
            if (total > 6) {
                std::vector<char_type> remainder(total - 6);
                if (!this->readExact(remainder.data(), remainder.size(), 200)) {
                    return;
                }
            }
        }
    }

    bool fillPacket() {
        this->packet.resize(6);
        if (!this->readExact(this->packet.data(), 6)) {
            return false;
        }
        std::uint16_t total =
            static_cast<std::uint8_t>(this->packet[2]) |
            (static_cast<std::uint16_t>(static_cast<std::uint8_t>(this->packet[3])) << 8);
        if (total < 6) {
            return false;
        }
        if (total > 6) {
            this->packet.resize(total);
            if (!this->readExact(this->packet.data() + 6, total - 6)) {
                return false;
            }
        }
        this->packetPos = 0;
        return true;
    }

    bool writeBytes(const char_type* source, DWORD count, DWORD& sent) {
        OVERLAPPED overlapped{};
        overlapped.hEvent = this->ioEvent;
        ResetEvent(this->ioEvent);
        sent = 0;
        BOOL ok = WriteFile(this->handle, source, count, &sent, &overlapped);
        if (!ok) {
            if (GetLastError() != ERROR_IO_PENDING) {
                return false;
            }
            if (WaitForSingleObject(this->ioEvent, 10000) != WAIT_OBJECT_0) {
                CancelIoEx(this->handle, &overlapped);
                return false;
            }
            if (!GetOverlappedResult(this->handle, &overlapped, &sent, FALSE)) {
                return false;
            }
        }
        return true;
    }

    int_type overflow(int_type c = traits_type::eof()) override {
        if (!traits_type::eq_int_type(c, traits_type::eof())) {
            *this->pptr() = traits_type::to_char_type(c);
            this->pbump(1);
        }
        return this->sync() == 0 ? traits_type::not_eof(c) : traits_type::eof();
    }

    int_type underflow() override {
        if (this->packetPos >= this->packet.size() && !this->fillPacket()) {
            return traits_type::eof();
        }
        this->currentRead = this->packet[this->packetPos++];
        this->setg(&this->currentRead, &this->currentRead, &this->currentRead + 1);
        return traits_type::to_int_type(this->currentRead);
    }

    std::streamsize xsgetn(char_type* s, std::streamsize n) override {
        if (n <= 0) {
            return 0;
        }
        std::streamsize total = 0;
        while (total < n) {
            if (this->packetPos >= this->packet.size() && !this->fillPacket()) {
                break;
            }
            std::size_t available = this->packet.size() - this->packetPos;
            std::size_t wanted = static_cast<std::size_t>(n - total);
            std::size_t chunk = available < wanted ? available : wanted;
            for (std::size_t i = 0; i < chunk; ++i) {
                s[total + i] = this->packet[this->packetPos + i];
            }
            this->packetPos += chunk;
            total += static_cast<std::streamsize>(chunk);
        }
        return total;
    }

    int sync() override {
        std::ptrdiff_t count = this->pptr() - this->pbase();
        if (count != 0) {
            DWORD sent = 0;
            if (!this->writeBytes(this->pbase(), static_cast<DWORD>(count), sent) ||
                sent != static_cast<DWORD>(count)) {
                return -1;
            }
            this->pbump(-static_cast<int>(sent));
            Sleep(10);
        }
        return 0;
    }

    bool finishOpen() {
        if (this->handle == INVALID_HANDLE_VALUE) {
            return false;
        }
        this->ioEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (this->ioEvent == nullptr) {
            CloseHandle(this->handle);
            this->handle = INVALID_HANDLE_VALUE;
            return false;
        }
        unsigned char protocol = 0;
        DWORD returned = 0;
        DeviceIoControl(this->handle, IOCTL_USBPRINT_GET_PROTOCOL,
            nullptr, 0, &protocol, sizeof(protocol), &returned, nullptr);
        if (protocol != 2) {
            unsigned char setProtocol = 2;
            DeviceIoControl(this->handle, IOCTL_USBPRINT_SET_PROTOCOL,
                &setProtocol, sizeof(setProtocol), nullptr, 0, &returned, nullptr);
        }
        this->drainPending();
        return true;
    }

public:
    explicit UsbPrintStreambuf(std::size_t writeBufferSize = 4096) : writeBuffer(writeBufferSize) {
        char_type* start = this->writeBuffer.data();
        char_type* end = start + this->writeBuffer.size() - 1;
        this->setp(start, end);
    }

    ~UsbPrintStreambuf() override {
        this->Close();
    }

    bool Open(const char* path) {
        this->handle = CreateFileA(
            path,
            GENERIC_READ | GENERIC_WRITE,
            0,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED,
            nullptr
        );
        return this->finishOpen();
    }

    bool Open(const wchar_t* path) {
        this->handle = CreateFileW(
            path,
            GENERIC_READ | GENERIC_WRITE,
            0,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED,
            nullptr
        );
        return this->finishOpen();
    }

    void Close() {
        if (this->handle != INVALID_HANDLE_VALUE) {
            CloseHandle(this->handle);
            this->handle = INVALID_HANDLE_VALUE;
        }
        if (this->ioEvent != nullptr) {
            CloseHandle(this->ioEvent);
            this->ioEvent = nullptr;
        }
    }
};
