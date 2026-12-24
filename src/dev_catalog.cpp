#include "dev_catalog.h"
#include "asset_id.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <set>
#include <sstream>

namespace unity::integration {
namespace {
using uc::security::Status;
using Bytes = std::span<const std::uint8_t>;
using nlohmann::json;
static_assert(static_cast<std::size_t>(Outcome::Capacity) == 8, "Workload::outcomes covers every Outcome");

Status fail(std::string* d, Status s, const char* why) { if (d) *d = why; return s; }
std::string lower(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}
bool exactKeys(const json& o, std::initializer_list<const char*> keys) {
    if (!o.is_object() || o.size() != keys.size()) return false;
    for (const char* k : keys) if (!o.contains(k)) return false;
    return true;
}
bool lowerHex64(const std::string& s) {
    return s.size() == 64 && std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}
// Byte-level nesting bound before any DOM is built (strings are skipped).
bool depthOk(Bytes b, std::uint32_t maxDepth) {
    std::uint32_t depth = 0;
    bool inString = false, escape = false;
    for (const auto c : b) {
        if (inString) {
            if (escape) escape = false;
            else if (c == '\\') escape = true;
            else if (c == '"') inString = false;
        } else if (c == '"') inString = true;
        else if (c == '{' || c == '[') { if (++depth > maxDepth) return false; }
        else if ((c == '}' || c == ']') && depth) --depth;
    }
    return true;
}
Status fileRef(const json& v, const char* pathKey, const char* sizeKey, const char* hashKey, std::string_view ext,
    const uc::security::Limits& limits, uc::security::FileRef& out, std::string* d) {
    const json& jp = v.at(pathKey);
    const json& js = v.at(sizeKey);
    const json& jh = v.at(hashKey);
    if (!jp.is_string() || !js.is_number_unsigned() || !jh.is_string()) return fail(d, Status::BadSchema, "wrong file reference type");
    out.path = jp.get<std::string>();
    out.size = js.get<std::uint64_t>();
    out.sha256 = jh.get<std::string>();
    if (const auto s = uc::security::ValidateRelativePath(out.path, limits, d); s != Status::Ok) return s;
    const auto name = lower(out.path);
    if (name.size() <= ext.size() || name.compare(name.size() - ext.size(), ext.size(), ext) != 0)
        return fail(d, Status::BadPath, "file path has the wrong extension");
    if (!lowerHex64(out.sha256)) return fail(d, Status::BadSchema, "sha256 must be 64 lowercase hex chars");
    if (!out.size) return fail(d, Status::BadSchema, "size must be > 0");
    if (out.size > std::min(limits.max_file_bytes, uc::security::kHardMaxFileBytes))
        return fail(d, Status::LimitExceeded, "size exceeds max_file_bytes");
    return Status::Ok;
}

// Schema 1: the unchanged production parser, mapped to vehicle entries.
Status parseV1(Bytes bytes, const CatalogLimits& limits, DevCatalog& out, std::string* d) {
    auto lim = limits.file;
    lim.max_vehicles = limits.maxVehicles;
    uc::security::Manifest m;
    if (const auto s = uc::security::ParseManifest(bytes, lim, m, d); s != Status::Ok) return s;
    DevCatalog c;
    c.schema_version = catalogSchemaV1;
    c.manifest_version = m.manifest_version;
    for (auto& v : m.vehicles)
        c.entries.push_back({std::move(v.asset_id), AssetKind::Vehicle, v.base_model, std::move(v.dff), std::move(v.txd)});
    out = std::move(c);
    return Status::Ok;
}

Status parseV2(const json& root, const CatalogLimits& limits, DevCatalog& out, std::string* d) {
    if (!exactKeys(root, {"schema_version", "manifest_version", "assets"})) return fail(d, Status::BadSchema, "top-level keys mismatch");
    if (!root["manifest_version"].is_number_unsigned()) return fail(d, Status::BadSchema, "manifest_version must be an unsigned integer");
    const json& list = root["assets"];
    if (!list.is_array() || list.empty()) return fail(d, Status::BadSchema, "assets must be a non-empty array");
    if (list.size() > static_cast<std::size_t>(limits.maxVehicles) + limits.maxWeapons)
        return fail(d, Status::LimitExceeded, "too many assets");
    DevCatalog c;
    c.schema_version = catalogSchemaV2;
    c.manifest_version = root["manifest_version"].get<std::uint64_t>();
    std::set<std::string> ids, paths;
    std::uint64_t total = 0;
    std::uint32_t vehicles = 0, weapons = 0;
    for (const json& v : list) {
        if (!exactKeys(v, {"asset_id", "kind", "base_model", "dff", "dff_size", "dff_sha256", "txd", "txd_size", "txd_sha256"}))
            return fail(d, Status::BadSchema, "asset keys mismatch");
        CatalogEntry e;
        if (!v["asset_id"].is_string()) return fail(d, Status::BadSchema, "asset_id must be a string");
        e.asset_id = v["asset_id"].get<std::string>();
        if (!unity::valid_asset_id(e.asset_id)) return fail(d, Status::BadSchema, "invalid asset_id");
        if (!v["kind"].is_string()) return fail(d, Status::BadSchema, "kind must be a string");
        const auto kind = v["kind"].get<std::string>();
        if (kind == "vehicle") e.kind = AssetKind::Vehicle;
        else if (kind == "weapon") e.kind = AssetKind::Weapon;
        else return fail(d, Status::BadSchema, "unsupported kind");
        if (!v["base_model"].is_number_unsigned()) return fail(d, Status::BadSchema, "base_model must be an unsigned integer");
        const auto model = v["base_model"].get<std::uint64_t>();
        const bool vehicle = e.kind == AssetKind::Vehicle;
        if (vehicle ? (model < minVehicleModel || model > maxVehicleModel) : (model < minWeaponModel || model > maxWeaponModel))
            return fail(d, Status::BadSchema, "base_model outside the range of its kind");
        e.base_model = static_cast<std::uint32_t>(model);
        if (vehicle ? ++vehicles > limits.maxVehicles : ++weapons > limits.maxWeapons)
            return fail(d, Status::LimitExceeded, "too many assets of one kind");
        if (const auto s = fileRef(v, "dff", "dff_size", "dff_sha256", ".dff", limits.file, e.dff, d); s != Status::Ok) return s;
        if (const auto s = fileRef(v, "txd", "txd_size", "txd_sha256", ".txd", limits.file, e.txd, d); s != Status::Ok) return s;
        if (!ids.insert(e.asset_id).second) return fail(d, Status::BadSchema, "duplicate asset_id");
        if (!paths.insert(lower(e.dff.path)).second || !paths.insert(lower(e.txd.path)).second)
            return fail(d, Status::BadSchema, "duplicate file path");
        total += e.dff.size + e.txd.size;
        if (total > limits.file.max_total_bytes) return fail(d, Status::LimitExceeded, "total declared size exceeds max_total_bytes");
        c.entries.push_back(std::move(e));
    }
    out = std::move(c);
    return Status::Ok;
}
bool wellFormedKey(Bytes key) {
    return key.size() == uc::security::kPublicKeyBlobSize;
}
bool sameKey(Bytes a, Bytes b) { return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin()); }
}

CatalogLimits CatalogLimits::development() noexcept {
    CatalogLimits l;
    l.file.max_manifest_bytes = 256u << 10;
    l.file.max_file_bytes = 8ull << 20;
    l.file.max_total_bytes = 128ull << 20;
    l.file.max_json_depth = 4;
    return l;
}

std::size_t DevCatalog::count(AssetKind kind) const noexcept {
    return static_cast<std::size_t>(std::count_if(entries.begin(), entries.end(), [&](const auto& e) { return e.kind == kind; }));
}

Status parseCatalog(Bytes bytes, const CatalogLimits& limits, DevCatalog& out, std::string* d) noexcept {
    try {
        // Branch only on a well-formed, bounded document declaring schema 2. Everything
        // else goes to the production schema-1 parser, which keeps its own accept/reject
        // decisions (size, BOM, depth, syntax, duplicate keys, schema) unchanged.
        const bool bounded = !bytes.empty() && bytes.size() <= limits.file.max_manifest_bytes &&
            !(bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) &&
            depthOk(bytes, limits.file.max_json_depth);
        if (bounded) {
            std::vector<std::set<std::string>> keys;
            bool duplicate = false;
            json::parser_callback_t callback = [&](int, json::parse_event_t event, json& parsed) {
                if (event == json::parse_event_t::object_start) keys.emplace_back();
                else if (event == json::parse_event_t::object_end) { if (!keys.empty()) keys.pop_back(); }
                else if (event == json::parse_event_t::key && !keys.empty() &&
                    !keys.back().insert(parsed.get_ref<std::string&>()).second) duplicate = true;
                return true;
            };
            const auto* text = reinterpret_cast<const char*>(bytes.data());
            const json root = json::parse(text, text + bytes.size(), callback, false, false);
            if (!root.is_discarded() && root.is_object() && root.contains("schema_version") &&
                root["schema_version"].is_number_unsigned() && root["schema_version"].get<std::uint64_t>() == catalogSchemaV2) {
                if (duplicate) return fail(d, Status::BadJson, "duplicate key");
                return parseV2(root, limits, out, d);
            }
        }
        return parseV1(bytes, limits, out, d);
    } catch (...) {
        return fail(d, Status::BadSchema, "unexpected exception while parsing");
    }
}

Status verifyCatalog(Bytes bytes, Bytes signature, Bytes publicKey, const CatalogLimits& limits, DevCatalog& out,
    std::string* d) noexcept {
    if (bytes.size() > limits.file.max_manifest_bytes) return fail(d, Status::LimitExceeded, "manifest too large");
    if (const auto s = uc::security::VerifySignature(publicKey, bytes, signature); s != Status::Ok)
        return fail(d, s, "signature check failed");
    DevCatalog c;
    if (const auto s = parseCatalog(bytes, limits, c, d); s != Status::Ok) return s;
    if (c.manifest_version < limits.file.min_manifest_version) return fail(d, Status::Rollback, "manifest_version below minimum");
    out = std::move(c);
    return Status::Ok;
}

std::vector<CatalogAsset> catalogAssets(const DevCatalog& catalog, std::uint32_t revision) {
    std::vector<CatalogAsset> result;
    result.reserve(catalog.entries.size());
    for (const auto& e : catalog.entries) result.push_back({e.asset_id, revision, e.kind, e.base_model});
    return result;
}

const char* checkDevTrust(const DevTrust& trust, std::span<const std::span<const std::uint8_t>> productionKeys) noexcept {
    if (!wellFormedKey(trust.catalogKey)) return "catalog_key_invalid";
    if (!wellFormedKey(trust.sessionKey)) return "session_key_invalid";
    if (sameKey(trust.catalogKey, trust.sessionKey)) return "keys_not_separated";
    for (const auto& p : productionKeys)
        if (sameKey(p, trust.catalogKey) || sameKey(p, trust.sessionKey)) return "production_key_in_development";
    return nullptr;
}

void Workload::record(const NativePlan& plan) noexcept {
    ++plans;
    peakAssignments = std::max(peakAssignments, plan.count);
    for (std::size_t k = 0; k < kindCount; ++k)
        peakCustom[k] = std::max(peakCustom[k], plan.custom(static_cast<AssetKind>(k)));
    for (std::size_t i = 0; i < plan.count; ++i) ++outcomes[static_cast<std::size_t>(plan.entries[i].outcome)];
}

std::string Workload::report() const {
    std::ostringstream o;
    o << "plans=" << plans << " peak_assignments=" << peakAssignments
      << " peak_custom_vehicle=" << peakCustom[0] << " peak_custom_weapon=" << peakCustom[1];
    for (std::size_t i = 0; i < outcomes.size(); ++i) o << ' ' << toString(static_cast<Outcome>(i)) << '=' << outcomes[i];
    return o.str();
}
}
