#include "model_pool.h"
#include "model_check.h"
#include <memory>
using namespace unity::models;
int main() {
    int clumps[320]{};
    const auto owner = std::make_unique<ModelTable>(fake_pools());
    auto& table = *owner;
    const int cars[]{560, 411}, guns[]{355};
    pools[0] = {{560, &clumps[0], 1}, {400, &clumps[1], 1}, {411, &clumps[2], 5}, {560, &clumps[3], 0x81}, {560, nullptr, 1}};
    full_lookups = scan_lookups = 0;
    table.refresh(vehicleKind, cars);
    CHECK(full_lookups == 0 && scan_lookups == 4); // refresh trusts the flags it just read: one fetch per occupied slot (4 of 5 are in use)
    int base = 7;
    full_lookups = 0;
    CHECK(table.count(vehicleKind) == 2);
    CHECK(table.match(vehicleKind, &clumps[0], base) == &pools[0][0] && base == 560);
    CHECK(table.match(vehicleKind, &clumps[2], base) == &pools[0][2] && base == 411);
    base = 7;
    CHECK(!table.match(vehicleKind, &clumps[1], base) && !table.match(vehicleKind, nullptr, base) && !table.match(objectKind, &clumps[0], base) && base == 7);
    CHECK(full_lookups >= 2); // match() still re-validates against the live pool
    CHECK(table.holds(vehicleKind, &pools[0][0], &clumps[0], 560) && !table.holds(vehicleKind, &pools[0][0], &clumps[0], 411));
    // Rest data stays with the same entity and is dropped when the slot is reused.
    table.each(vehicleKind, [](ModelEntry& e) { e.rest.still = 9; });
    table.refresh(vehicleKind, cars);
    table.each(vehicleKind, [](ModelEntry& e) { CHECK(e.rest.still == 9); });
    // Two cars of one model: only the wanted one is replaced, and both directions of a change take effect.
    pools[0][0].wanted = false;
    table.refresh(vehicleKind, cars);
    CHECK(table.count(vehicleKind) == 1 && !table.match(vehicleKind, &clumps[0], base) && table.match(vehicleKind, &clumps[2], base));
    pools[0][0].wanted = true;
    table.refresh(vehicleKind, cars);
    CHECK(table.match(vehicleKind, &clumps[0], base) == &pools[0][0]);
    table.each(vehicleKind, [](ModelEntry& e) { e.rest.still = 9; });
    pools[0][0].flags = 2;
    CHECK(!table.match(vehicleKind, &clumps[0], base)); // new generation before the next refresh
    table.refresh(vehicleKind, cars);
    table.each(vehicleKind, [](ModelEntry& e) { CHECK(e.rest.still == (e.base_model == 560 ? 0u : 9u)); });
    // The clump moved to another entity, or the model changed, since the refresh: stock.
    pools[0][0].clump = &clumps[9]; CHECK(!table.match(vehicleKind, &clumps[0], base));
    pools[0][0].clump = &clumps[0]; pools[0][0].model = 400; CHECK(!table.match(vehicleKind, &clumps[0], base));
    pools[0][2].flags = 0x80;
    table.refresh(vehicleKind, cars);
    CHECK(table.count(vehicleKind) == 0);
    pools[1] = {{356, &clumps[0], 1}, {355, &clumps[1], 1}};
    table.refresh(heldWeaponKind, guns);
    CHECK(table.count(heldWeaponKind) == 1 && !table.match(heldWeaponKind, &clumps[0], base) && table.match(heldWeaponKind, &clumps[1], base) == &pools[1][1]);
    for (int i = 0; i < 300; ++i) pools[2].push_back({355, &clumps[i], 1});
    table.refresh(objectKind, guns);
    CHECK(table.count(objectKind) == 256 && table.count(heldWeaponKind) == 1);
    // Pool larger than the bounded flag buffer: nothing matches.
    pools[2].resize(5000);
    table.refresh(objectKind, guns);
    CHECK(table.count(objectKind) == 0);
    return finish("model table");
}
