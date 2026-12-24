// Windows production uses CNG. The Linux backend is development-server only.
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#elif defined(UNITYCORE_LINUX_DEV)
#include "../tools/server_dev/openssl_p256.h"
#include <cerrno>
#include <filesystem>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#else
#error "asset_security requires Windows or the Linux development-server build."
#endif

#include "asset_security.h"
#include "asset_id.h"

#include <algorithm>
#include <cstring>
#include <set>
#include <nlohmann/json.hpp>

namespace uc::security {
namespace {

using json = nlohmann::json;

void SetDetail(std::string* d, std::string s) { if (d) *d = std::move(s); }

// ---- path validation helpers ---------------------------------------------
bool IsAlnum(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

bool IsReservedDeviceName(std::string_view seg) {
    std::string stem(seg.substr(0, seg.find('.')));
    for (char& c : stem) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL") return true;
    if (stem.size() == 4 && (stem.rfind("COM", 0) == 0 || stem.rfind("LPT", 0) == 0) &&
        stem[3] >= '1' && stem[3] <= '9') return true;
    return false;
}

bool HasExtension(std::string_view p, std::string_view ext /* ".dff" */) {
    if (p.size() <= ext.size()) return false;
    for (std::size_t i = 0; i < ext.size(); ++i) {
        char c = p[p.size() - ext.size() + i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c != ext[i]) return false;
    }
    return true;
}

std::string Lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

// ---- strict JSON helpers --------------------------------------------------
bool JsonDepthOk(std::span<const std::uint8_t> b, std::uint32_t max_depth) {
    std::uint32_t depth = 0; bool in_str = false, esc = false;
    for (std::uint8_t c : b) {
        if (in_str) { if (esc) esc = false; else if (c == '\\') esc = true; else if (c == '"') in_str = false; continue; }
        if (c == '"') in_str = true;
        else if (c == '{' || c == '[') { if (++depth > max_depth) return false; }
        else if ((c == '}' || c == ']') && depth > 0) --depth;
    }
    return true;
}

bool ExactKeys(const json& o, std::initializer_list<const char*> keys) {
    if (!o.is_object() || o.size() != keys.size()) return false;
    for (const char* k : keys) if (!o.contains(k)) return false;
    return true;
}

bool IsLowerHex64(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

Status ReadFileRef(const json& v, const char* path_key, const char* size_key, const char* hash_key,
                   std::string_view ext, const Limits& lim, FileRef& out, std::string* d) {
    const json& jp = v.at(path_key);
    const json& js = v.at(size_key);
    const json& jh = v.at(hash_key);
    if (!jp.is_string() || !js.is_number_unsigned() || !jh.is_string()) {
        SetDetail(d, std::string("wrong type in ") + path_key + "/" + size_key + "/" + hash_key);
        return Status::BadSchema;
    }
    out.path = jp.get<std::string>();
    out.size = js.get<std::uint64_t>();
    out.sha256 = jh.get<std::string>();
    if (Status s = ValidateRelativePath(out.path, lim, d); s != Status::Ok) return s;
    if (!HasExtension(out.path, ext)) { SetDetail(d, std::string(path_key) + " must end in " + std::string(ext)); return Status::BadPath; }
    if (!IsLowerHex64(out.sha256)) { SetDetail(d, std::string(hash_key) + " must be 64 lowercase hex chars"); return Status::BadSchema; }
    if (out.size == 0) { SetDetail(d, std::string(size_key) + " must be > 0"); return Status::BadSchema; }
    if (out.size > std::min(lim.max_file_bytes, kHardMaxFileBytes)) { SetDetail(d, std::string(size_key) + " exceeds max_file_bytes"); return Status::LimitExceeded; }
    return Status::Ok;
}

// ---- Win32 file helpers ---------------------------------------------------
#ifdef _WIN32
struct AlgHandle  { BCRYPT_ALG_HANDLE h = nullptr;  ~AlgHandle()  { if (h) BCryptCloseAlgorithmProvider(h, 0); } };
struct KeyHandle  { BCRYPT_KEY_HANDLE h = nullptr;  ~KeyHandle()  { if (h) BCryptDestroyKey(h); } };
struct FileHandle { HANDLE h = INVALID_HANDLE_VALUE; ~FileHandle() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); } };
std::wstring Widen(std::string_view ascii) { return std::wstring(ascii.begin(), ascii.end()); }

bool FinalPath(HANDLE h, std::wstring& out) {
    std::wstring buf(MAX_PATH, L'\0');
    DWORD n = GetFinalPathNameByHandleW(h, buf.data(), static_cast<DWORD>(buf.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (n == 0) return false;
    if (n >= buf.size()) {
        buf.resize(n + 1);
        n = GetFinalPathNameByHandleW(h, buf.data(), static_cast<DWORD>(buf.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (n == 0 || n >= buf.size()) return false;
    }
    buf.resize(n);
    out = std::move(buf);
    return true;
}

bool CanonicalRoot(const std::wstring& root, std::wstring& out) {
    FileHandle h;
    h.h = CreateFileW(root.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                      nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h.h == INVALID_HANDLE_VALUE || !FinalPath(h.h, out)) return false;
    while (out.size() > 3 && out.back() == L'\\') out.pop_back();
    return true;
}

bool PathHasPrefixNoCase(const std::wstring& path, const std::wstring& prefix) {
    return path.size() >= prefix.size() &&
           CompareStringOrdinal(path.c_str(), static_cast<int>(prefix.size()), prefix.c_str(),
                                static_cast<int>(prefix.size()), TRUE) == CSTR_EQUAL;
}

// Opens rel (validated) under root without following a final reparse point, requires the
// resolved location to stay inside the canonical root, requires a regular file, reads it
// completely while holding a share-read-only handle.
Status ReadFileInRoot(const std::wstring& root, std::string_view rel, std::uint64_t max_bytes,
                      const std::uint64_t* expected_size, const Limits& lim,
                      std::vector<std::uint8_t>& out, std::string* d) {
    out.clear();
    if (Status s = ValidateRelativePath(rel, lim, d); s != Status::Ok) return s;
    max_bytes = std::min(max_bytes, kHardMaxFileBytes);

    std::wstring canon;
    if (!CanonicalRoot(root, canon)) { SetDetail(d, "assets root not accessible"); return Status::IoError; }
    std::wstring full = canon + L"\\" + Widen(rel);
    std::replace(full.begin(), full.end(), L'/', L'\\');

    FileHandle f;
    f.h = CreateFileW(full.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                      FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (f.h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        SetDetail(d, "open failed: " + std::string(rel) + " (win32 " + std::to_string(e) + ")");
        return (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) ? Status::NotFound : Status::IoError;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(f.h, &info)) { SetDetail(d, "stat failed"); return Status::IoError; }
    if (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) {
        SetDetail(d, "reparse point or directory rejected: " + std::string(rel)); return Status::BadPath;
    }
    std::wstring resolved;
    if (!FinalPath(f.h, resolved) || !PathHasPrefixNoCase(resolved, canon + L"\\")) {
        SetDetail(d, "resolved outside assets root: " + std::string(rel)); return Status::BadPath;
    }
    const std::uint64_t size = (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    if (size > max_bytes) { SetDetail(d, "file larger than limit: " + std::string(rel)); return Status::LimitExceeded; }
    if (expected_size && size != *expected_size) { SetDetail(d, "size mismatch: " + std::string(rel)); return Status::SizeMismatch; }

    out.resize(static_cast<std::size_t>(size));
    std::size_t got = 0;
    while (got < out.size()) {
        DWORD want = static_cast<DWORD>(std::min<std::size_t>(out.size() - got, 1u << 20)), n = 0;
        if (!ReadFile(f.h, out.data() + got, want, &n, nullptr) || n == 0) {
            out.clear(); SetDetail(d, "read failed: " + std::string(rel)); return Status::IoError;
        }
        got += n;
    }
    return Status::Ok;
}
#else
struct FileHandle {
    int fd;
    ~FileHandle() { if (fd >= 0) close(fd); }
};

Status ReadFileInRoot(const std::wstring& root, std::string_view rel, std::uint64_t max_bytes,
    const std::uint64_t* expected_size, const Limits& lim, std::vector<std::uint8_t>& out, std::string* d) {
    out.clear();
    if (const auto s = ValidateRelativePath(rel, lim, d); s != Status::Ok) return s;
    constexpr int flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
    FileHandle file{open(std::filesystem::path(root).c_str(), flags | O_DIRECTORY)};
    if (file.fd < 0) return Status::IoError;
    for (;;) {
        const auto slash = rel.find('/');
        const auto next = openat(file.fd, std::string(rel.substr(0, slash)).c_str(),
            flags | (slash == std::string_view::npos ? 0 : O_DIRECTORY));
        if (next < 0) return errno == ENOENT ? Status::NotFound : Status::BadPath;
        close(file.fd);
        file.fd = next;
        if (slash == std::string_view::npos) break;
        rel.remove_prefix(slash + 1);
    }
    struct stat info{};
    if (fstat(file.fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 0) return Status::BadPath;
    const auto size = static_cast<std::uint64_t>(info.st_size);
    if (size > std::min(max_bytes, kHardMaxFileBytes)) return Status::LimitExceeded;
    if (expected_size && size != *expected_size) return Status::SizeMismatch;
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const auto received = read(file.fd, bytes.data() + offset, bytes.size() - offset);
        if (received < 0 && errno == EINTR) continue;
        if (received <= 0) return Status::IoError;
        offset += static_cast<std::size_t>(received);
    }
    unsigned char extra = 0;
    if (read(file.fd, &extra, 1) != 0) return Status::IoError;
    out = std::move(bytes);
    return Status::Ok;
}
#endif

}  // namespace

// ===========================================================================
const char* StatusName(Status s) noexcept {
    switch (s) {
        case Status::Ok: return "Ok";
        case Status::IoError: return "IoError";
        case Status::NotFound: return "NotFound";
        case Status::LimitExceeded: return "LimitExceeded";
        case Status::BadKey: return "BadKey";
        case Status::BadSignatureFormat: return "BadSignatureFormat";
        case Status::BadSignature: return "BadSignature";
        case Status::CryptoError: return "CryptoError";
        case Status::BadJson: return "BadJson";
        case Status::BadSchema: return "BadSchema";
        case Status::BadPath: return "BadPath";
        case Status::Rollback: return "Rollback";
        case Status::SizeMismatch: return "SizeMismatch";
        case Status::HashMismatch: return "HashMismatch";
    }
    return "Unknown";
}

Status Sha256(std::span<const std::uint8_t> data, std::array<std::uint8_t, kSha256Size>& out) {
#ifdef _WIN32
    AlgHandle alg;
    if (BCryptOpenAlgorithmProvider(&alg.h, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return Status::CryptoError;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptCreateHash(alg.h, &hash, nullptr, 0, nullptr, 0, 0) < 0) return Status::CryptoError;
    Status st = Status::Ok;
    for (std::size_t off = 0; off < data.size() && st == Status::Ok;) {
        ULONG n = static_cast<ULONG>(std::min<std::size_t>(data.size() - off, 1u << 24));
        if (BCryptHashData(hash, const_cast<PUCHAR>(data.data() + off), n, 0) < 0) st = Status::CryptoError;
        off += n;
    }
    if (st == Status::Ok && BCryptFinishHash(hash, out.data(), static_cast<ULONG>(out.size()), 0) < 0) st = Status::CryptoError;
    BCryptDestroyHash(hash);
    return st;
#else
    unsigned int size = 0;
    return EVP_Digest(data.data(), data.size(), out.data(), &size, EVP_sha256(), nullptr) == 1 &&
        size == out.size() ? Status::Ok : Status::CryptoError;
#endif
}

std::string ToHex(std::span<const std::uint8_t> bytes) {
    static const char* k = "0123456789abcdef";
    std::string s; s.reserve(bytes.size() * 2);
    for (std::uint8_t b : bytes) { s.push_back(k[b >> 4]); s.push_back(k[b & 15]); }
    return s;
}

Status VerifySignature(std::span<const std::uint8_t> pub_key, std::span<const std::uint8_t> data,
                       std::span<const std::uint8_t> signature) {
#ifdef _WIN32
    if (signature.size() != kSignatureSize) return Status::BadSignatureFormat;
    if (pub_key.size() != kPublicKeyBlobSize) return Status::BadKey;
    BCRYPT_ECCKEY_BLOB hdr{};
    std::memcpy(&hdr, pub_key.data(), sizeof(hdr));
    if (hdr.dwMagic != BCRYPT_ECDSA_PUBLIC_P256_MAGIC || hdr.cbKey != 32) return Status::BadKey;

    std::array<std::uint8_t, kSha256Size> digest{};
    if (Status s = Sha256(data, digest); s != Status::Ok) return s;

    AlgHandle alg; KeyHandle key;
    if (BCryptOpenAlgorithmProvider(&alg.h, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) < 0) return Status::CryptoError;
    if (BCryptImportKeyPair(alg.h, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key.h,
                            const_cast<PUCHAR>(pub_key.data()), static_cast<ULONG>(pub_key.size()), 0) < 0)
        return Status::BadKey;
    // Fail closed: anything but success is an invalid signature.
    if (BCryptVerifySignature(key.h, nullptr, digest.data(), static_cast<ULONG>(digest.size()),
                              const_cast<PUCHAR>(signature.data()), static_cast<ULONG>(signature.size()), 0) < 0)
        return Status::BadSignature;
    return Status::Ok;
#else
    return unity::devlink::verifyP256(pub_key, data, signature);
#endif
}

Status ValidateRelativePath(std::string_view p, const Limits& lim, std::string* d) {
    auto bad = [&](const char* why) { SetDetail(d, std::string("bad path (") + why + ")"); return Status::BadPath; };
    if (p.empty()) return bad("empty");
    if (p.size() > lim.max_path_length) return bad("too long");
    std::size_t start = 0, segs = 0;
    for (std::size_t i = 0; i <= p.size(); ++i) {
        if (i < p.size() && p[i] != '/') {
            char c = p[i];
            if (!(IsAlnum(c) || c == '_' || c == '-' || c == '.')) return bad("illegal character");
            continue;
        }
        std::string_view seg = p.substr(start, i - start);
        if (seg.empty()) return bad("empty segment");
        if (seg.front() == '.' || seg.back() == '.') return bad("leading/trailing dot");
        if (seg.find("..") != std::string_view::npos) return bad("double dot");
        if (IsReservedDeviceName(seg)) return bad("reserved device name");
        if (++segs > lim.max_path_segments) return bad("too many segments");
        start = i + 1;
    }
    return Status::Ok;
}

Status ParseManifest(std::span<const std::uint8_t> bytes, const Limits& lim, Manifest& out, std::string* d) {
    auto fail = [&](Status s, std::string why) { SetDetail(d, std::move(why)); return s; };
    if (bytes.empty()) return fail(Status::BadJson, "empty manifest");
    if (bytes.size() > lim.max_manifest_bytes) return fail(Status::LimitExceeded, "manifest too large");
    if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) return fail(Status::BadJson, "BOM not allowed");
    if (!JsonDepthOk(bytes, lim.max_json_depth)) return fail(Status::BadJson, "nesting too deep");

    try {
        std::vector<std::set<std::string>> key_stack;
        bool duplicate = false;
        json::parser_callback_t cb = [&](int, json::parse_event_t ev, json& parsed) {
            if (ev == json::parse_event_t::object_start) key_stack.emplace_back();
            else if (ev == json::parse_event_t::object_end) { if (!key_stack.empty()) key_stack.pop_back(); }
            else if (ev == json::parse_event_t::key && !key_stack.empty())
                if (!key_stack.back().insert(parsed.get_ref<std::string&>()).second) duplicate = true;
            return true;
        };
        const char* b = reinterpret_cast<const char*>(bytes.data());
        json root = json::parse(b, b + bytes.size(), cb, /*allow_exceptions=*/false, /*ignore_comments=*/false);
        if (root.is_discarded()) return fail(Status::BadJson, "syntax error");
        if (duplicate) return fail(Status::BadJson, "duplicate key");

        if (!ExactKeys(root, {"schema_version", "manifest_version", "vehicles"})) return fail(Status::BadSchema, "top-level keys mismatch");
        if (!root["schema_version"].is_number_unsigned() || root["schema_version"].get<std::uint64_t>() != kSchemaVersion)
            return fail(Status::BadSchema, "unsupported schema_version");
        if (!root["manifest_version"].is_number_unsigned()) return fail(Status::BadSchema, "manifest_version must be an unsigned integer");
        const json& vs = root["vehicles"];
        if (!vs.is_array()) return fail(Status::BadSchema, "vehicles must be an array");
        if (vs.size() > lim.max_vehicles) return fail(Status::LimitExceeded, "too many vehicles");

        Manifest m;
        m.schema_version = kSchemaVersion;
        m.manifest_version = root["manifest_version"].get<std::uint64_t>();
        std::set<std::string> ids, paths;
        std::uint64_t total = 0;
        for (const json& v : vs) {
            if (!ExactKeys(v, {"asset_id", "base_model", "dff", "dff_size", "dff_sha256", "txd", "txd_size", "txd_sha256"}))
                return fail(Status::BadSchema, "vehicle keys mismatch");
            VehicleAsset a;
            if (!v["asset_id"].is_string()) return fail(Status::BadSchema, "asset_id must be a string");
            a.asset_id = v["asset_id"].get<std::string>();
            if (!unity::valid_asset_id(a.asset_id)) return fail(Status::BadSchema, "invalid asset_id");
            if (!v["base_model"].is_number_unsigned()) return fail(Status::BadSchema, "base_model must be an unsigned integer");
            std::uint64_t bm = v["base_model"].get<std::uint64_t>();
            if (bm < 400 || bm > 611) return fail(Status::BadSchema, "base_model outside 400..611");
            a.base_model = static_cast<std::uint32_t>(bm);
            if (Status s = ReadFileRef(v, "dff", "dff_size", "dff_sha256", ".dff", lim, a.dff, d); s != Status::Ok) return s;
            if (Status s = ReadFileRef(v, "txd", "txd_size", "txd_sha256", ".txd", lim, a.txd, d); s != Status::Ok) return s;
            if (!ids.insert(a.asset_id).second) return fail(Status::BadSchema, "duplicate asset_id");
            if (!paths.insert(Lower(a.dff.path)).second || !paths.insert(Lower(a.txd.path)).second)
                return fail(Status::BadSchema, "duplicate file path");
            total += a.dff.size + a.txd.size;
            if (total > lim.max_total_bytes) return fail(Status::LimitExceeded, "total declared size exceeds max_total_bytes");
            m.vehicles.push_back(std::move(a));
        }
        out = std::move(m);
        return Status::Ok;
    } catch (...) {
        return fail(Status::BadSchema, "unexpected exception while parsing");
    }
}

Status VerifyManifest(std::span<const std::uint8_t> manifest_bytes, std::span<const std::uint8_t> signature,
                      std::span<const std::uint8_t> pub_key, const Limits& lim, Manifest& out, std::string* d) {
    if (manifest_bytes.size() > lim.max_manifest_bytes) { SetDetail(d, "manifest too large"); return Status::LimitExceeded; }
    if (Status s = VerifySignature(pub_key, manifest_bytes, signature); s != Status::Ok) { SetDetail(d, "signature check failed"); return s; }
    Manifest m;
    if (Status s = ParseManifest(manifest_bytes, lim, m, d); s != Status::Ok) return s;
    if (m.manifest_version < lim.min_manifest_version) { SetDetail(d, "manifest_version below minimum"); return Status::Rollback; }
    out = std::move(m);
    return Status::Ok;
}

namespace {
Status ReadManifestPair(const std::wstring& root, const Limits& lim,
                         std::vector<std::uint8_t>& mf, std::vector<std::uint8_t>& sig, std::string* d) {
    if (Status s = ReadFileInRoot(root, "manifest.json", lim.max_manifest_bytes, nullptr, lim, mf, d); s != Status::Ok) return s;
    Status s = ReadFileInRoot(root, "manifest.sig", kSignatureSize, nullptr, lim, sig, d);
    if (s == Status::LimitExceeded) { SetDetail(d, "manifest.sig must be exactly 64 bytes"); return Status::BadSignatureFormat; }
    return s;
}
}

Status VerifyManifestFile(const std::wstring& root, std::span<const std::uint8_t> pub_key, const Limits& lim,
                          Manifest& out, std::string* d) {
    std::vector<std::uint8_t> mf, sig;
    if (Status s = ReadManifestPair(root, lim, mf, sig, d); s != Status::Ok) return s;
    return VerifyManifest(mf, sig, pub_key, lim, out, d);
}

Status VerifyManifestFileWithDigest(const std::wstring& root, std::span<const std::uint8_t> pub_key,
                                    const Limits& lim, Manifest& out,
                                    std::array<std::uint8_t, kSha256Size>& digest, std::string* d) {
    std::vector<std::uint8_t> mf, sig;
    if (Status s = ReadManifestPair(root, lim, mf, sig, d); s != Status::Ok) return s;
    Manifest verified;
    if (Status s = VerifyManifest(mf, sig, pub_key, lim, verified, d); s != Status::Ok) return s;
    std::array<std::uint8_t, kSha256Size> actual{};
    if (Status s = Sha256(mf, actual); s != Status::Ok) { SetDetail(d, "manifest digest failed"); return s; }
    out = std::move(verified);
    digest = actual;
    return Status::Ok;
}

Status LoadVerifiedFile(const std::wstring& root, const FileRef& f, const Limits& lim,
                        std::vector<std::uint8_t>& out, std::string* d) {
    if (Status s = ReadFileInRoot(root, f.path, std::min(lim.max_file_bytes, kHardMaxFileBytes), &f.size, lim, out, d); s != Status::Ok) return s;
    std::array<std::uint8_t, kSha256Size> digest{};
    Status s = Sha256(out, digest);
    if (s == Status::Ok && ToHex(digest) != f.sha256) { SetDetail(d, "sha256 mismatch: " + f.path); s = Status::HashMismatch; }
    if (s != Status::Ok) out.clear();
    return s;
}

Status VerifyAllFiles(const std::wstring& root, const Manifest& m, const Limits& lim, std::string* d) {
    std::vector<std::uint8_t> tmp;
    for (const VehicleAsset& v : m.vehicles)
        for (const FileRef* f : {&v.dff, &v.txd})
            if (Status s = LoadVerifiedFile(root, *f, lim, tmp, d); s != Status::Ok) {
                if (d) *d += " [asset_id=" + v.asset_id + "]";
                return s;
            }
    return Status::Ok;
}

}  // namespace uc::security
