#include "ipc.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace unity {
namespace {
using Session = std::array<unsigned char, 16>;
constexpr size_t header_size = 32;

bool transfer(HANDLE pipe, HANDLE stop, void* bytes, DWORD length, bool write, ULONGLONG deadline) {
    auto* cursor = static_cast<unsigned char*>(bytes);
    while (length) {
        if (WaitForSingleObject(stop, 0) != WAIT_TIMEOUT || GetTickCount64() >= deadline) return false;
        OVERLAPPED operation{};
        operation.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!operation.hEvent) return false;
        DWORD done{};
        bool result = write ? WriteFile(pipe, cursor, length, &done, &operation)
                            : ReadFile(pipe, cursor, length, &done, &operation);
        if (!result && GetLastError() == ERROR_IO_PENDING) {
            HANDLE signals[] = {stop, operation.hEvent};
            const auto now = GetTickCount64();
            if (now < deadline && WaitForMultipleObjects(2, signals, FALSE, static_cast<DWORD>(deadline - now)) == WAIT_OBJECT_0 + 1)
                result = GetOverlappedResult(pipe, &operation, &done, FALSE) != FALSE;
            else {
                CancelIoEx(pipe, &operation);
                GetOverlappedResult(pipe, &operation, &done, TRUE);
            }
        }
        CloseHandle(operation.hEvent);
        if (!result || done == 0) return false;
        cursor += done;
        length -= done;
    }
    return true;
}

bool send(HANDLE pipe, HANDLE stop, unsigned char type, uint64_t sequence,
          const Session& session, std::string_view payload = {}) {
    std::array<unsigned char, header_size + 64> frame{};
    std::memcpy(frame.data(), "UNCP", 4);
    frame[4] = 1;
    frame[5] = type;
    frame[6] = static_cast<unsigned char>(payload.size());
    std::memcpy(frame.data() + 8, &sequence, 8);
    std::copy(session.begin(), session.end(), frame.begin() + 16);
    if (!payload.empty()) std::memcpy(frame.data() + header_size, payload.data(), payload.size());
    return transfer(pipe, stop, frame.data(), static_cast<DWORD>(header_size + payload.size()), true, GetTickCount64() + 3000);
}

bool receive(HANDLE pipe, HANDLE stop, unsigned char type, uint64_t sequence, Session& session) {
    std::array<unsigned char, header_size> frame{};
    const auto deadline = GetTickCount64() + 3000;
    if (!transfer(pipe, stop, frame.data(), static_cast<DWORD>(frame.size()), false, deadline)) return false;
    uint64_t actual{};
    std::memcpy(&actual, frame.data() + 8, 8);
    if (std::memcmp(frame.data(), "UNCP", 4) != 0 || frame[4] != 1 ||
        frame[5] != type || frame[7] != 0 || frame[6] > 64 || actual != sequence) return false;
    Session reply{};
    std::copy_n(frame.begin() + 16, reply.size(), reply.begin());
    if (type != 2) return frame[6] == 0 && session == reply;
    std::array<char, 64> payload{};
    if (reply == Session{} || frame[6] == 0 || !transfer(pipe, stop, payload.data(), frame[6], false, deadline)) return false;
    if (!std::all_of(payload.begin(), payload.begin() + frame[6], [](char c) {
        return (c >= '0' && c <= '9') || c == '.' || c == '-' ||
            (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    })) return false;
    session = reply;
    return true;
}

void run_pipe(HANDLE stop, const std::wstring& name) {
    const auto address = L"\\\\.\\pipe\\" + name;
    do {
        const HANDLE pipe = CreateFileW(address.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe == INVALID_HANDLE_VALUE) continue;
        Session session{};
        if (send(pipe, stop, 1, 1, session, UNITYCORE_VERSION) && receive(pipe, stop, 2, 1, session)) {
            for (uint64_t sequence = 2; WaitForSingleObject(stop, 1000) == WAIT_TIMEOUT; ++sequence) {
                if (!send(pipe, stop, 3, sequence, session) || !receive(pipe, stop, 4, sequence, session)) break;
            }
        }
        CloseHandle(pipe);
    } while (WaitForSingleObject(stop, 1000) == WAIT_TIMEOUT);
}
}

#ifdef UNITYCORE_TEST_HOST
void run_fixture_pipe(HANDLE stop) {
    std::wstring name(64, L'\0');
    const DWORD length = GetEnvironmentVariableW(L"UNITYCORE_FIXTURE_PIPE", name.data(), static_cast<DWORD>(name.size()));
    if (length != 42) { WaitForSingleObject(stop, INFINITE); return; }
    name.resize(length);
    if (!name.starts_with(L"UnityCore.") || !std::all_of(name.begin() + 10, name.end(),
        [](wchar_t c) { return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f'); })) {
        WaitForSingleObject(stop, INFINITE);
        return;
    }
    run_pipe(stop, name);
}
#else
void run_production_pipe(HANDLE stop) {
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user)) {
        WaitForSingleObject(stop, INFINITE);
        return;
    }
    ULARGE_INTEGER timestamp{};
    timestamp.LowPart = creation.dwLowDateTime;
    timestamp.HighPart = creation.dwHighDateTime;
    const auto name = L"UnityCore.Game." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(timestamp.QuadPart);
    run_pipe(stop, name);
}
#endif
}
