#pragma once
#include "pairing_protocol.h"
#include <sddl.h>

namespace unity::devlink {

inline constexpr wchar_t pipeName[] = LR"(\\.\pipe\UnityCore.ServerDev.17778.v1)";
class Handle {
public:
    explicit Handle(HANDLE handle = INVALID_HANDLE_VALUE) : handle_(handle) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    HANDLE get() const { return handle_; }
    explicit operator bool() const { return handle_ != INVALID_HANDLE_VALUE; }
    void reset(HANDLE handle = INVALID_HANDLE_VALUE) {
        if (*this) CloseHandle(handle_);
        handle_ = handle;
    }
private:
    HANDLE handle_;
};

// Use only the service account's SID, with no access for remote pipe clients.
class PipeAccess {
public:
    PipeAccess() {
        HANDLE token;
        require(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token), "cannot open development server token");
        const Handle owner(token);
        DWORD size = 0;
        GetTokenInformation(owner.get(), TokenUser, nullptr, 0, &size);
        std::vector<std::uint8_t> info(size);
        require(GetTokenInformation(owner.get(), TokenUser, info.data(), size, &size), "cannot read development server SID");
        const auto* user = reinterpret_cast<const TOKEN_USER*>(info.data());
        wchar_t* sid = nullptr;
        require(ConvertSidToStringSidW(user->User.Sid, &sid), "cannot encode development server SID");
        const std::wstring rule = std::wstring(L"D:P(A;;GA;;;") + sid + L")";
        LocalFree(sid);
        require(ConvertStringSecurityDescriptorToSecurityDescriptorW(rule.c_str(), SDDL_REVISION_1,
            &descriptor_, nullptr), "cannot protect the development pipe");
    }
    ~PipeAccess() { LocalFree(descriptor_); }
    PipeAccess(const PipeAccess&) = delete;
    PipeAccess& operator=(const PipeAccess&) = delete;
    HANDLE create(bool first) {
        SECURITY_ATTRIBUTES access{sizeof(access), descriptor_, FALSE};
        return CreateNamedPipeW(pipeName, PIPE_ACCESS_DUPLEX | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0),
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS,
            PIPE_UNLIMITED_INSTANCES, pipeBuffer, pipeBuffer, 0, &access);
    }
private:
    PSECURITY_DESCRIPTOR descriptor_{};
};

inline bool writeMessage(HANDLE pipe, Bytes message) {
    DWORD written = 0;
    return WriteFile(pipe, message.data(), static_cast<DWORD>(message.size()), &written, nullptr) &&
        written == message.size();
}

inline ReadStatus readMessage(HANDLE pipe, std::span<std::uint8_t> bytes, DWORD& size) {
    if (ReadFile(pipe, bytes.data(), static_cast<DWORD>(bytes.size()), &size, nullptr))
        return ReadStatus::Ready;
    return GetLastError() == ERROR_NO_DATA ? ReadStatus::Pending : ReadStatus::Failed;
}

// The client polls only for a bounded amount of time. EOF and all malformed
// messages invalidate the entire snapshot in the simulated consumer.
inline DWORD readReply(HANDLE pipe, std::span<std::uint8_t> bytes) {
    const auto deadline = GetTickCount64() + loginTimeout;
    for (;;) {
        DWORD size = 0;
        const auto status = readMessage(pipe, bytes, size);
        if (status == ReadStatus::Ready) return size;
        require(status == ReadStatus::Pending && GetTickCount64() < deadline, "development pipe reply lost");
        Sleep(10);
    }
}
}
