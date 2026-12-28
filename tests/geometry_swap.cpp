#include "geometry_swap.h"
#include "model_pool.h"
#include "model_check.h"
#include <memory>
using namespace unity::models;
struct Geometry { int refs{1}; };
struct Atomic { Geometry* geometry{}; bool dead{}; };
static int releases, sets;
static GeometryOps ops() {
    return {[](void* clump) noexcept { return clump; }, // the fake clump is its own body atomic
        [](void* a) noexcept -> void* { return static_cast<Atomic*>(a)->geometry; },
        [](void* a, void* g) noexcept {
            auto& atomic = *static_cast<Atomic*>(a);
            CHECK(!atomic.dead);
            ++static_cast<Geometry*>(g)->refs; --atomic.geometry->refs; atomic.geometry = static_cast<Geometry*>(g); ++sets;
        },
        [](void* g) noexcept { ++static_cast<Geometry*>(g)->refs; },
        [](void* g) noexcept { --static_cast<Geometry*>(g)->refs; ++releases; }};
}
int main() {
    const auto table = std::make_unique<ModelTable>(fake_pools());
    const auto swap = std::make_unique<GeometrySwap>(ops());
    const int bases[]{355, 356};
    Geometry ak, m4, customA, customB, foreign;
    const std::pair<int, void*> custom[]{{355, &customA}, {356, &customB}};
    const auto tick = [&](bool wanted) { table->refresh(heldWeaponKind, bases); table->refresh(objectKind, bases); swap->sync(*table, custom, wanted); };
    const auto fresh = [](Geometry& g) { ++g.refs; return Atomic{&g}; };
    // Two different custom models, held and as an object.
    auto held = fresh(ak); auto object = fresh(m4);
    pools[1] = {{355, &held, 1}}; pools[2] = {{356, &object, 1}};
    tick(true); tick(true);
    CHECK(held.geometry == &customA && object.geometry == &customB && swap->counters().swapped == 2 && swap->counters().active == 2);
    tick(false);
    CHECK(held.geometry == &ak && object.geometry == &m4 && swap->counters().restored == 2 && swap->counters().active == 0);
    CHECK(ak.refs == 2 && m4.refs == 2 && customA.refs == 1 && customB.refs == 1);
    // The object disappears while swapped: its atomic (already destroyed) is not touched.
    tick(true);
    --object.geometry->refs; object.dead = true; pools[2][0].flags = 0x80; releases = 0; sets = 0;
    tick(true);
    CHECK(releases == 1 && sets == 0 && m4.refs == 1 && customB.refs == 1 && swap->counters().dropped == 1);
    // Someone else changed the geometry: forgotten, never restored over theirs.
    ++foreign.refs; --held.geometry->refs; held.geometry = &foreign;
    tick(false);
    CHECK(held.geometry == &foreign && ak.refs == 1 && customA.refs == 1);
    pools[1].clear();
    // Attachment recreated on every tick, always swapped when destroyed.
    for (int i = 0; i < 10000; ++i) {
        auto a = fresh(ak);
        pools[2] = {{355, &a, static_cast<unsigned char>(i % 127)}};
        tick(true);
        CHECK(a.geometry == &customA);
        --a.geometry->refs;
        if (failures) break;
    }
    pools[2].clear(); tick(true);
    CHECK(ak.refs == 1 && customA.refs == 1 && swap->counters().active == 0);
    // A base model without a custom entry stays stock.
    auto plain = fresh(m4); pools[1] = {{356, &plain, 1}};
    table->refresh(heldWeaponKind, bases); swap->sync(*table, std::span(custom).first(1), true);
    CHECK(plain.geometry == &m4);
    // A stock pistol beside a marked one. Removing the mark does not recreate the clump.
    auto other = fresh(m4);
    pools[1] = {{348, &plain, 1}, {348, &other, 1}};
    const int pistol[]{348};
    const std::pair<int, void*> kimber[]{{348, &customA}};
    table->refresh(heldWeaponKind, pistol);
    static const void* marked{};
    table->each(heldWeaponKind, [](const ModelEntry& e) { if (!marked) marked = e.entity; });
    const auto filter = [](unsigned, const void* e, int) noexcept { return marked == e; };
    swap->sync(*table, kimber, true, filter);
    CHECK(plain.geometry == &customA && other.geometry == &m4);
    marked = nullptr;
    swap->sync(*table, kimber, true, filter);
    CHECK(plain.geometry == &m4 && other.geometry == &m4 && !swap->counters().active);
    return finish("geometry swap");
}
