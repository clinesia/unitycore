#include "native_weapon_assets.h"
#include "asset_id.h"
#include <windows.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstring>
#include <set>
#include <stdexcept>

namespace unity {
namespace {
using uc::security::Status;
using Bytes = std::span<const std::uint8_t>;
using nlohmann::json;

void set_detail(std::string* d, const std::string& text) { if (d) *d = text; }
std::string lower(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}
bool exact_keys(const json& o, std::initializer_list<const char*> keys) {
    if (!o.is_object() || o.size() != keys.size()) return false;
    for (const char* k : keys) if (!o.contains(k)) return false;
    return true;
}
bool lower_hex64(const std::string& s) {
    return s.size() == 64 && std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}
Status file_ref(const json& v, const char* path_key, const char* size_key, const char* hash_key, std::string_view ext,
    const uc::security::Limits& limits, uc::security::FileRef& out, std::string* d) {
    const json& jp = v.at(path_key);
    const json& js = v.at(size_key);
    const json& jh = v.at(hash_key);
    if (!jp.is_string() || !js.is_number_unsigned() || !jh.is_string()) { set_detail(d, "wrong file reference type"); return Status::BadSchema; }
    out.path = jp.get<std::string>();
    out.size = js.get<std::uint64_t>();
    out.sha256 = jh.get<std::string>();
    if (const auto s = uc::security::ValidateRelativePath(out.path, limits, d); s != Status::Ok) return s;
    const auto name = lower(out.path);
    if (name.size() <= ext.size() || name.compare(name.size() - ext.size(), ext.size(), ext) != 0) {
        set_detail(d, std::string(path_key) + " must end in " + std::string(ext)); return Status::BadPath;
    }
    if (!lower_hex64(out.sha256)) { set_detail(d, "sha256 must be 64 lowercase hex chars"); return Status::BadSchema; }
    if (!out.size) { set_detail(d, "size must be > 0"); return Status::BadSchema; }
    if (out.size > std::min(limits.max_file_bytes, uc::security::kHardMaxFileBytes)) { set_detail(d, "size exceeds max_file_bytes"); return Status::LimitExceeded; }
    return Status::Ok;
}

// --- bounded file read inside the assets root (same rules as the production reader) ---
struct Handle {
    HANDLE h{INVALID_HANDLE_VALUE};
    ~Handle() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};
bool final_path(HANDLE h, std::wstring& out) {
    std::wstring buffer(32768, L'\0');
    const auto n = GetFinalPathNameByHandleW(h, buffer.data(), static_cast<DWORD>(buffer.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!n || n >= buffer.size()) return false;
    buffer.resize(n);
    out = std::move(buffer);
    return true;
}
Status read_in_root(const std::filesystem::path& root, const wchar_t* name, std::uint64_t max_bytes,
    std::vector<std::uint8_t>& out) {
    out.clear();
    Handle directory;
    directory.h = CreateFileW(root.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    BY_HANDLE_FILE_INFORMATION info{};
    std::wstring canonical;
    if (directory.h == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(directory.h, &info) ||
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        !final_path(directory.h, canonical)) return Status::BadPath;
    Handle file;
    file.h = CreateFileW((root / name).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (file.h == INVALID_HANDLE_VALUE) {
        const auto e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? Status::NotFound : Status::IoError;
    }
    if (!GetFileInformationByHandle(file.h, &info)) return Status::IoError;
    if (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) return Status::BadPath;
    std::wstring resolved;
    const auto prefix = canonical + L"\\";
    if (!final_path(file.h, resolved) || resolved.size() <= prefix.size() ||
        _wcsnicmp(resolved.c_str(), prefix.c_str(), prefix.size()) != 0) return Status::BadPath;
    const auto size = (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    if (size > max_bytes) return Status::LimitExceeded;
    out.resize(static_cast<std::size_t>(size));
    std::size_t got = 0;
    while (got < out.size()) {
        DWORD n = 0;
        const auto want = static_cast<DWORD>(std::min<std::size_t>(out.size() - got, 1u << 20));
        if (!ReadFile(file.h, out.data() + got, want, &n, nullptr) || !n) { out.clear(); return Status::IoError; }
        got += n;
    }
    return Status::Ok;
}

// --- RenderWare chunk helpers (validated input) ---
constexpr std::uint32_t rw_struct = 1, rw_extension = 3, rw_frame_list = 14, rw_clump = 16, rw_atomic = 20,
    rw_geometry_list = 26, rw_frame_name = 0x253F2FE;
struct Malformed {};
void require(bool condition) { if (!condition) throw Malformed{}; }
std::uint32_t u32(Bytes b, std::size_t at) {
    require(at <= b.size() && b.size() - at >= 4);
    std::uint32_t v{};
    std::memcpy(&v, b.data() + at, 4);
    return v;
}
struct Chunk { std::uint32_t type, version; Bytes whole, data; };
Chunk take(Bytes& input) {
    require(input.size() >= 12); // complete header first, then the declared size
    const auto type = u32(input, 0), size = u32(input, 4);
    require(size <= input.size() - 12);
    Chunk c{type, u32(input, 8), input.first(12 + size), input.subspan(12, size)};
    input = input.subspan(12 + size);
    return c;
}
Chunk take(Bytes& input, std::uint32_t type) {
    auto c = take(input);
    require(c.type == type);
    return c;
}
void put_u32(AssetBytes& out, std::uint32_t v) {
    const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
    out.insert(out.end(), p, p + 4);
}
void emit(AssetBytes& out, const Chunk& header, const AssetBytes& payload) {
    require(payload.size() <= UINT32_MAX - 12);
    put_u32(out, header.type);
    put_u32(out, static_cast<std::uint32_t>(payload.size()));
    put_u32(out, header.version);
    out.insert(out.end(), payload.begin(), payload.end());
}
std::string frame_name(Bytes extension) {
    while (!extension.empty()) {
        const auto plugin = take(extension);
        if (plugin.type != rw_frame_name) continue;
        return lower(std::string(plugin.data.begin(), std::find(plugin.data.begin(), plugin.data.end(), 0)));
    }
    return {};
}
}

Status verify_weapon_manifest(Bytes manifest, Bytes signature, Bytes public_key, const uc::security::Limits& limits,
    WeaponManifest& out, std::string* d) noexcept {
    try {
        if (manifest.size() > limits.max_manifest_bytes) { set_detail(d, "manifest too large"); return Status::LimitExceeded; }
        if (const auto s = uc::security::VerifySignature(public_key, manifest, signature); s != Status::Ok) {
            set_detail(d, "signature check failed"); return s;
        }
        std::vector<std::set<std::string>> keys;
        bool duplicate = false, deep = false;
        json::parser_callback_t callback = [&](int depth, json::parse_event_t event, json& parsed) {
            if (depth > static_cast<int>(limits.max_json_depth)) deep = true;
            if (event == json::parse_event_t::object_start) keys.emplace_back();
            else if (event == json::parse_event_t::object_end) { if (!keys.empty()) keys.pop_back(); }
            else if (event == json::parse_event_t::key && !keys.empty() &&
                !keys.back().insert(parsed.get_ref<std::string&>()).second) duplicate = true;
            return true;
        };
        const auto* text = reinterpret_cast<const char*>(manifest.data());
        const json root = json::parse(text, text + manifest.size(), callback, false, false);
        if (root.is_discarded()) { set_detail(d, "syntax error"); return Status::BadJson; }
        if (duplicate) { set_detail(d, "duplicate key"); return Status::BadJson; }
        if (deep) { set_detail(d, "nesting too deep"); return Status::BadJson; }
        if (!exact_keys(root, {"schema_version", "manifest_version", "weapons"})) { set_detail(d, "top-level keys mismatch"); return Status::BadSchema; }
        if (!root["schema_version"].is_number_unsigned() || root["schema_version"].get<std::uint64_t>() != weapon_schema_version) {
            set_detail(d, "unsupported schema_version"); return Status::BadSchema;
        }
        if (!root["manifest_version"].is_number_unsigned()) { set_detail(d, "manifest_version must be unsigned"); return Status::BadSchema; }
        const json& list = root["weapons"];
        if (!list.is_array() || list.empty()) { set_detail(d, "weapons must be a non-empty array"); return Status::BadSchema; }
        if (list.size() > max_weapon_entries) { set_detail(d, "too many weapons"); return Status::LimitExceeded; }
        WeaponManifest result;
        result.manifest_version = root["manifest_version"].get<std::uint64_t>();
        std::set<std::string> ids, paths;
        std::uint64_t total = 0;
        for (const json& v : list) {
            if (!exact_keys(v, {"asset_id", "base_model", "dff", "dff_size", "dff_sha256", "txd", "txd_size", "txd_sha256"})) {
                set_detail(d, "weapon keys mismatch"); return Status::BadSchema;
            }
            uc::security::VehicleAsset a;
            if (!v["asset_id"].is_string() || !valid_asset_id(v["asset_id"].get<std::string>())) { set_detail(d, "invalid asset_id"); return Status::BadSchema; }
            a.asset_id = v["asset_id"].get<std::string>();
            if (!v["base_model"].is_number_unsigned()) { set_detail(d, "base_model must be unsigned"); return Status::BadSchema; }
            const auto model = v["base_model"].get<std::uint64_t>();
            if (model < min_weapon_model || model > max_weapon_model) { set_detail(d, "base_model outside the weapon range"); return Status::BadSchema; }
            a.base_model = static_cast<std::uint32_t>(model);
            if (const auto s = file_ref(v, "dff", "dff_size", "dff_sha256", ".dff", limits, a.dff, d); s != Status::Ok) return s;
            if (const auto s = file_ref(v, "txd", "txd_size", "txd_sha256", ".txd", limits, a.txd, d); s != Status::Ok) return s;
            if (!ids.insert(a.asset_id).second) { set_detail(d, "duplicate asset_id"); return Status::BadSchema; }
            if (!paths.insert(lower(a.dff.path)).second || !paths.insert(lower(a.txd.path)).second) {
                set_detail(d, "duplicate file path"); return Status::BadSchema;
            }
            total += a.dff.size + a.txd.size;
            if (total > limits.max_total_bytes) { set_detail(d, "total declared size exceeds max_total_bytes"); return Status::LimitExceeded; }
            result.weapons.push_back(std::move(a));
        }
        if (result.manifest_version < limits.min_manifest_version) { set_detail(d, "manifest_version below minimum"); return Status::Rollback; }
        out = std::move(result);
        return Status::Ok;
    } catch (...) {
        set_detail(d, "unexpected exception while parsing");
        return Status::BadSchema;
    }
}

const char* load_weapon_assets(const std::filesystem::path& assets_root, Bytes public_key, const uc::security::Limits& limits,
    std::vector<VehicleAsset>& out) noexcept {
    out.clear();
    try {
        std::vector<std::uint8_t> manifest, signature;
        auto status = read_in_root(assets_root, L"weapons.json", limits.max_manifest_bytes, manifest);
        if (status != Status::Ok) return uc::security::StatusName(status);
        status = read_in_root(assets_root, L"weapons.sig", uc::security::kSignatureSize, signature);
        if (status == Status::LimitExceeded) return "BadSignatureFormat";
        if (status != Status::Ok) return uc::security::StatusName(status);
        WeaponManifest verified;
        status = verify_weapon_manifest(manifest, signature, public_key, limits, verified);
        if (status != Status::Ok) return uc::security::StatusName(status);
        if (!verified.manifest_version || verified.manifest_version > UINT32_MAX) return "assets_version_invalid";
        std::vector<VehicleAsset> loaded;
        for (const auto& w : verified.weapons) {
            const auto path = [&](const std::string& relative) {
                return assets_root / std::filesystem::path(std::u8string(relative.begin(), relative.end()));
            };
            loaded.push_back(VehicleAsset{w.asset_id, static_cast<int>(w.base_model), path(w.dff.path), path(w.txd.path),
                static_cast<std::uint32_t>(verified.manifest_version), VerifiedAssetFiles{w.dff, w.txd, limits}});
        }
        out = std::move(loaded);
        return nullptr;
    } catch (...) { out.clear(); return "assets_manifest_invalid"; }
}

const char* weapon_visual_subset(Bytes clump, AssetBytes& out, std::uint32_t* removed) noexcept {
    out.clear();
    if (removed) *removed = 0;
    try {
        Bytes input = clump;
        const auto root = take(input, rw_clump);
        // Bytes after the root chunk (legacy padding) are not part of the streamed clump.
        auto children = root.data;
        const auto info = take(children, rw_struct);
        require(info.data.size() == 12);
        const auto frames = take(children, rw_frame_list);
        const auto geometries = take(children, rw_geometry_list);
        const auto count = u32(info.data, 0);
        require(count > 0 && count <= 256);
        std::vector<Chunk> atomics;
        for (std::uint32_t i = 0; i < count; ++i) atomics.push_back(take(children, rw_atomic));
        const auto tail = take(children, rw_extension);
        require(children.empty());

        auto frame_parts = frames.data;
        const auto frame_info = take(frame_parts, rw_struct);
        const auto frame_count = u32(frame_info.data, 0);
        require(frame_count > 0 && frame_count <= 4096 && frame_info.data.size() == 4ull + 56ull * frame_count);
        std::vector<std::string> names;
        for (std::uint32_t i = 0; i < frame_count; ++i) names.push_back(frame_name(take(frame_parts, rw_extension).data));
        require(frame_parts.empty());

        AssetBytes atomic_payload;
        std::uint32_t kept = 0, dropped = 0;
        for (const auto& atomic : atomics) {
            auto parts = atomic.data;
            const auto frame = u32(take(parts, rw_struct).data, 0);
            require(frame < frame_count);
            if (names[frame] == "gunflash") { ++dropped; continue; }
            atomic_payload.insert(atomic_payload.end(), atomic.whole.begin(), atomic.whole.end());
            ++kept;
        }
        if (!kept) return "weapon_visual_empty";
        AssetBytes clump_info(info.data.begin(), info.data.end());
        std::memcpy(clump_info.data(), &kept, sizeof(kept));
        AssetBytes payload;
        emit(payload, info, clump_info);
        payload.insert(payload.end(), frames.whole.begin(), frames.whole.end());
        payload.insert(payload.end(), geometries.whole.begin(), geometries.whole.end());
        payload.insert(payload.end(), atomic_payload.begin(), atomic_payload.end());
        payload.insert(payload.end(), tail.whole.begin(), tail.whole.end());
        emit(out, root, payload);
        if (removed) *removed = dropped;
        return nullptr;
    } catch (...) { out.clear(); return "malformed_renderware_data"; }
}

const char* prepare_weapon_bytes(Bytes dff, Bytes txd, NativeAssetData& data, std::uint32_t* removed) noexcept {
    data = {};
    if (removed) *removed = 0;
    try {
        // The owner's original files must pass the existing preflight unchanged.
        NativeAssetData original(AssetBytes(dff.begin(), dff.end()), AssetBytes(txd.begin(), txd.end()));
        if (const auto reason = validate_native_asset(original)) return reason;
        AssetBytes subset;
        std::uint32_t dropped = 0;
        if (const auto reason = weapon_visual_subset(dff, subset, &dropped)) return reason;
        NativeAssetData result(std::move(subset), AssetBytes(txd.begin(), txd.end()));
        if (const auto reason = validate_native_asset(result)) return reason;
        data = std::move(result);
        if (removed) *removed = dropped;
        return nullptr;
    } catch (...) { data = {}; return "asset_prepare_failed"; }
}

const char* prepare_weapon_asset(const std::filesystem::path& root, const VehicleAsset& asset, NativeAssetData& data,
    std::uint32_t* removed) noexcept {
    data = {};
    if (removed) *removed = 0;
    try {
        if (!asset.verified_files) return "asset_not_verified";
        Handle directory;
        directory.h = CreateFileW(root.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        BY_HANDLE_FILE_INFORMATION info{};
        if (directory.h == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(directory.h, &info) ||
            !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return "path_invalid";
        const auto& verified = *asset.verified_files;
        auto limits = verified.limits;
        limits.max_file_bytes = std::min<std::uint64_t>(limits.max_file_bytes, 32ull * 1024 * 1024);
        std::vector<std::uint8_t> dff, txd;
        auto status = uc::security::LoadVerifiedFile(root.wstring(), verified.dff, limits, dff);
        if (status != Status::Ok) return uc::security::StatusName(status);
        status = uc::security::LoadVerifiedFile(root.wstring(), verified.txd, limits, txd);
        if (status != Status::Ok) return uc::security::StatusName(status);
        return prepare_weapon_bytes(dff, txd, data, removed);
    } catch (...) { data = {}; return "asset_read_failed"; }
}
}
