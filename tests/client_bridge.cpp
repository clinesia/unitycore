#include "client_bridge.h"
#include "host_identity.h"
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

using namespace unity::devlink;
using namespace unity::integration;

namespace {
constexpr SessionId connection{1};
constexpr auto vehicle = AssetKind::Vehicle;
constexpr auto weapon = AssetKind::Weapon;
constexpr auto both = "snapshot 1 2\nvehicle 0 4 8 2 variant_a\nweapon 0 5 9 2 weapon_a\n";
constexpr auto held = "snapshot 1 1\nweapon 0 5 9 2 weapon_a\n";

DevCatalog catalog() {
    return {catalogSchemaV2, 2, {{"variant_a", vehicle, 560, {}, {}}, {"weapon_a", weapon, 355, {}, {}}}};
}

void lifecycle() {
    ClientBridge bridge(catalog(), connection);
    LocalBinding local[] = {
        {connection, 1, 0, 4, {101, vehicle, 560, 10}},
        {connection, 1, 0, 5, {202, weapon, 355, 11, 12}}
    };
    CHECK(bridge.accept("pending\n") && bridge.plan(local).session == 0);
    CHECK(bridge.accept("snapshot 1 0\n") && bridge.plan(local).count == 0);
    CHECK(bridge.accept(both));
    const auto unresolved = bridge.plan({});
    CHECK(unresolved.count == 2 && unresolved.custom(vehicle) == 0 && unresolved.custom(weapon) == 0);
    const auto active = bridge.plan(local);
    CHECK(active.custom(vehicle) == 1 && active.custom(weapon) == 1);
    CHECK(active.slots[0][0].entity.id == 1 && active.slots[0][0].lifetime == 10);
    CHECK(active.slots[1][0].entity.id == weaponOffset + 1 && active.slots[1][0].heldObject == 12);

    // Stream-out removes the observation. A reused handle receives a fresh lifetime.
    CHECK(bridge.plan(std::span(local).subspan(1)).custom(vehicle) == 0);
    local[0].subject.lifetime = 0;
    CHECK(bridge.plan(local).custom(vehicle) == 0);
    local[0].subject.lifetime = 13;
    CHECK(bridge.plan(local).slots[0][0].lifetime == 13);
    local[0].generation = 6;
    CHECK(bridge.plan(local).custom(vehicle) == 0);
    local[0].generation = 4;
    local[0].session = 2;
    CHECK(bridge.plan(local).custom(vehicle) == 0);
    local[0].session = 1;
    LocalBinding ambiguous[] = {local[0], local[0], local[1]};
    CHECK(bridge.plan(ambiguous).custom(vehicle) == 0 && bridge.plan(ambiguous).custom(weapon) == 1);
    ambiguous[1].serverId = 9;
    CHECK(bridge.plan(ambiguous).custom(vehicle) == 0);
    ambiguous[1].subject.handle = 303;
    CHECK(bridge.plan(ambiguous).custom(vehicle) == 1);
    ambiguous[1].subject = local[1].subject;
    ambiguous[1].subject.handle = 303;
    CHECK(bridge.plan(ambiguous).custom(weapon) == 0);

    local[1].driving = true;
    CHECK(bridge.plan(local).custom(weapon) == 0 && bridge.plan(local).custom(vehicle) == 1);
    local[1].driving = false;
    local[1].subject.heldObject = 0;
    CHECK(bridge.plan(local).custom(weapon) == 0);
    local[1].subject.heldObject = 14;
    local[1].subject.model = 348;
    CHECK(bridge.plan(local).custom(weapon) == 0);
    local[1].subject.model = 355;
    CHECK(bridge.plan(local).slots[1][0].heldObject == 14);
    CHECK(bridge.accept(held) && bridge.plan(local).custom(vehicle) == 0 && bridge.plan(local).custom(weapon) == 1);
    CHECK(bridge.accept("snapshot 1 1\nvehicle 0 4 10 2 variant_a\n"));
    CHECK(bridge.plan(local).custom(vehicle) == 1 && bridge.plan(local).custom(weapon) == 0);
    bridge.close();
    CHECK(bridge.plan(local).session == 0 && !bridge.accept(both));

    // Even a restarted server reusing the same numeric session cannot reuse local bindings.
    ClientBridge reconnect(catalog(), SessionId{2});
    CHECK(reconnect.accept(both));
    CHECK(reconnect.plan(local).custom(vehicle) == 0 && reconnect.plan(local).custom(weapon) == 0);
    local[0].connection = SessionId{2};
    CHECK(reconnect.plan(local).custom(vehicle) == 1 && reconnect.plan(local).custom(weapon) == 0);
    CHECK(reconnect.accept("snapshot 1 1\nvehicle 65535 7 11 2 variant_a\n"));
    local[0].serverId = 65535;
    local[0].generation = 7;
    CHECK(reconnect.plan(local).slots[0][0].entity.id == weaponOffset);
}

void invalidSnapshots() {
    for (const auto message : {
        "pending\n", "snapshot 2 0\n", "snapshot 0 0\n", "snapshot 1 65\n", "snapshot 1 0\nextra\n",
        "snapshot 1 1\nvehicle 0 4 8 2 variant_a", "snapshot 1 1\nvehicle 65536 4 8 2 variant_a\n",
        "snapshot 1 1\nweapon -1 5 9 2 weapon_a\n", "snapshot 1 1\nweapon 0 0 9 2 weapon_a\n",
        "snapshot 1 1\nweapon 0 5 0 2 weapon_a\n", "snapshot 1 1\nweapon 0 5 9 3 weapon_a\n",
        "snapshot 1 1\nweapon 0 5 9 2 variant_a\n", "snapshot 1 1\nweapon 0 5 9 2 unknown\n",
        "snapshot 1 2\nvehicle 0 4 8 2 variant_a\nvehicle 0 5 9 2 variant_a\n",
        "snapshot 1 2\nvehicle 0 4 8 2 variant_a\n", "snapshot 1 1\nweapon 0 5 9 2 weapon_a extra\n"
    }) {
        ClientBridge bridge(catalog(), connection);
        CHECK(bridge.accept(both) && !bridge.accept(message));
        CHECK(bridge.plan({}).session == 0 && bridge.plan({}).count == 0 && !bridge.accept(both));
    }
}
}

int main() {
    CHECK(!matchesLoadedHost());
    CHECK(!matchesHostFiles(std::filesystem::path{} / L"missing-host"));
    lifecycle();
    invalidSnapshots();
    std::puts("Client bridge tests passed");
}
