#include "asset_package.h"
#include <map>
#include <set>
#include <limits>

namespace uc::release {
namespace {
using nlohmann::json;

const char* name(PackageOperation op) {
    switch (op) {
    case PackageOperation::Inspect: return "inspect";
    case PackageOperation::List: return "list";
    case PackageOperation::Compare: return "compare";
    case PackageOperation::Record: return "record";
    case PackageOperation::Initialize: return "initialize";
    case PackageOperation::Recover: return "recover";
    }
    return "unknown";
}

const char* statusName(RevisionStatus status) {
    switch (status) {
    case RevisionStatus::Ok: return "Verified";
    case RevisionStatus::Recorded: return "Recorded";
    case RevisionStatus::AlreadyRecorded: return "AlreadyRecorded";
    case RevisionStatus::StateMissing: return "StateMissing";
    case RevisionStatus::StateCorrupt: return "StateCorrupt";
    case RevisionStatus::StatePolicyMismatch: return "StatePolicyMismatch";
    case RevisionStatus::StateBusy: return "StateBusy";
    case RevisionStatus::StateIoError: return "StateIoError";
    case RevisionStatus::UnsafeLocation: return "UnsafeLocation";
    case RevisionStatus::InvalidPolicy: return "InvalidPolicy";
    case RevisionStatus::VerificationFailed: return "VerificationFailed";
    case RevisionStatus::InvalidRevision: return "InvalidRevision";
    case RevisionStatus::RevisionConflict: return "RevisionConflict";
    case RevisionStatus::AlreadyInitialized: return "AlreadyInitialized";
    case RevisionStatus::RecoveryRequired: return "RecoveryRequired";
    case RevisionStatus::RecoveryDenied: return "RecoveryDenied";
    case RevisionStatus::CommitUncertain: return "CommitUncertain";
    }
    return "Unknown";
}

const char* stageName(RevisionResult::Stage stage) {
    switch (stage) {
    case RevisionResult::Stage::Manifest: return "Manifest";
    case RevisionResult::Stage::Assets: return "Assets";
    case RevisionResult::Stage::Commit: return "Commit";
    default: return "State";
    }
}

int exitCode(RevisionStatus status) {
    switch (status) {
    case RevisionStatus::Ok: case RevisionStatus::Recorded: case RevisionStatus::AlreadyRecorded: return 0;
    case RevisionStatus::VerificationFailed: case RevisionStatus::InvalidRevision: case RevisionStatus::RevisionConflict: return 3;
    case RevisionStatus::StateIoError: case RevisionStatus::StateBusy: case RevisionStatus::CommitUncertain: return 5;
    default: return 4;
    }
}

template<std::size_t N>
bool hex(const json& value, std::array<std::uint8_t, N>& out) {
    if (!value.is_string()) return false;
    const auto& text = value.get_ref<const std::string&>();
    if (text.size() != 2 * N) return false;
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    for (std::size_t i = 0; i < N; ++i) {
        const int high = digit(text[i * 2]), low = digit(text[i * 2 + 1]);
        if (high < 0 || low < 0) return false;
        out[i] = static_cast<std::uint8_t>(high * 16 + low);
    }
    return true;
}

bool checkpoint(const json& revision, const json& digest, Checkpoint& out) {
    if (!revision.is_number_unsigned()) return false;
    const auto n = revision.get<std::uint64_t>();
    if (!n || n > UINT32_MAX || !hex(digest, out.manifestDigest)) return false;
    out.revision = static_cast<std::uint32_t>(n);
    return true;
}

struct PolicyInput {
    TrustedPolicy policy;
    bool initialize{};
    std::optional<RevisionRecord> recovery;
};

bool parsePolicy(const std::string& bytes, PolicyInput& out) {
    // Fixed small schema, reject duplicate keys before accepting parsed data.
    bool duplicate = false, tooDeep = false;
    std::vector<std::set<std::string>> keys;
    const auto callback = [&](int depth, json::parse_event_t event, json& value) {
        if (depth > 4) { tooDeep = true; return false; }
        if (event == json::parse_event_t::object_start) keys.emplace_back();
        if (event == json::parse_event_t::object_end && !keys.empty()) keys.pop_back();
        if (event == json::parse_event_t::key && !keys.empty() && !keys.back().insert(value.get<std::string>()).second) duplicate = true;
        return true;
    };
    if (bytes.starts_with("\xEF\xBB\xBF") || bytes.find('\0') != std::string::npos) return false;
    const auto doc = json::parse(bytes, callback, false);
    if (duplicate || tooDeep || !doc.is_object() || doc.size() != 7) return false;
    for (const char* field : {"schema_version", "catalog_id", "public_key", "authority_revision", "authority_manifest_sha256", "authorize_initialize", "recovery_checkpoint"})
        if (!doc.contains(field)) return false;
    if (!doc["schema_version"].is_number_unsigned() || doc["schema_version"] != 1 ||
        !hex(doc["catalog_id"], out.policy.catalog) || !hex(doc["public_key"], out.policy.publicKey) ||
        !checkpoint(doc["authority_revision"], doc["authority_manifest_sha256"], out.policy.authority) ||
        !doc["authorize_initialize"].is_boolean()) return false;
    out.initialize = doc["authorize_initialize"].get<bool>();
    const auto& recovery = doc["recovery_checkpoint"];
    if (!recovery.is_null()) {
        RevisionRecord last;
        if (!recovery.is_object() || recovery.size() != 2 || !recovery.contains("revision") || !recovery.contains("manifest_sha256") ||
            !checkpoint(recovery["revision"], recovery["manifest_sha256"], last.checkpoint)) return false;
        last.catalog = out.policy.catalog;
        if (security::Sha256(out.policy.publicKey, last.keyDigest) != security::Status::Ok) return false;
        out.recovery = last;
    }
    return true;
}

std::string boundedDetail(std::string_view detail) {
    std::string result;
    for (char c : detail.substr(0, 256)) result += c >= 32 && c <= 126 ? c : '?';
    return result;
}

PackageResult report(PackageOperation op, const RevisionResult& result, const char* phase = nullptr) {
    const auto code = exitCode(result.status);
    json diagnostic = {{"schema_version", 1}, {"operation", name(op)}, {"status", statusName(result.status)},
        {"phase", phase ? phase : stageName(result.stage)}, {"exit_code", code},
        {"verifier_status", security::StatusName(result.verification)}};
    if (result.effectiveFloor) diagnostic["effective_floor"] = result.effectiveFloor;
    if (result.record) {
        diagnostic["catalog_id"] = security::ToHex(result.record->catalog);
        diagnostic["accepted_revision"] = result.record->checkpoint.revision;
        diagnostic["accepted_manifest_sha256"] = security::ToHex(result.record->checkpoint.manifestDigest);
    }
    if (!result.detail.empty()) diagnostic["detail"] = boundedDetail(result.detail);
    return {code, std::move(diagnostic)};
}

json entry(const security::VehicleAsset& asset) {
    return {{"asset_id", asset.asset_id}, {"base_model", asset.base_model},
        {"dff", asset.dff.path}, {"dff_size", asset.dff.size}, {"dff_sha256", asset.dff.sha256},
        {"txd", asset.txd.path}, {"txd_size", asset.txd.size}, {"txd_sha256", asset.txd.sha256}};
}

void metadata(json& out, const PackageInspection& inspection) {
    out["manifest_revision"] = inspection.manifest->manifest_version;
    out["manifest_sha256"] = security::ToHex(inspection.digest);
    out["asset_count"] = inspection.manifest->vehicles.size();
}

json compare(const security::Manifest& first, const security::Manifest& second) {
    std::map<std::string, json> a, b;
    for (const auto& asset : first.vehicles) a.emplace(asset.asset_id, entry(asset));
    for (const auto& asset : second.vehicles) b.emplace(asset.asset_id, entry(asset));
    json result = {{"added", json::array()}, {"removed", json::array()}, {"changed", json::array()}};
    for (const auto& [id, value] : a) {
        const auto found = b.find(id);
        if (found == b.end()) result["removed"].push_back(id);
        else if (found->second != value) result["changed"].push_back(id);
    }
    for (const auto& [id, value] : b) if (!a.contains(id)) result["added"].push_back(id);
    return result;
}
}

PackageResult administerPackage(PackageOperation op, const std::filesystem::path& policyRoot,
    const std::filesystem::path& stateRoot, std::span<const std::filesystem::path> packages) {
    if (packages.size() != (op == PackageOperation::Compare ? 2u : 1u)) return {2, {{"schema_version", 1}, {"status", "UsageError"}, {"exit_code", 2}}};
    try {
        std::string bytes;
        const auto loaded = ReadDevelopmentPolicy(policyRoot, stateRoot, packages, bytes);
        if (loaded != RevisionStatus::Ok) return report(op, {loaded}, "Policy");
        PolicyInput input;
        if (!parsePolicy(bytes, input)) return report(op, {RevisionStatus::InvalidPolicy}, "Policy");
        const ManifestRevisionStore store(stateRoot, input.policy);
        if (op == PackageOperation::Record) return report(op, store.record(packages.front()));
        if (op == PackageOperation::Initialize)
            return input.initialize ? report(op, store.initialize(packages.front())) : report(op, {RevisionStatus::RecoveryDenied}, "Policy");
        if (op == PackageOperation::Recover)
            return input.recovery ? report(op, store.recover(packages.front(), *input.recovery)) : report(op, {RevisionStatus::RecoveryDenied}, "Policy");

        const auto first = store.inspect(packages.front());
        auto result = report(op, first.result);
        if (result.exitCode) return result;
        metadata(result.diagnostic, first);
        if (op == PackageOperation::List) {
            result.diagnostic["assets"] = json::array();
            for (const auto& asset : first.manifest->vehicles) result.diagnostic["assets"].push_back(entry(asset));
        }
        if (op == PackageOperation::Compare) {
            const auto second = store.inspect(packages[1]);
            if (second.result.status != RevisionStatus::Ok) return report(op, second.result);
            if (first.result.record != second.result.record || first.result.effectiveFloor != second.result.effectiveFloor)
                return report(op, {RevisionStatus::StateBusy});
            if (first.manifest->manifest_version == second.manifest->manifest_version && first.digest != second.digest)
                return report(op, {RevisionStatus::RevisionConflict, security::Status::Ok, first.result.record, first.result.effectiveFloor, RevisionResult::Stage::Manifest});
            metadata(result.diagnostic["compared"], second);
            result.diagnostic["changes"] = compare(*first.manifest, *second.manifest);
        }
        return result;
    } catch (...) { return report(op, {RevisionStatus::StateIoError}); }
}
}
