#include "native_assignment_plan.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <map>
#include <string_view>

#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)

using namespace unity::integration;
using unity::offline::EntityIdentity;
using unity::offline::SessionSnapshot;

namespace {
struct Gate : VisibilityGate {
    bool all{true};
    std::map<std::uint64_t, bool> hidden;
    bool visible(EntityIdentity e) const noexcept override { return all && !hidden.count(e.id); }
};
struct Resolver : SubjectResolver {
    std::map<std::uint64_t, LocalSubject> subjects;
    std::optional<LocalSubject> resolve(EntityIdentity e) const noexcept override {
        const auto it = subjects.find(e.id);
        return it == subjects.end() ? std::nullopt : std::optional<LocalSubject>(it->second);
    }
};
void add(SessionSnapshot& s, std::uint64_t entity, const char* asset, std::uint32_t version = 1, std::uint64_t generation = 1) {
    auto& a = s.assignments[s.count++];
    a.entity = {entity, generation};
    const std::string_view id(asset);
    std::copy(id.begin(), id.end(), a.assetId.begin());
    a.version = version;
    a.revision = 1;
}
const PlanEntry& entry(const NativePlan& p, std::uint64_t entity) {
    for (std::size_t i = 0; i < p.count; ++i) if (p.entries[i].entity.id == entity) return p.entries[i];
    std::fprintf(stderr, "missing entity %llu\n", static_cast<unsigned long long>(entity));
    std::exit(1);
}
}

int main() {
    const CatalogAsset catalog[] = {
        {"car_a", 1, AssetKind::Vehicle, 560}, {"car_b", 1, AssetKind::Vehicle, 560}, {"car_c", 1, AssetKind::Vehicle, 411},
        {"gun_a", 1, AssetKind::Weapon, 355}, {"gun_b", 1, AssetKind::Weapon, 355}, {"gun_c", 1, AssetKind::Weapon, 355}};
    {   // Catalog validation.
        NativeAssignmentBridge b;
        CHECK(!b.setCatalog({}));
        const CatalogAsset dup[] = {{"x", 1, AssetKind::Vehicle, 560}, {"x", 1, AssetKind::Vehicle, 560}};
        CHECK(!b.setCatalog(dup));
        const CatalogAsset bad[] = {{"bad id", 1, AssetKind::Vehicle, 560}};
        CHECK(!b.setCatalog(bad));
        const CatalogAsset zero[] = {{"x", 0, AssetKind::Vehicle, 560}};
        CHECK(!b.setCatalog(zero));
        SessionSnapshot s; s.id = 1; s.open = true;
        CHECK(!b.publish(s));                                                   // no catalog yet
        CHECK(b.setCatalog(catalog) && !b.setCatalog(catalog));                 // set once
        CHECK(std::strcmp(b.assetId(3), "gun_a") == 0 && std::strcmp(b.assetId(99), "") == 0);
    }
    NativeAssignmentBridge bridge;
    CHECK(bridge.setCatalog(catalog));
    Gate gate; Resolver resolver;
    for (std::uint64_t id = 1; id <= 4; ++id) resolver.subjects[id] = {static_cast<std::uint32_t>(0x1000 + id), AssetKind::Vehicle, 560};
    for (std::uint64_t id = 11; id <= 14; ++id) resolver.subjects[id] = {static_cast<std::uint32_t>(0x2000 + id), AssetKind::Weapon, 355};
    {   // Nothing published / closed session: everything stock.
        const auto p = bridge.plan(gate, resolver);
        CHECK(p.count == 0 && p.session == 0 && p.custom(AssetKind::Vehicle) == 0 && p.custom(AssetKind::Weapon) == 0);
        SessionSnapshot bad; bad.open = false; bad.count = 1;
        CHECK(!bridge.publish(bad) && bridge.revision() == 0);                  // structurally invalid
    }
    {   // Vehicles and weapons in one snapshot: two slots per kind, independent.
        SessionSnapshot s; s.id = 7; s.open = true;
        add(s, 3, "car_b"); add(s, 1, "car_a"); add(s, 2, "car_a"); add(s, 4, "car_b");  // delivery order differs from id order
        add(s, 12, "gun_b"); add(s, 11, "gun_a"); add(s, 13, "gun_c");
        CHECK(bridge.publish(s) && bridge.revision() == 1);
        const auto p = bridge.plan(gate, resolver);
        CHECK(p.session == 7 && p.revision == 1 && p.count == 7);
        CHECK(entry(p, 1).outcome == Outcome::Custom && entry(p, 1).slot == 1 && entry(p, 1).handle == 0x1001);
        CHECK(entry(p, 2).outcome == Outcome::Custom && entry(p, 2).slot == 2);
        CHECK(entry(p, 3).outcome == Outcome::Capacity && entry(p, 3).slot == 0);   // ascending id, not delivery order
        CHECK(entry(p, 4).outcome == Outcome::Capacity);
        CHECK(entry(p, 11).outcome == Outcome::Custom && entry(p, 11).slot == 1 && entry(p, 11).kind == AssetKind::Weapon);
        CHECK(entry(p, 12).outcome == Outcome::Custom && entry(p, 12).slot == 2);
        CHECK(entry(p, 13).outcome == Outcome::Capacity);
        CHECK(p.custom(AssetKind::Vehicle) == 2 && p.custom(AssetKind::Weapon) == 2);
        CHECK(p.slots[0][0].handle == 0x1001 && std::strcmp(bridge.assetId(p.slots[0][0].asset), "car_a") == 0);
        CHECK(p.slots[0][1].handle == 0x1002 && std::strcmp(bridge.assetId(p.slots[0][1].asset), "car_a") == 0); // same asset twice
        CHECK(p.slots[1][0].handle == 0x200B && std::strcmp(bridge.assetId(p.slots[1][0].asset), "gun_a") == 0);
        // Visibility gate (reconciling, suppressed, session lost): those entities stock, slot passes on.
        gate.hidden[1] = true;
        const auto q = bridge.plan(gate, resolver);
        CHECK(entry(q, 1).outcome == Outcome::NotVisible && entry(q, 2).slot == 1 && entry(q, 3).slot == 2 && entry(q, 4).outcome == Outcome::Capacity);
        gate.hidden.clear(); gate.all = false;
        const auto r = bridge.plan(gate, resolver);
        CHECK(r.custom(AssetKind::Vehicle) == 0 && r.custom(AssetKind::Weapon) == 0 && entry(r, 11).outcome == Outcome::NotVisible);
        gate.all = true;
    }
    {   // Per-entity fallback reasons; other entities unaffected.
        SessionSnapshot s; s.id = 8; s.open = true;
        add(s, 1, "unknown_asset");          // not in the verified catalog
        add(s, 2, "car_a", 2);               // wrong catalog revision
        add(s, 5, "car_a");                  // no local entity bound (D2)
        add(s, 11, "car_a");                 // vehicle asset on a ped weapon
        add(s, 3, "car_c");                  // base model 411 on a 560
        add(s, 4, "car_b");                  // valid
        add(s, 12, "gun_a");                 // valid
        CHECK(bridge.publish(s) && bridge.revision() == 2);
        const auto p = bridge.plan(gate, resolver);
        CHECK(entry(p, 1).outcome == Outcome::UnknownAsset);
        CHECK(entry(p, 2).outcome == Outcome::WrongVersion);
        CHECK(entry(p, 5).outcome == Outcome::Unresolved);
        CHECK(entry(p, 11).outcome == Outcome::KindMismatch);
        CHECK(entry(p, 3).outcome == Outcome::ModelMismatch);
        CHECK(entry(p, 4).outcome == Outcome::Custom && entry(p, 4).slot == 1);
        CHECK(entry(p, 12).outcome == Outcome::Custom && entry(p, 12).slot == 1);
        CHECK(p.custom(AssetKind::Vehicle) == 1 && p.custom(AssetKind::Weapon) == 1);
        CHECK(std::strcmp(toString(Outcome::Capacity), "stock_capacity") == 0);
    }
    {   // Ambiguous identity: two server entities bound to the same local entity -> both stock.
        Resolver shared = resolver;
        shared.subjects[2] = shared.subjects[1];
        SessionSnapshot s; s.id = 9; s.open = true;
        add(s, 1, "car_a"); add(s, 2, "car_b"); add(s, 3, "car_a");
        CHECK(bridge.publish(s));
        const auto p = bridge.plan(gate, shared);
        CHECK(entry(p, 1).outcome == Outcome::DuplicateSubject && entry(p, 2).outcome == Outcome::DuplicateSubject);
        CHECK(entry(p, 3).outcome == Outcome::Custom && entry(p, 3).slot == 1 && p.custom(AssetKind::Vehicle) == 1);
    }
    {   // Removal frees a slot on the next snapshot; a closed session plans nothing.
        SessionSnapshot s; s.id = 9; s.open = true;
        add(s, 2, "car_b"); add(s, 3, "car_a"); add(s, 4, "car_a");
        CHECK(bridge.publish(s));
        auto p = bridge.plan(gate, resolver);
        CHECK(entry(p, 2).slot == 1 && entry(p, 3).slot == 2 && entry(p, 4).outcome == Outcome::Capacity);
        SessionSnapshot shorter = s; shorter.count = 2;                         // entity 2 removed
        shorter.assignments[0] = s.assignments[1]; shorter.assignments[1] = s.assignments[2]; // 3 and 4 remain
        CHECK(bridge.publish(shorter));
        p = bridge.plan(gate, resolver);
        CHECK(p.count == 2 && entry(p, 3).slot == 1 && entry(p, 4).slot == 2);
        SessionSnapshot closed; closed.id = 9; closed.open = false;
        const auto before = bridge.revision();
        CHECK(bridge.publish(closed) && bridge.revision() == before + 1);
        p = bridge.plan(gate, resolver);
        CHECK(p.count == 0 && p.session == 0 && p.custom(AssetKind::Vehicle) == 0);
    }
    {   // Vehicle catalog from a verified manifest: vehicles in 400..611 only.
        uc::security::Manifest m;
        m.vehicles.push_back({"car_a", 560, {}, {}});
        m.vehicles.push_back({"weapon_like", 355, {}, {}});
        m.vehicles.push_back({"car_z", 611, {}, {}});
        const auto c = vehicleCatalog(m, 3);
        CHECK(c.size() == 2 && c[0].id == "car_a" && c[0].version == 3 && c[0].kind == AssetKind::Vehicle && c[1].baseModel == 611);
    }
    std::puts("PASS native assignment plan: catalog, visibility, per-entity fallback, identity ambiguity, capacity, removal");
    return 0;
}
