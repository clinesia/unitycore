#include "native_assets.h"
#include "gta_native_profile.h"
#include <tlhelp32.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <span>
#include <string>

namespace unity {
namespace {
// https://github.com/DK22Pac/plugin-sdk/blob/master/shared/Events.h
// https://github.com/DK22Pac/plugin-sdk/blob/master/plugin_sa/game_sa/RenderWare.cpp
// Verified against the locally installed executable with this exact SHA-256.
using namespace gta_profile;
constexpr std::uintptr_t engine_instance = 0xC97B24;

struct Signature {
    const char* name;
    std::uintptr_t address;
    std::array<unsigned char, 12> bytes;
};
constexpr Signature signatures[] = {
    {"CGame::Process", process_game, {0x83,0xEC,0x0C,0x53,0x56,0x57,0xE8,0xE5,0x5E,0x00,0x00,0xB9}},
    {"RwStreamOpen", 0x7ECEF0, {0xA1,0x24,0x7B,0xC9,0x00,0x8B,0x0D,0x2C,0x79,0xC9,0x00,0x83}},
    {"RwStreamClose", 0x7ECE20, {0x83,0xEC,0x08,0x56,0x8B,0x74,0x24,0x10,0x57,0x8B,0x06,0x48}},
    {"RwStreamFindChunk", 0x7ED2D0, {0x83,0xEC,0x0C,0x8D,0x44,0x24,0x04,0x8D,0x4C,0x24,0x10,0x8D}},
    {"RwTexDictionaryStreamRead", 0x804C30, {0x83,0xEC,0x18,0x8D,0x44,0x24,0x08,0x8D,0x4C,0x24,0x00,0x56}},
    {"RwTexDictionaryGetCurrent", 0x7F3A90, {0xA1,0x24,0x7B,0xC9,0x00,0x8B,0x0D,0x4C,0x7B,0xC9,0x00,0x8B}},
    {"RwTexDictionarySetCurrent", 0x7F3A70, {0x8B,0x0D,0x24,0x7B,0xC9,0x00,0x8B,0x15,0x4C,0x7B,0xC9,0x00}},
    {"RwTexDictionaryDestroy", 0x7F36A0, {0xA1,0x4C,0x7B,0xC9,0x00,0x8B,0x0D,0x24,0x7B,0xC9,0x00,0x53}},
    {"RpClumpStreamRead", 0x74B420, {0x83,0xEC,0x44,0x8D,0x44,0x24,0x04,0x8D,0x4C,0x24,0x0C,0x53}},
    {"RpClumpDestroy", 0x74A310, {0x53,0x55,0x56,0x8B,0x74,0x24,0x10,0x57,0x56,0x68,0x64,0x62}}
};

struct CheckReport {
    std::array<std::array<char, 384>, 20> lines{};
    size_t count{};
    template<class... Args> void add(const char* format, Args... args) noexcept {
        if (count < lines.size()) std::snprintf(lines[count++].data(), lines[0].size(), format, args...);
    }
    void publish(NativeDiagnostic diagnostic, std::string_view id) const noexcept {
        for (size_t i = 0; i < count; ++i) diagnostic("native_engine_check_failed", id, lines[i].data());
    }
};

const char* region_failure(std::uintptr_t address, size_t size, bool executable,
    std::uintptr_t base, MEMORY_BASIC_INFORMATION& info) noexcept {
    if (!VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof(info))) return "virtual_query_failed";
    if (info.AllocationBase != reinterpret_cast<void*>(base)) return "allocation_base_mismatch";
    if (info.State != MEM_COMMIT) return "not_committed";
    if (info.Type != MEM_IMAGE) return "not_image_memory";
    if (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return "inaccessible_page";
    const auto offset = address - reinterpret_cast<std::uintptr_t>(info.BaseAddress);
    if (offset > info.RegionSize || size > info.RegionSize - offset) return "outside_region";
    const auto protection = info.Protect & 0xff;
    if (executable) return protection == PAGE_EXECUTE_READ || protection == PAGE_EXECUTE_READWRITE ||
        protection == PAGE_EXECUTE_WRITECOPY ? nullptr : "not_readable_executable";
    return protection == PAGE_READONLY || protection == PAGE_READWRITE || protection == PAGE_WRITECOPY ||
        protection == PAGE_EXECUTE_READ || protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY
        ? nullptr : "not_readable";
}

bool checked_region(const char* name, std::uintptr_t address, size_t size, bool executable,
    std::uintptr_t base, CheckReport& report) noexcept {
    MEMORY_BASIC_INFORMATION info{};
    const auto failure = region_failure(address, size, executable, base, info);
    if (!failure) return true;
    report.add("%s address=0x%08lX check=%s allocation=%p expected_base=0x%08lX state=0x%lX protect=0x%lX type=0x%lX",
        name, static_cast<unsigned long>(address), failure, info.AllocationBase, static_cast<unsigned long>(base),
        info.State, info.Protect, info.Type);
    return false;
}

std::array<char, 129> hex_bytes(std::span<const unsigned char> bytes) noexcept {
    std::array<char, 129> text{};
    constexpr char digits[] = "0123456789ABCDEF";
    for (size_t i = 0; i < bytes.size() && i < 64; ++i) {
        text[i * 2] = digits[bytes[i] >> 4];
        text[i * 2 + 1] = digits[bytes[i] & 15];
    }
    return text;
}

std::array<char, 256> module_name(std::uintptr_t address) noexcept {
    std::array<char, 256> name{};
    MEMORY_BASIC_INFORMATION info{};
    wchar_t path[1024]{};
    if (VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info)) && info.Type == MEM_IMAGE) {
        const auto size = GetModuleFileNameW(static_cast<HMODULE>(info.AllocationBase), path, static_cast<DWORD>(std::size(path)));
        if (size && size < std::size(path)) {
            const wchar_t* base = wcsrchr(path, L'\\');
            WideCharToMultiByte(CP_UTF8, 0, base ? base + 1 : path, -1, name.data(), static_cast<int>(name.size()), nullptr, nullptr);
        }
    }
    if (!name[0]) std::snprintf(name.data(), name.size(), "unknown");
    return name;
}

void describe_branch(const char* name, std::uintptr_t address, std::span<const unsigned char> bytes,
    size_t offset, CheckReport& report) noexcept {
    if (bytes.size() < offset + 5 || (bytes[offset] != 0xE8 && bytes[offset] != 0xE9)) return;
    std::uint32_t displacement{};
    std::memcpy(&displacement, bytes.data() + offset + 1, sizeof(displacement));
    const auto target = static_cast<std::uint32_t>(address + offset + 5) + displacement;
    report.add("%s branch_target=0x%08lX module=%s", name, static_cast<unsigned long>(target), module_name(target).data());
}

bool read_checked(const char* name, std::uintptr_t address, std::span<unsigned char> actual,
    std::uintptr_t base, CheckReport& report, bool executable = true) noexcept {
    if (!checked_region(name, address, actual.size(), executable, base, report)) return false;
    SIZE_T read{};
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), actual.data(), actual.size(), &read) || read != actual.size()) {
        report.add("%s address=0x%08lX check=read_failed error=%lu bytes=%lu", name,
            static_cast<unsigned long>(address), GetLastError(), static_cast<unsigned long>(read));
        return false;
    }
    return true;
}

bool check_signature(const char* name, std::uintptr_t address, std::span<const unsigned char> expected,
    std::uintptr_t base, CheckReport& report, bool executable = true) noexcept {
    std::array<unsigned char, 64> storage{};
    const auto actual = std::span(storage).first(expected.size());
    if (!read_checked(name, address, actual, base, report, executable)) return false;
    if (std::memcmp(actual.data(), expected.data(), expected.size()) == 0) return true;
    report.add("%s address=0x%08lX check=signature_mismatch expected=%s actual=%s", name,
        static_cast<unsigned long>(address), hex_bytes(expected).data(), hex_bytes(actual).data());
    describe_branch(name, address, actual, 0, report);
    return false;
}

bool verified_functions(CheckReport& report) noexcept {
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (base != image_base) report.add("GTA check=image_base_mismatch expected=0x%08lX actual=0x%08lX",
        static_cast<unsigned long>(image_base), static_cast<unsigned long>(base));
    if (gta_hash != UNITYCORE_GTA_HASH) report.add("GTA check=profile_hash_mismatch expected=%s configured=%s",
        gta_hash.data(), UNITYCORE_GTA_HASH);
    if (report.count) return false;
    bool ok = true;
    for (const auto& signature : signatures) {
        if (!check_signature(signature.name, signature.address, signature.bytes, image_base, report)) ok = false;
    }
    return ok;
}

bool verified_samp_code(std::uintptr_t base, CheckReport& report) noexcept {
    bool ok = check_signature("samp.game_process_entry", base + samp_process_rva, samp_entry_bytes(base), base, report);
    if (!check_signature("samp.CGame::Process_call", base + 0xA24D0, samp_game_call, base, report)) ok = false;
    if (!check_signature("samp.game_process_return", base + 0xA251C, samp_return, base, report)) ok = false;
    return ok;
}

bool installed_module(HMODULE module, const std::filesystem::path& expected, const char* name, CheckReport& report) {
    std::wstring path(32768, L'\0');
    const auto length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) {
        report.add("%s check=module_path_unavailable error=%lu", name, GetLastError());
        return false;
    }
    path.resize(length);
    std::error_code error;
    if (!std::filesystem::equivalent(path, expected, error) || error) {
        report.add("%s check=loaded_module_path_mismatch base=%p", name, static_cast<void*>(module));
        return false;
    }
    return true;
}

bool verified_neighbors(const std::filesystem::path& game_directory,
    const std::array<unsigned char, 20>& context, CheckReport& report) {
    const auto before = std::span(context).first<10>();
    const auto after = std::span(context).last<5>();
    if (std::equal(before.begin(), before.end(), preceding_bytes.begin()) &&
        std::equal(after.begin(), after.end(), following_bytes.begin())) return true;

    const auto audio = GetModuleHandleW(L"audio.asi");
    if (audio) {
        const auto base = reinterpret_cast<std::uintptr_t>(audio);
        const auto expected_before = audio_preceding(base);
        const auto expected_after = audio_following(base);
        if (std::equal(before.begin(), before.end(), expected_before.begin()) &&
            std::equal(after.begin(), after.end(), expected_after.begin())) {
            if (!installed_module(audio, game_directory / L"audio.asi", "audio.asi", report)) return false;
            // The original neighbouring instructions are replayed in these two
            // stubs. Their actual indirect return slots must also lead to the
            // exact respective instruction boundaries, not into the CALL.
            bool ok = check_signature("audio.before_trampoline", base + audio_before_rva, audio_before_entry(base), base, report);
            if (!check_signature("audio.after_trampoline", base + audio_after_rva, audio_after_entry(base), base, report)) ok = false;
            std::array<unsigned char, 4> before_return{}, after_return{};
            put_u32(before_return, 0, call_address);
            put_u32(after_return, 0, following_return);
            if (!check_signature("audio.before_return", base + audio_before_slot, before_return, base, report, false)) ok = false;
            if (!check_signature("audio.after_return", base + audio_after_slot, after_return, base, report, false)) ok = false;
            return ok;
        }
    }
    report.add("game_process_neighbors check=unverified_instruction_boundaries before=%s after=%s",
        hex_bytes(before).data(), hex_bytes(after).data());
    describe_branch("game_process_before", preceding_address, before, 0, report);
    describe_branch("game_process_after", following_address, after, 0, report);
    return false;
}

void log_modules(NativeDiagnostic diagnostic, std::string_view id) noexcept {
    const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snapshot == INVALID_HANDLE_VALUE) {
        diagnostic("native_module_inventory_unavailable", id, "snapshot_failed");
        return;
    }
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Module32FirstW(snapshot, &entry)) do {
        const std::wstring_view name(entry.szModule);
        const auto length = name.size();
        if (!(length >= 4 && _wcsicmp(entry.szModule + length - 4, L".asi") == 0) &&
            !name.starts_with(L"std.") &&
            name.find(L"samp") == name.npos && name.find(L"SAMP") == name.npos &&
            name.find(L"omp") == name.npos && name.find(L"OMP") == name.npos &&
            name.find(L"open.mp") == name.npos && name.find(L"modloader") == name.npos) continue;
        char module[256]{};
        WideCharToMultiByte(CP_UTF8, 0, entry.szModule, -1, module, sizeof(module), nullptr, nullptr);
        char detail[384]{};
        std::snprintf(detail, sizeof(detail), "module=%s base=%p size=0x%lX", module, static_cast<void*>(entry.modBaseAddr), entry.modBaseSize);
        diagnostic("native_module_loaded", id, detail);
    } while (Module32NextW(snapshot, &entry));
    else diagnostic("native_module_inventory_unavailable", id, "enumeration_failed");
    CloseHandle(snapshot);
}

template<class T> T bind(std::uintptr_t address) noexcept { return reinterpret_cast<T>(address); }
RenderWareApi renderware() noexcept {
    return {bind<decltype(RenderWareApi::open)>(0x7ECEF0), bind<decltype(RenderWareApi::close)>(0x7ECE20),
        bind<decltype(RenderWareApi::find)>(0x7ED2D0), bind<decltype(RenderWareApi::read_dictionary)>(0x804C30),
        bind<decltype(RenderWareApi::current_dictionary)>(0x7F3A90), bind<decltype(RenderWareApi::set_dictionary)>(0x7F3A70),
        bind<decltype(RenderWareApi::destroy_dictionary)>(0x7F36A0), bind<decltype(RenderWareApi::read_clump)>(0x74B420),
        bind<decltype(RenderWareApi::destroy_clump)>(0x74A310)};
}

struct Request {
    NativeAssetProbe probe;
    HANDLE complete;
    const char* reason = "game_thread_timeout";
    CheckReport checks;
    bool observed_tick{};
};
SRWLOCK request_lock = SRWLOCK_INIT;
Request* pending{};
bool attempted{};
std::atomic<std::uintptr_t> chained_process{process_game};

// Compare the entire aligned word atomically; only the verified CALL displacement
// changes. Neighbouring bytes are copied from the live snapshot. The module is
// pinned before installation, since an already-fetched CALL can outlive restoration.
LONG64 bytes_word(const std::array<unsigned char, 8>& bytes) noexcept {
    LONG64 value{};
    std::memcpy(&value, bytes.data(), sizeof(value));
    return value;
}
void __cdecl game_tick() noexcept;

bool patch_call(const std::array<unsigned char, 8>& snapshot, std::uintptr_t target,
    bool installing, CheckReport& report) noexcept {
    const auto expected = bytes_word(snapshot);
    const auto desired = bytes_word(call_bytes(snapshot, target));
    if (!checked_region("game_process_call", call_word, sizeof(LONG64), true, image_base, report)) return false;
    auto* word = reinterpret_cast<volatile LONG64*>(call_word);
    DWORD protection{};
    if (!VirtualProtect(reinterpret_cast<void*>(call_word), sizeof(LONG64), PAGE_EXECUTE_READWRITE, &protection)) {
        report.add("game_process_call check=protect_failed error=%lu", GetLastError());
        return false;
    }
    const auto observed = InterlockedCompareExchange64(word, desired, expected);
    const bool exchanged = observed == expected;
    if (!exchanged) {
        std::array<unsigned char, 8> actual{}, wanted{};
        std::memcpy(actual.data(), &observed, sizeof(observed));
        std::memcpy(wanted.data(), &expected, sizeof(expected));
        report.add("game_process_call address=0x0053E980 check=atomic_compare_failed expected=%s actual=%s",
            hex_bytes(wanted).data(), hex_bytes(actual).data());
        describe_branch("game_process_call", call_word, actual, 1, report);
    }
    const bool flushed = !exchanged || FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(call_word), sizeof(LONG64));
    if (!flushed) report.add("game_process_call check=instruction_cache_flush_failed error=%lu", GetLastError());
    // A failed installation must never publish a request to an uncertain hook.
    if (exchanged && !flushed && installing) {
        InterlockedCompareExchange64(word, expected, desired);
        FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(call_word), sizeof(LONG64));
    }
    DWORD ignored{};
    if (!VirtualProtect(reinterpret_cast<void*>(call_word), sizeof(LONG64), protection, &ignored)) {
        report.add("game_process_call check=restore_page_protection_failed error=%lu", GetLastError());
        if (exchanged && installing) {
            InterlockedCompareExchange64(word, expected, desired);
            FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(call_word), sizeof(LONG64));
        }
        VirtualProtect(reinterpret_cast<void*>(call_word), sizeof(LONG64), protection, &ignored);
        return false;
    }
    return exchanged && flushed;
}

bool read_owned_call(std::array<unsigned char, 8>& snapshot, CheckReport& report) noexcept {
    if (!read_checked("game_process_call", call_word, snapshot, image_base, report)) return false;
    const auto target = reinterpret_cast<std::uintptr_t>(&game_tick);
    if (calls(snapshot, target)) return true;
    report.add("game_process_call address=0x0053E981 check=hook_ownership_lost expected=%s actual=%s",
        hex_bytes(call_bytes(snapshot, target)).data(), hex_bytes(snapshot).data());
    describe_branch("game_process_call", call_word, snapshot, 1, report);
    return false;
}

void __cdecl game_tick() noexcept {
    // Preserve the verified existing CALL, including SA-MP's own game-process wrapper.
    const auto target = chained_process.load(std::memory_order_acquire);
    bind<void (__cdecl*)()>(target)();
    AcquireSRWLockExclusive(&request_lock);
    if (pending) {
        pending->observed_tick = true;
        if (!checked_region("RwEngineInstance", engine_instance, sizeof(void*), false, image_base, pending->checks)) {
            pending->reason = "engine_instance_region_unverified";
            SetEvent(pending->complete);
            pending = nullptr;
        } else if (*reinterpret_cast<void* const*>(engine_instance)) {
            auto* request = pending;
            pending = nullptr;
            const bool gta_ok = verified_functions(request->checks);
            const bool samp_ok = target == process_game || verified_samp_code(target - samp_process_rva, request->checks);
            std::array<unsigned char, 8> snapshot{};
            const bool owned = read_owned_call(snapshot, request->checks);
            request->reason = !owned ? "game_process_hook_ownership_lost" : !gta_ok || !samp_ok ? "engine_signature_changed" :
                request->probe.execute(renderware(), GetCurrentThreadId());
            SetEvent(request->complete);
        }
    }
    ReleaseSRWLockExclusive(&request_lock);
}

struct CallSite {
    std::uintptr_t target{};
    std::array<unsigned char, 8> snapshot{};
    HMODULE samp{};
};

CallSite verify_call_site(const std::filesystem::path& game_directory, CheckReport& report) {
    std::array<unsigned char, 20> context{};
    if (!read_checked("game_process_context", preceding_address, context, image_base, report) ||
        !verified_neighbors(game_directory, context, report)) return {};
    std::array<unsigned char, 8> actual{};
    std::copy_n(context.begin() + (call_word - preceding_address), actual.size(), actual.begin());
    if (calls(actual, process_game)) return {process_game, actual, nullptr};
    const HMODULE samp = GetModuleHandleW(L"samp.dll");
    if (samp) {
        const auto base = reinterpret_cast<std::uintptr_t>(samp);
        const auto target = base + samp_process_rva;
        if (calls(actual, target)) {
            // Core already SHA-256 verified this exact installed file before native startup.
            if (!installed_module(samp, game_directory / L"samp.dll", "samp.dll", report)) return {};
            if (!verified_samp_code(base, report)) return {};
            return {target, actual, samp};
        }
        report.add("game_process_call address=0x0053E981 check=unexpected_call expected_gta=%s expected_samp=%s actual=%s",
            hex_bytes(call_bytes(actual, process_game)).data(), hex_bytes(call_bytes(actual, target)).data(), hex_bytes(actual).data());
    } else {
        report.add("game_process_call address=0x0053E981 check=unexpected_call expected_gta=%s samp=not_loaded actual=%s",
            hex_bytes(call_bytes(actual, process_game)).data(), hex_bytes(actual).data());
    }
    describe_branch("game_process_call", call_word, actual, 1, report);
    return {};
}

const char* schedule_probe(NativeAssetData data, const std::filesystem::path& game_directory,
    HANDLE stop, NativeDiagnostic diagnostic, const std::string& id) {
    CheckReport checks;
    const bool functions_ok = verified_functions(checks);
    auto site = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) == image_base && gta_hash == UNITYCORE_GTA_HASH
        ? verify_call_site(game_directory, checks) : CallSite{};
    if (!functions_ok || !site.target) {
        checks.publish(diagnostic, id);
        log_modules(diagnostic, id);
        return functions_ok ? "game_process_call_unverified" : "engine_function_or_profile_unverified";
    }

    // In the observed open.mp startup, samp.dll was loaded while the CALL still
    // targeted GTA. SA-MP later installed its verified wrapper. Never race that
    // installation by temporarily replacing the original CALL ourselves.
    if (site.target == process_game && GetModuleHandleW(L"samp.dll")) {
        diagnostic("native_game_process_waiting", id, "approved_samp_wrapper_installation");
        const auto deadline = GetTickCount64() + 120000;
        while (!site.samp && GetTickCount64() < deadline) {
            if (WaitForSingleObject(stop, 100) != WAIT_TIMEOUT) return "cancelled";
            checks = {};
            site = verify_call_site(game_directory, checks);
        }
        if (!site.samp) {
            if (!checks.count) checks.add("game_process_call check=approved_samp_wrapper_not_installed actual=%s",
                hex_bytes(site.snapshot).data());
            checks.publish(diagnostic, id);
            log_modules(diagnostic, id);
            return "samp_wrapper_wait_timeout";
        }
    }
    // Recheck function signatures and the complete instruction context after
    // startup waits, immediately before taking our atomic CALL snapshot.
    checks = {};
    const auto expected_target = site.target;
    if (!verified_functions(checks)) {
        checks.publish(diagnostic, id);
        return "engine_function_or_profile_unverified";
    }
    site = verify_call_site(game_directory, checks);
    if (!site.target || site.target != expected_target ||
        (site.target == process_game && GetModuleHandleW(L"samp.dll"))) {
        if (!checks.count) checks.add("game_process_call check=target_changed_during_startup expected=0x%08lX actual=0x%08lX",
            static_cast<unsigned long>(expected_target), static_cast<unsigned long>(site.target));
        checks.publish(diagnostic, id);
        return "game_process_changed_during_startup";
    }
    diagnostic("native_game_process_verified", id, site.samp ? "approved_samp_wrapper" : "original_gta_call");
    diagnostic("native_call_neighbors_verified", id, site.snapshot[0] == original_bytes[0] ?
        "original_gta_instructions" : "audio_trampolines_return_to_call_boundaries");
    log_modules(diagnostic, id);
    const HANDLE complete = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!complete) return "completion_event_failed";
    struct CloseEvent { HANDLE handle; ~CloseEvent() { CloseHandle(handle); } } event{complete};
    Request request{NativeAssetProbe(std::move(data)), complete};
    AcquireSRWLockExclusive(&request_lock);
    if (attempted) {
        ReleaseSRWLockExclusive(&request_lock);
        return "duplicate_load";
    }
    if (WaitForSingleObject(stop, 0) != WAIT_TIMEOUT) {
        ReleaseSRWLockExclusive(&request_lock);
        return "cancelled";
    }
    HMODULE pinned{}, pinned_samp{};
    const bool pinned_ok = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&game_tick), &pinned) != FALSE;
    const bool chain_ok = !site.samp || (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(site.target), &pinned_samp) && pinned_samp == site.samp);
    if (!pinned_ok || !chain_ok) checks.add("game_process_call check=module_pin_failed unitycore=%d samp=%d", pinned_ok, chain_ok);
    chained_process.store(site.target, std::memory_order_release);
    if (site.samp && chain_ok && !verified_samp_code(reinterpret_cast<std::uintptr_t>(site.samp), checks)) {
        ReleaseSRWLockExclusive(&request_lock);
        checks.publish(diagnostic, id);
        return "samp_wrapper_signature_changed";
    }
    const bool installed = pinned_ok && chain_ok && patch_call(site.snapshot,
        reinterpret_cast<std::uintptr_t>(&game_tick), true, checks);
    if (installed) {
        attempted = true;
        pending = &request;
    }
    ReleaseSRWLockExclusive(&request_lock);
    if (!installed) {
        checks.publish(diagnostic, id);
        return "game_thread_hook_unavailable";
    }
    diagnostic("native_asset_waiting", id, "game_thread");
    HANDLE signals[]{complete, stop};
    const auto result = WaitForMultipleObjects(2, signals, FALSE, 120000);
    AcquireSRWLockExclusive(&request_lock);
    if (pending) {
        pending = nullptr;
        request.reason = result == WAIT_OBJECT_0 + 1 ? "cancelled" :
            (request.observed_tick ? "engine_not_ready_timeout" : "game_thread_timeout");
    }
    std::array<unsigned char, 8> snapshot{};
    const bool restored = read_owned_call(snapshot, request.checks) &&
        patch_call(snapshot, site.target, false, request.checks);
    const auto reason = request.reason;
    ReleaseSRWLockExclusive(&request_lock);
    request.checks.publish(diagnostic, id);
    if (!restored) diagnostic("native_hook_restore_skipped", id, "restore_failed_see_engine_checks");
    return reason;
}
}

void run_native_smoke_test(const AssetRegistry& assets, const std::filesystem::path& root,
    HANDLE stop, NativeDiagnostic diagnostic) noexcept {
    std::string id;
    try {
        const auto marker = root / L"native-test.txt";
        const auto attributes = GetFileAttributesW(marker.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) return;
        if (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) {
            diagnostic("native_asset_failed", "", "invalid_test_selector");
            return;
        }
        std::ifstream input(marker, std::ios::binary);
        char buffer[1025]{};
        input.read(buffer, sizeof(buffer));
        if (!input.eof() || input.bad() || input.gcount() > 1024) {
            diagnostic("native_asset_failed", "", "invalid_test_selector");
            return;
        }
        id.assign(buffer, static_cast<size_t>(input.gcount()));
        if (id.starts_with("\xEF\xBB\xBF")) id.erase(0, 3);
        if (!id.empty() && id.back() == '\n') id.pop_back();
        if (!id.empty() && id.back() == '\r') id.pop_back();
        const auto* asset = assets.find(id);
        if (!asset) {
            diagnostic("native_asset_failed", id, "asset_id_not_registered");
            return;
        }
        NativeAssetData data;
        diagnostic("native_asset_preparing", id, "preflight");
        const auto reason = prepare_native_asset(root, *asset, data);
        const auto failure = reason ? reason : schedule_probe(std::move(data), root.parent_path(), stop, diagnostic, id);
        diagnostic(failure ? "native_asset_failed" : "native_asset_loaded_released", id, failure ? failure : "ok");
    } catch (...) { diagnostic("native_asset_failed", "", "native_test_failed"); }
}
}
