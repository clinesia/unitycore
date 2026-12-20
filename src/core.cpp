#include <windows.h>
#include "events.h"
#include "assets.h"
#ifndef UNITYCORE_TEST_HOST
#include "native_assets.h"
#include "gta_native_profile.h"
#include <nlohmann/json.hpp>
#endif
#include <bcrypt.h>
#include <array>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string_view>

namespace {
enum class Status : int { idle, checking, unsupported, ready, failed, stopped };
std::atomic<Status> status{Status::idle};
SRWLOCK lifecycle = SRWLOCK_INIT;
HANDLE stop_event{};
HANDLE worker{};

std::filesystem::path host_path() {
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) throw std::runtime_error("host path unavailable");
    path.resize(length);
    return path;
}

bool ensure_log_directory(const std::filesystem::path& path) {
    std::error_code error;
    std::filesystem::create_directory(path, error);
    const auto attributes = GetFileAttributesW(path.c_str());
    return !error && attributes != INVALID_FILE_ATTRIBUTES &&
        (attributes & FILE_ATTRIBUTE_DIRECTORY) && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
}

void write_log(std::string_view event, std::string_view asset_id = {}, std::string_view reason = {}) noexcept {
    try {
        const auto root = host_path().parent_path() / L"UnityAssets";
        const auto directory = root / L"logs";
        if (!ensure_log_directory(root) || !ensure_log_directory(directory))
            throw std::runtime_error("log directory unavailable");
        const auto path = directory / L"unitycore.log";
        const auto attributes = GetFileAttributesW(path.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES &&
            (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            throw std::runtime_error("invalid log file");
        std::error_code error;
        const auto size = std::filesystem::file_size(path, error);
        std::ofstream out(path, !error && size > 262144 ? std::ios::trunc : std::ios::app);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        FILETIME timestamp{};
        GetSystemTimeAsFileTime(&timestamp);
        ULARGE_INTEGER ticks{};
        ticks.LowPart = timestamp.dwLowDateTime;
        ticks.HighPart = timestamp.dwHighDateTime;
        out << "{\"timeFileTime\":" << ticks.QuadPart << ",\"event\":\"" << event
            << "\",\"version\":\"" UNITYCORE_VERSION "\"";
#ifndef UNITYCORE_TEST_HOST
        if (!asset_id.empty()) out << ",\"asset_id\":" << nlohmann::json(asset_id).dump(-1, ' ', false,
            nlohmann::json::error_handler_t::replace);
        if (!reason.empty()) out << ",\"reason\":" << nlohmann::json(reason).dump();
#else
        (void)asset_id;
        (void)reason;
#endif
        out << "}\n";
        out.close();
    } catch (...) {
        OutputDebugStringW(L"UnityCore: diagnostic log unavailable");
    }
}
void log_event(std::string_view event) noexcept { write_log(event); }

#ifndef UNITYCORE_TEST_HOST
std::string sha256(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return {};
    BCRYPT_ALG_HANDLE algorithm{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return {};
    BCRYPT_HASH_HANDLE hash{};
    bool ok = BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    std::array<unsigned char, 32768> buffer{};
    while (ok && input) {
        if (WaitForSingleObject(stop_event, 0) != WAIT_TIMEOUT) { ok = false; break; }
        input.read(reinterpret_cast<char*>(buffer.data()), buffer.size());
        const auto count = static_cast<ULONG>(input.gcount());
        if (count) ok = BCryptHashData(hash, buffer.data(), count, 0) >= 0;
    }
    std::array<unsigned char, 32> digest{};
    ok = ok && input.eof() && BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0;
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    std::string result;
    if (ok) {
        constexpr std::string_view digits = "0123456789ABCDEF";
        for (auto byte : digest) {
            result += digits[byte >> 4];
            result += digits[byte & 15];
        }
    }
    return result;
}
#endif

void run() {
    unity::EventDispatcher events;
    events.subscribe(log_event);
    const auto emit = [&events](std::string_view event) {
        events.publish(event);
        events.drain();
    };
    emit("core_initializing");
    const auto host = host_path();
    const auto name = host.filename().wstring();
#ifdef UNITYCORE_TEST_HOST
    if (_wcsicmp(name.c_str(), L"UnityCoreHarness.exe") != 0) {
        status.store(Status::unsupported);
        emit("fixture_host_unsupported");
        return;
    }
#else
    constexpr std::string_view gta_hash = UNITYCORE_GTA_HASH;
    constexpr std::string_view samp_hash = unity::gta_profile::samp_hash;
    if (_wcsicmp(name.c_str(), L"gta_sa.exe") != 0 || gta_hash.empty() || sha256(host) != gta_hash) {
        status.store(Status::unsupported);
        emit("compatibility_unverified");
        return;
    }
    if (sha256(host.parent_path() / L"samp.dll") != samp_hash) {
        status.store(Status::unsupported);
        emit("compatibility_samp_hash_unverified");
        return;
    }
#endif

    unity::AssetRegistry assets;
    emit(assets.load(host.parent_path()));
    status.store(Status::ready);
#ifdef UNITYCORE_TEST_HOST
    emit("fixture_ready");
#else
    emit("approved_files_detected");
    unity::run_native_smoke_test(assets, host.parent_path() / L"UnityAssets", stop_event, write_log);
#endif
    WaitForSingleObject(stop_event, INFINITE);
    status.store(Status::stopped);
#ifdef UNITYCORE_TEST_HOST
    emit("fixture_stopped");
#else
    emit("core_shutdown");
#endif
}

DWORD WINAPI worker_entry(void* module) noexcept {
    try { run(); }
    catch (...) {
        status.store(Status::failed);
        log_event("core_init_failed");
    }
    FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0);
}

// The creating thread owns lifecycle state until startup has been published.
// The worker receives a module reference and runs after DLL_PROCESS_ATTACH returns.
bool start_worker(HMODULE module) noexcept {
    stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (stop_event) {
        status.store(Status::checking);
        worker = CreateThread(nullptr, 0, worker_entry, module, 0, nullptr);
        if (worker) return true;
        CloseHandle(stop_event);
        stop_event = nullptr;
    }
    status.store(Status::failed);
    return false;
}
}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        // Only schedule startup here. Never wait for the worker under loader lock.
        HMODULE module{};
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                reinterpret_cast<LPCWSTR>(&worker_entry), &module)) return FALSE;
        return start_worker(module) ? TRUE : FALSE;
    }
    if (reason == DLL_PROCESS_DETACH && !reserved) {
        if (worker) CloseHandle(worker);
        if (stop_event) CloseHandle(stop_event);
    }
    return TRUE;
}

extern "C" void __cdecl InitializeASI() noexcept {
    // An ASI loader may still call this legacy export immediately after loading.
    const auto current = status.load();
    if (current == Status::checking || current == Status::ready || current == Status::unsupported) return;
    HMODULE module{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
            reinterpret_cast<LPCWSTR>(&InitializeASI), &module)) return;
    AcquireSRWLockExclusive(&lifecycle);
    const bool started = !worker && start_worker(module);
    ReleaseSRWLockExclusive(&lifecycle);
    if (!started) FreeLibrary(module);
}

extern "C" int __cdecl UnityCoreStatus() noexcept { return static_cast<int>(status.load()); }

extern "C" BOOL __cdecl UnityCoreShutdown() noexcept {
    AcquireSRWLockExclusive(&lifecycle);
    if (worker) {
        SetEvent(stop_event);
        if (WaitForSingleObject(worker, 4000) != WAIT_OBJECT_0) {
            ReleaseSRWLockExclusive(&lifecycle);
            return FALSE;
        }
        CloseHandle(worker);
        CloseHandle(stop_event);
        worker = nullptr;
        stop_event = nullptr;
        status.store(Status::stopped);
    }
    ReleaseSRWLockExclusive(&lifecycle);
    return TRUE;
}
