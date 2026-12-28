#pragma once
#include "asset_security.h"
#include "assignment_events.h"
#include <optional>
#include <span>

// Server assignment -> native binding plan (development integration, harness only).
//
// Consumes the atomic session snapshot that the accepted assignment coordinator
// publishes through the v2 asset protocol adapter, and turns it into the binding
// plan the native cosmetic sessions understand: per asset kind (vehicle, weapon)
// at most two custom subjects (native slots A and B), every other subject stock.
//
// Transport-independent and identity-independent: the authenticated visibility
// gate (AssetSession::visible) and the server-entity -> local-entity binding (D2)
// are injected. Every entity that is not visible, unknown, mismatched, ambiguous or
// over capacity is planned as stock; nothing here can make a stock entity custom
// without an accepted, visible assignment of a verified catalog asset.
namespace unity::integration {

enum class AssetKind : std::uint8_t { Vehicle, Weapon };

// One verified catalog asset. `version` is the catalog revision the coordinator
// accepted it with; `baseModel` is the stock model the asset replaces visually.
struct CatalogAsset {
    std::string_view id;
    std::uint32_t version{};
    AssetKind kind{AssetKind::Vehicle};
    std::uint32_t baseModel{};
};

// What the identity binding (D2) knows about the local game entity of a server
// entity: its local handle, its kind and its current stock model.
struct LocalSubject {
    std::uint32_t handle{};
    AssetKind kind{AssetKind::Vehicle};
    std::uint32_t model{};
    std::uint64_t lifetime{};
    std::uint64_t heldObject{};
};
struct SubjectResolver {
    virtual ~SubjectResolver() = default;
    // Empty when the server entity has no bound local entity (unknown, despawned, not streamed).
    virtual std::optional<LocalSubject> resolve(offline::EntityIdentity entity) const noexcept = 0;
};
struct VisibilityGate {
    virtual ~VisibilityGate() = default;
    // The authenticated session's visibility (Ready, reconciled, not suppressed).
    virtual bool visible(offline::EntityIdentity entity) const noexcept = 0;
};

// Native sessions bind exactly two custom subjects per kind plus a stock reference.
inline constexpr std::size_t slotsPerKind = 2;
inline constexpr std::size_t kindCount = 2;

enum class Outcome : std::uint8_t {
    Custom,           // bound to a native slot
    NotVisible,       // session not Ready, reconciling, suppressed or closed
    UnknownAsset,     // not in the verified catalog (or not a supported kind)
    WrongVersion,     // catalog revision mismatch
    Unresolved,       // no local entity bound to this server entity
    KindMismatch,     // vehicle asset on a ped weapon or the reverse
    ModelMismatch,    // the local entity's stock model is not the asset's base model
    DuplicateSubject, // two server entities resolve to the same local entity: both stock
    Capacity,         // more than slotsPerKind custom subjects of this kind
};
const char* toString(Outcome outcome) noexcept;

struct PlanEntry {
    offline::EntityIdentity entity{};
    Outcome outcome{Outcome::NotVisible};
    std::uint32_t handle{};
    AssetKind kind{AssetKind::Vehicle};
    std::uint8_t slot{};      // 1 or 2 when Custom, 0 otherwise
    std::size_t asset{};      // catalog index when the asset is known
    std::uint64_t lifetime{};
    std::uint64_t heldObject{};
};
struct SlotBinding {
    std::uint32_t handle{};   // 0: slot unused
    std::size_t asset{};
    offline::EntityIdentity entity{};
    std::uint64_t lifetime{};
    std::uint64_t heldObject{};
};
struct NativePlan {
    offline::SessionId session{};
    std::uint64_t revision{}; // bridge revision the plan was computed from
    std::size_t count{};
    std::array<PlanEntry, offline::AssetAssignments::maxAssignmentsPerSession> entries{};
    std::array<std::array<SlotBinding, slotsPerKind>, kindCount> slots{};
    std::size_t custom(AssetKind kind) const noexcept;
};

// The vehicle entries of a verified manifest (base model 400..611) as catalog
// assets of one revision. Ids view the manifest, which must outlive the result.
// Weapons are not representable in the signed production manifest (WB-1).
std::vector<CatalogAsset> vehicleCatalog(const uc::security::Manifest& manifest, std::uint32_t revision);

// Mock-consumer replacement for the adapter: keeps the latest accepted snapshot.
// The owner serializes calls (same contract as IMockAssignmentConsumer).
class NativeAssignmentBridge final : public offline::IMockAssignmentConsumer {
public:
    // Copies a verified catalog once. Refused when empty, too large, duplicated or already set.
    bool setCatalog(std::span<const CatalogAsset> catalog) noexcept;
    bool matches(std::string_view id, AssetKind kind, std::uint32_t version) const noexcept;
    bool publish(const offline::SessionSnapshot& snapshot) noexcept override;
    // Increments on every accepted publish; the runtime owner re-plans when it changes.
    std::uint64_t revision() const noexcept { return revision_; }
    NativePlan plan(const VisibilityGate& gate, const SubjectResolver& resolver) const noexcept;
    const char* assetId(std::size_t index) const noexcept;
private:
    struct Asset {
        std::array<char, unity::max_asset_id_length + 1> id{};
        std::uint32_t version{};
        AssetKind kind{};
        std::uint32_t baseModel{};
    };
    std::optional<std::size_t> find(std::string_view id) const noexcept;
    std::array<Asset, offline::AssetAssignments::maxAssets> assets_{};
    std::size_t assetCount_{};
    offline::SessionSnapshot snapshot_{};
    std::uint64_t revision_{};
};
}
