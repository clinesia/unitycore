#include "native_visuals.hpp"
#include "native_fixture.h"
#include "native_host_profiles.h"
#include "native_script.hpp"
#include <cmath>
#include <limits>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <map>
#include <vector>
#include <thread>
using namespace unity::prototype;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
struct Clump { Matrix matrix{}; void* dict{}; };
struct Entity { Clump stock; void** ref{}; int model=560; bool live=true; };
Entity vehicles[3];
std::map<Clump*, bool> clumps;
std::map<void*,bool> dictionaries;
void* current{};
void* lastDraw{};
float drawnX{};
int changedDictionary{};
bool allowed=true;
void* __cdecl open(int,int,const void*) { return reinterpret_cast<void*>(1); }
int __cdecl close(void*,void*) {return 1;}
int __cdecl find(void*,std::uint32_t,std::uint32_t*,std::uint32_t*) {return 1;}
void* __cdecl readDict(void*) { auto p=new int; dictionaries[p]=true; return p;}
void* __cdecl getDict(){return current;}
bool dictStuck=false; // simulates an engine that refuses to restore the current dictionary
void* __cdecl setDict(void* p){if(!dictStuck)current=p;return current;}
int __cdecl destroyDict(void* p){
    for (auto [c,v]:clumps) CHECK(c->dict!=p);
    CHECK(current!=p && dictionaries.erase(p)==1); delete static_cast<int*>(p); return 1;
}
void* __cdecl readClump(void*) {auto p=new Clump{};p->dict=current;clumps[p]=true;return p;}
int __cdecl destroyClump(void* p){auto c=static_cast<Clump*>(p);CHECK(clumps.erase(c)==1);delete c;return 1;}
void* __cdecl duplicate(void* p){auto c=new Clump(*static_cast<Clump*>(p));clumps[c]=true;return c;}
void* frame(void* p) noexcept{return p;}
Matrix* __cdecl ltm(void* p){return &static_cast<Clump*>(p)->matrix;}
void* __cdecl transform(void* p,const Matrix* m,int mode){CHECK(mode==0);*ltm(p)=*m;return p;}
void* __cdecl update(void* p){return p;}
void* lookup(std::uint32_t h) noexcept{return h<3 && vehicles[h].live?&vehicles[h]:nullptr;}
Entity peds[3];
void* lookupPed(std::uint32_t h) noexcept{return h<3 && peds[h].live?&peds[h]:nullptr;}
int model(void* p) noexcept{return static_cast<Entity*>(p)->model;}
void* stock(void* p) noexcept{return &static_cast<Entity*>(p)->stock;}
void reg(void* p,void** r) noexcept{static_cast<Entity*>(p)->ref=r;}
int has(void* p,void** r) noexcept{return static_cast<Entity*>(p)->ref==r;}
void unreg(void* p,void** r) noexcept{CHECK(has(p,r));static_cast<Entity*>(p)->ref=nullptr;}
bool __cdecl eligible(void*,void*) noexcept{return allowed;}
int presented{}, restored{}; bool presentResult=true, restoreResult=true, renderedBeforeRestore{};
void* presentedEntity{}; void* presentedClone{};
bool __cdecl present(void* e,void* clone,PresentationState& s) noexcept{++presented;presentedEntity=e;presentedClone=clone;s.wheels=1;return presentResult;}
bool __cdecl restore(const PresentationState& s) noexcept{++restored;renderedBeforeRestore=s.wheels==1&&(lastDraw==presentedClone)==presentResult;return restoreResult;}
void* __cdecl render(void* p){lastDraw=p;drawnX=ltm(p)->pos[0];if(clumps.contains(static_cast<Clump*>(p)))current=&changedDictionary;return p;}
int overlayDraws{}; bool overlayResult=true;
bool __cdecl overlay(void* e,void* stockClump,Render original) noexcept{CHECK(e==presentedEntity&&lastDraw==presentedClone);++overlayDraws;original(stockClump);return overlayResult;}
// --- Revision 5.2: wheel discovery over a synthetic x86 clump (scanClone) ---
struct FakeClump {
    alignas(16) std::uint8_t clump[16]{};
    alignas(16) std::uint8_t atomics[6][0x50]{};
    alignas(16) std::uint8_t frames[6][0x60]{};  // child frames (wheel or body)
    alignas(16) std::uint8_t dummies[6][0x60]{};
};
std::vector<const void*> unreadable;
bool __cdecl fakeRead(const void* p, void* out, std::size_t n) noexcept {
    const auto at = reinterpret_cast<std::uintptr_t>(p);
    for (auto* bad : unreadable) {
        const auto b = reinterpret_cast<std::uintptr_t>(bad);
        if (at < b + 4 && b < at + n) return false;
    }
    if (!p) return false;
    std::memcpy(out, p, n);
    return true;
}
void put(void* at, const void* value, std::size_t n) { std::memcpy(at, value, n); }
// Atomic i -> frame i; wheels (i < wheels) carry the subset child matrix and a dummy parent.
void buildClump(FakeClump& f, int count, int wheels, float s) {
    f = {};
    const auto head = reinterpret_cast<std::uintptr_t>(f.clump) + 8;
    for (int i = 0; i < count; ++i) {
        const auto link = reinterpret_cast<std::uintptr_t>(f.atomics[i]) + 0x40;
        const auto next = i + 1 < count ? reinterpret_cast<std::uintptr_t>(f.atomics[i + 1]) + 0x40 : head;
        if (i == 0) put(f.clump + 8, &link, 4);
        put(f.atomics[i] + 0x40, &next, 4);
        void* frame = f.frames[i];
        put(f.atomics[i] + 4, &frame, 4);
        Matrix m{};
        const float r = (i % 2) ? -s : s;
        if (i < wheels) { m.right[0] = r; m.up[1] = r; m.at[2] = s; }
        else { m.right[0] = 1; m.up[1] = 1; m.at[2] = 1; m.pos[2] = 0.5f; }
        put(f.frames[i] + 0x10, &m, sizeof(m));
        void* dummy = i < wheels ? static_cast<void*>(f.dummies[i]) : nullptr;
        put(f.frames[i] + 4, &dummy, 4);
    }
    if (!count) put(f.clump + 8, &head, 4);
}
unsigned visits{};
bool __cdecl countVisit(void*, std::uintptr_t, float, void*) noexcept { ++visits; return true; }
bool __cdecl stopVisit(void*, std::uintptr_t, float, void*) noexcept { return false; }
void scanTests() {
    static FakeClump f;
    buildClump(f, 5, 4, 0.7f);
    unreadable.clear();
    auto scan = scanClone(f.clump, 0.7f, fakeRead, countVisit, nullptr);
    CHECK(scan.walked && scan.framesReadable && !scan.aborted && scan.found == 4 && visits == 5);
    CHECK(presentationComplete(false, {4, scan.found, 4, !scan.framesReadable}));
    // Unreadable wheel child frame: one wheel is not discovered and discovery is incomplete.
    unreadable = {f.frames[2] + 0x10};
    scan = scanClone(f.clump, 0.7f, fakeRead);
    CHECK(scan.walked && !scan.framesReadable && scan.found == 3);
    CHECK(!presentationComplete(false, {4, scan.found, scan.found, !scan.framesReadable})); // 3 found, 3 mirrored: still stock
    // Unreadable frame object header, and an atomic without a frame.
    unreadable = {f.frames[1]};
    scan = scanClone(f.clump, 0.7f, fakeRead);
    CHECK(scan.walked && !scan.framesReadable);
    unreadable.clear();
    void* none = nullptr; put(f.atomics[3] + 4, &none, 4);
    scan = scanClone(f.clump, 0.7f, fakeRead);
    CHECK(scan.walked && !scan.framesReadable && scan.found == 3);
    // A wheel frame without its parent dummy is incomplete.
    buildClump(f, 5, 4, 0.7f);
    put(f.frames[0] + 4, &none, 4);
    scan = scanClone(f.clump, 0.7f, fakeRead);
    CHECK(scan.walked && !scan.framesReadable && scan.found == 4);
    // Unreadable atomic or link, truncated list, and a list that never returns to its head.
    buildClump(f, 5, 4, 0.7f);
    unreadable = {f.atomics[2]};
    CHECK(!scanClone(f.clump, 0.7f, fakeRead).walked);
    unreadable = {f.atomics[1] + 0x40};
    CHECK(!scanClone(f.clump, 0.7f, fakeRead).walked);
    unreadable.clear();
    std::uintptr_t zero = 0; put(f.atomics[2] + 0x40, &zero, 4);
    CHECK(!scanClone(f.clump, 0.7f, fakeRead).walked);
    buildClump(f, 5, 4, 0.7f);
    const auto loop = reinterpret_cast<std::uintptr_t>(f.atomics[0]) + 0x40;
    put(f.atomics[4] + 0x40, &loop, 4);
    scan = scanClone(f.clump, 0.7f, fakeRead);
    CHECK(!scan.walked && scan.found >= 4);
    // Wrong scale classifies no wheels; a visitor can abort; null inputs are rejected.
    buildClump(f, 5, 4, 0.7f);
    CHECK(scanClone(f.clump, 0.8f, fakeRead).found == 0);
    CHECK(scanClone(f.clump, 0.7f, fakeRead, stopVisit, nullptr).aborted);
    CHECK(!scanClone(nullptr, 0.7f, fakeRead).walked && !scanClone(f.clump, 0.7f, nullptr).walked);
    buildClump(f, 0, 0, 0.7f);
    scan = scanClone(f.clump, 0.7f, fakeRead);
    CHECK(scan.walked && scan.framesReadable && scan.found == 0 && !presentationComplete(false, {0, 0, 0, false}));
    unreadable.clear();
}
int wmain(){
    auto root=std::filesystem::temp_directory_path()/(L"uc-native-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    CHECK(fixture::create(root));
    struct Cleanup{std::filesystem::path p;~Cleanup(){std::error_code e;std::filesystem::remove_all(p,e);}} cleanup{root};
    std::vector<std::uint8_t> key;CHECK(uc::signing::ReadAll(root/"fixture.public",key));
    unity::AssetRegistry registry;CHECK(std::string_view(registry.load_verified(root,key,{}))=="assets_manifest_loaded");
    NativeOps ops{{open,close,find,readDict,getDict,setDict,destroyDict,readClump,destroyClump},duplicate,frame,ltm,transform,update};
    ResidentBackend backend(ops,GetCurrentThreadId(),root/"UnityAssets");
    LocalResolver resolver({lookup,model,stock,reg,has,unreg},GetCurrentThreadId());
    VisualSystem visuals(resolver,backend,registry);
    CHECK(visuals.beginSession(1));
    CHECK(resolver.bind({1,1,1},0)&&resolver.bind({1,2,1},1));
    CHECK(!resolver.bind({1,3,1},0)); CHECK(resolver.bind({1,3,1},2));
    CHECK(visuals.apply({{1,1,1},1,560,{"variant_a",1}})==ApplyResult::Accepted);
    CHECK(visuals.apply({{1,2,1},1,560,{"variant_b",1}})==ApplyResult::Accepted);
    visuals.pump(); visuals.pump();
    CHECK(visuals.state(1)==State::Active && visuals.state(2)==State::Active);
    CHECK(clumps.size()==4 && dictionaries.size()==2 && current==nullptr);
    DrawRouter router(resolver,backend,visuals,GetCurrentThreadId());
    auto* a=&vehicles[0].stock;auto* b=&vehicles[1].stock;auto* c=&vehicles[2].stock;
    CHECK(router.draw(a,drawCaller,render)==a&&lastDraw==a);
    router.enable(eligible);
    a->matrix.pos[0]=4;b->matrix.pos[0]=8;
    CHECK(router.draw(a,drawCaller,render)==a&&lastDraw!=a);auto* cloneA=lastDraw;
    CHECK(drawnX==4 && ltm(cloneA)->pos[0]==0 && a->matrix.pos[0]==4 && current==nullptr);
    CHECK(router.draw(b,drawCaller,render)==b&&lastDraw!=b&&lastDraw!=cloneA&&drawnX==8&&current==nullptr);
    CHECK(router.draw(c,drawCaller,render)==c&&lastDraw==c);
    CHECK(router.draw(a,drawCaller+1,render)==a&&lastDraw==a);
    {   // Model-wide replacement: every entity of a base model shares that model's clone.
        struct Models final:ModelMatch{void* match(void* s,std::uint16_t& id) noexcept override{
            for(int i=0;i<3;++i) if(s==&vehicles[i].stock){id=std::uint16_t(i==1?411:560);return vehicles[i].model==0?nullptr:&vehicles[i];} return nullptr;}} models;
        FixedCloneSet shared; ResidentBackend sharedBackend(ops,GetCurrentThreadId(),root/"UnityAssets");
        CHECK(shared.load(sharedBackend,560,*registry.find("variant_a"))==nullptr);
        CHECK(shared.load(sharedBackend,411,*registry.find("variant_b"))==nullptr);
        DrawRouter all(resolver,sharedBackend,visuals,GetCurrentThreadId());
        all.configure({drawCaller,drawCaller},&shared); all.matchModels(&models); all.enable(eligible,present,restore);
        a->matrix.pos[0]=4; b->matrix.pos[0]=8; c->matrix.pos[0]=12;
        CHECK(all.draw(a,drawCaller,render)==a&&lastDraw!=a&&drawnX==4&&presentedEntity==&vehicles[0]); auto* sultan=lastDraw;
        CHECK(all.draw(b,drawCaller,render)==b&&lastDraw!=b&&lastDraw!=sultan&&drawnX==8&&presentedEntity==&vehicles[1]);
        CHECK(all.draw(c,drawCaller,render)==c&&lastDraw==sultan&&drawnX==12&&presentedEntity==&vehicles[2]);
        vehicles[2].model=0; CHECK(all.draw(c,drawCaller,render)==c&&lastDraw==c); vehicles[2].model=560; // unlisted: stock
        CHECK(all.draw(a,drawCaller+1,render)==a&&lastDraw==a&&all.faults()==0&&current==nullptr);
        CHECK(shared.release(sharedBackend));
        FixedCloneSet full;
        for(int i=0;i<16;++i) CHECK(full.load(sharedBackend,std::uint16_t(400+i),*registry.find("variant_a"))==nullptr);
        CHECK(std::string_view(full.load(sharedBackend,500,*registry.find("variant_a")))=="clone_capacity"&&full.release(sharedBackend));
        presented=restored=0; a->matrix.pos[0]=4; b->matrix.pos[0]=8; c->matrix.pos[0]=0;
    }
    {   // Presentation hooks: present -> clone draw -> restore, on the owner thread only.
        router.enable(eligible,present,restore);
        CHECK(router.draw(a,drawCaller,render)==a&&lastDraw==cloneA&&presented==1&&restored==1&&renderedBeforeRestore);
        CHECK(presentedEntity==&vehicles[0]&&presentedClone==cloneA&&ltm(cloneA)->pos[0]==0);
        CHECK(router.draw(c,drawCaller,render)==c&&lastDraw==c&&presented==1); // stock vehicle: not presented
        presentResult=false; // e.g. moving without mirrored wheels: stock drawn, partial state undone
        CHECK(router.draw(a,drawCaller,render)==a&&lastDraw==a&&presented==2&&restored==2&&renderedBeforeRestore);
        CHECK(router.faults()==0);
        const int presentedBefore=presented, restoredBefore=restored;
        overlayDraws=0;router.enable(eligible,present,restore,overlay);
        presentResult=true;CHECK(router.draw(a,drawCaller,render)==a&&overlayDraws==1&&lastDraw==a&&router.faults()==0); // after the clone, on the stock clump
        presentResult=false;CHECK(router.draw(a,drawCaller,render)==a&&overlayDraws==1);                                 // no clone, no overlay
        presentResult=true;CHECK(router.draw(c,drawCaller,render)==c&&overlayDraws==1);                                  // stock vehicle
        {   // flags of the stock clump that could not be put back stop the session
            DrawRouter stuck(resolver,backend,visuals,GetCurrentThreadId());
            stuck.enable(eligible,present,restore,overlay);overlayResult=false;
            CHECK(stuck.draw(a,drawCaller,render)==a&&overlayDraws==2&&stuck.faults()==faultPresentation);
            CHECK(stuck.draw(a,drawCaller,render)==a&&overlayDraws==2);overlayResult=true;
        }
        router.enable(eligible,present,restore);
        presented=presentedBefore;restored=restoredBefore;
        DrawRouter faulty(resolver,backend,visuals,GetCurrentThreadId());
        faulty.enable(eligible,present,restore);
        presentResult=true; restoreResult=false; // an undo failure is recorded, sticky, and disables routing
        CHECK(faulty.draw(a,drawCaller,render)==a&&lastDraw==cloneA&&restored==3);
        CHECK(faulty.faults()==faultPresentation);
        CHECK(faulty.draw(a,drawCaller,render)==a&&lastDraw==a&&presented==3);
        restoreResult=true;
        faulty.enable(eligible,present,restore); // re-enabling cannot clear the fault
        CHECK(faulty.draw(a,drawCaller,render)==a&&lastDraw==a&&presented==3&&faulty.faults()==faultPresentation);
        router.enable(eligible);
        CHECK(faulty.draw(b,drawCaller,render)==b&&lastDraw==b);
        CHECK(router.faults()==0&&router.draw(a,drawCaller,render)==a&&lastDraw==cloneA); // other router unaffected
    }
    {   // Combined sessions: the vehicle session (active above) and a weapon session behind one dispatch.
        for(auto& p:peds){p=Entity{};p.model=355;}
        ResidentBackend weaponBackend(ops,GetCurrentThreadId(),root/"UnityAssets");
        LocalResolver weapons({lookupPed,model,stock,reg,has,unreg},GetCurrentThreadId(),355);
        FixedCloneSet set;
        CHECK(set.load(weaponBackend,1,*registry.find("variant_a"))==nullptr);
        CHECK(set.load(weaponBackend,2,*registry.find("variant_b"))==nullptr);
        CHECK(weapons.bind({1,1,1},0)&&weapons.bind({1,2,1},1)&&weapons.bind({1,3,1},2));
        DrawRouter weaponRouter(weapons,weaponBackend,visuals,GetCurrentThreadId());
        weaponRouter.configure({weaponDrawCaller,weaponLeftDrawCaller},&set);
        weaponRouter.enable(eligible);
        auto* wa=&peds[0].stock;auto* wc=&peds[2].stock;
        SessionDispatch dispatch;
        CHECK(!dispatch.any()&&!dispatch.route(Session::Vehicle,true));               // nothing attached: no routing
        CHECK(dispatch.draw(a,drawCaller,render)==a&&lastDraw==a);
        CHECK(dispatch.attach(Session::Vehicle,router)&&!dispatch.attach(Session::Vehicle,router));
        DrawRouter overlapping(weapons,weaponBackend,visuals,GetCurrentThreadId());    // default vehicle call site
        CHECK(!dispatch.attach(Session::Weapon,overlapping)&&!dispatch.attached(Session::Weapon)); // call sites must not overlap
        CHECK(dispatch.attach(Session::Weapon,weaponRouter)&&dispatch.othersAttached(Session::Vehicle)&&dispatch.othersAttached(Session::Weapon));
        // Attached but not routed: stock everywhere.
        CHECK(dispatch.draw(a,drawCaller,render)==a&&lastDraw==a);
        CHECK(dispatch.draw(wa,weaponDrawCaller,render)==wa&&lastDraw==wa);
        // Vehicle routed only: vehicle clone, weapon stock.
        CHECK(dispatch.route(Session::Vehicle,true));
        CHECK(dispatch.draw(a,drawCaller,render)==a&&lastDraw==cloneA);
        CHECK(dispatch.draw(wa,weaponDrawCaller,render)==wa&&lastDraw==wa);
        // Both routed: each draw reaches only its own session.
        CHECK(dispatch.route(Session::Weapon,true));
        CHECK(dispatch.draw(a,drawCaller,render)==a&&lastDraw==cloneA);
        CHECK(dispatch.draw(wa,weaponDrawCaller,render)==wa&&lastDraw!=wa&&lastDraw!=cloneA);
        auto* cloneWA=lastDraw;
        CHECK(dispatch.draw(wa,weaponLeftDrawCaller,render)==wa&&lastDraw==cloneWA);
        CHECK(dispatch.draw(wc,weaponDrawCaller,render)==wc&&lastDraw==wc);           // stock weapon ped
        CHECK(dispatch.draw(c,drawCaller,render)==c&&lastDraw==c);                    // stock vehicle
        CHECK(dispatch.draw(a,weaponDrawCaller,render)==a&&lastDraw==a);              // vehicle clump at a weapon site: stock
        CHECK(dispatch.draw(wa,drawCaller,render)==wa&&lastDraw==wa);                 // weapon clump at the vehicle site: stock
        CHECK(dispatch.draw(a,drawCaller+1,render)==a&&lastDraw==a);                  // other call sites: stock
        // Weapon session stops: refused while routed; afterwards the vehicle session is untouched.
        CHECK(!dispatch.detach(Session::Weapon));
        CHECK(dispatch.route(Session::Weapon,false));
        weaponRouter.disable();
        CHECK(dispatch.draw(wa,weaponDrawCaller,render)==wa&&lastDraw==wa);
        CHECK(set.release(weaponBackend)&&weapons.clear()&&weaponBackend.empty());
        CHECK(dispatch.detach(Session::Weapon)&&!dispatch.attached(Session::Weapon)&&dispatch.any());
        CHECK(!dispatch.othersAttached(Session::Vehicle));                            // last session restores the entry
        CHECK(dispatch.routed(Session::Vehicle)&&dispatch.draw(a,drawCaller,render)==a&&lastDraw==cloneA);
        CHECK(visuals.state(1)==State::Active&&visuals.state(2)==State::Active&&!backend.empty());
        // Repeated weapon activation next to the running vehicle session.
        CHECK(set.load(weaponBackend,1,*registry.find("variant_a"))==nullptr&&set.load(weaponBackend,2,*registry.find("variant_b"))==nullptr);
        CHECK(weapons.bind({1,1,1},0)&&weapons.bind({1,3,1},2));
        weaponRouter.enable(eligible);
        CHECK(dispatch.attach(Session::Weapon,weaponRouter)&&dispatch.route(Session::Weapon,true));
        CHECK(dispatch.draw(wa,weaponDrawCaller,render)==wa&&lastDraw!=wa&&lastDraw!=cloneA);
        // Vehicle session stops first: the weapon session keeps routing and the gateway stays needed.
        CHECK(dispatch.route(Session::Vehicle,false)&&dispatch.othersAttached(Session::Vehicle));
        CHECK(dispatch.draw(a,drawCaller,render)==a&&lastDraw==a);
        CHECK(dispatch.draw(wa,weaponDrawCaller,render)==wa&&lastDraw!=wa);
        CHECK(dispatch.detach(Session::Vehicle)&&dispatch.attached(Session::Weapon)&&!dispatch.othersAttached(Session::Weapon));
        // Emergency switch: no session routes.
        dispatch.routeNone();
        CHECK(!dispatch.routed(Session::Weapon)&&dispatch.draw(wa,weaponDrawCaller,render)==wa&&lastDraw==wa);
        CHECK(dispatch.draw(a,drawCaller,nullptr)==a);
        weaponRouter.disable();
        CHECK(dispatch.detach(Session::Weapon)&&!dispatch.any());
        CHECK(set.release(weaponBackend)&&weapons.clear()&&weaponBackend.empty());
        CHECK(router.draw(a,drawCaller,render)==a&&lastDraw==cloneA);                 // vehicle router itself unaffected
    }
    {   // Combined lifecycle orchestration (SessionLifecycle, as used by the prototype exports)
        // over a simulated RpClumpRender entry, in every activation and shutdown order.
        struct FakeEntry { bool patched=false, failInstall=false, failRestore=false, tampered=false; int installs=0, restores=0; };
        const GatewayOps fakeOps{nullptr,
            +[](void* u,bool& p) noexcept {auto& e=*static_cast<FakeEntry*>(u);p=false;if(e.failInstall||e.patched)return false;e.patched=true;++e.installs;p=true;return true;},
            +[](void* u) noexcept {auto& e=*static_cast<FakeEntry*>(u);if(e.failRestore||!e.patched)return false;e.patched=false;++e.restores;return true;},
            +[](void* u) noexcept {auto& e=*static_cast<FakeEntry*>(u);return e.patched&&!e.tampered;}};
        auto withEntry=[&](FakeEntry& e){GatewayOps o=fakeOps;o.user=&e;return o;};
        for (int scenario=0; scenario<4; ++scenario) {
            const bool vehicleFirst=scenario<2, firstStopsFirst=(scenario%2)==0;
            for(auto& p:peds){p=Entity{};p.model=355;}
            ResidentBackend weaponBackend(ops,GetCurrentThreadId(),root/"UnityAssets");
            LocalResolver weapons({lookupPed,model,stock,reg,has,unreg},GetCurrentThreadId(),355);
            FixedCloneSet set;
            CHECK(set.load(weaponBackend,1,*registry.find("variant_a"))==nullptr&&set.load(weaponBackend,2,*registry.find("variant_b"))==nullptr);
            CHECK(weapons.bind({1,1,1},0)&&weapons.bind({1,2,1},1)&&weapons.bind({1,3,1},2));
            DrawRouter weaponRouter(weapons,weaponBackend,visuals,GetCurrentThreadId());
            weaponRouter.configure({weaponDrawCaller,weaponLeftDrawCaller},&set);
            weaponRouter.enable(eligible);
            DrawRouter vehicleRouter(resolver,backend,visuals,GetCurrentThreadId());
            vehicleRouter.enable(eligible);
            FakeEntry entry; SessionDispatch dispatch; SessionLifecycle life(dispatch,withEntry(entry));
            auto* wa=&peds[0].stock;
            auto vehicleCustom=[&]{return dispatch.draw(a,drawCaller,render)==a&&lastDraw==cloneA;};
            auto vehicleStock=[&]{return dispatch.draw(a,drawCaller,render)==a&&lastDraw==a;};
            auto weaponCustom=[&]{return dispatch.draw(wa,weaponDrawCaller,render)==wa&&lastDraw!=wa&&clumps.contains(static_cast<Clump*>(lastDraw));};
            auto weaponStock=[&]{return dispatch.draw(wa,weaponDrawCaller,render)==wa&&lastDraw==wa;};
            auto routerOf=[&](Session s)->DrawRouter&{return s==Session::Vehicle?vehicleRouter:weaponRouter;};
            auto teardown=[&](Session s){return [&,s]() noexcept {
                routerOf(s).disable();
                if(s==Session::Vehicle) return true; // vehicle visuals stay owned by the enclosing test
                return set.release(weaponBackend)&&weapons.clear()&&weaponBackend.empty();};};
            const Session first=vehicleFirst?Session::Vehicle:Session::Weapon;
            const Session second=vehicleFirst?Session::Weapon:Session::Vehicle;
            auto custom=[&](Session s){return s==Session::Vehicle?vehicleCustom():weaponCustom();};
            auto plain=[&](Session s){return s==Session::Vehicle?vehicleStock():weaponStock();};
            // First session: installs the gateway; only it renders custom.
            CHECK(!life.enable(first));                                                   // not attached, no gateway
            CHECK(dispatch.attach(first,routerOf(first)));
            CHECK(!life.enable(first));                                                   // no gateway yet
            CHECK(life.acquire()==GatewayAcquire::Installed&&life.installed()&&entry.installs==1&&entry.patched);
            CHECK(life.enable(first)&&custom(first)&&plain(second));
            // Second session: reuses the intact gateway without a second patch.
            CHECK(dispatch.attach(second,routerOf(second)));
            CHECK(life.acquire()==GatewayAcquire::Shared&&entry.installs==1);
            CHECK(life.enable(second)&&custom(first)&&custom(second));
            // Shutdown in the requested order: the entry stays patched until the last session stops.
            const Session stopA=firstStopsFirst?first:second, stopB=firstStopsFirst?second:first;
            CHECK(life.stop(stopA,teardown(stopA))&&!dispatch.attached(stopA));
            CHECK(entry.patched&&entry.restores==0&&life.installed());
            CHECK(plain(stopA)&&custom(stopB));                                           // remaining session unaffected
            if(scenario==3){ // the last session's restore fails: it stays attached for a retry, routing off
                entry.failRestore=true;
                CHECK(!life.stop(stopB,teardown(stopB))&&dispatch.attached(stopB)&&!dispatch.routed(stopB));
                CHECK(life.installed()&&entry.patched&&plain(stopB));
                entry.failRestore=false;
            }
            CHECK(life.stop(stopB,teardown(stopB))&&!dispatch.any());
            CHECK(!entry.patched&&entry.restores==1&&!life.installed());                  // final restoration
            CHECK(vehicleStock()&&weaponStock());
            // Repeated activation after a full shutdown installs a fresh patch.
            CHECK(dispatch.attach(Session::Vehicle,vehicleRouter)&&life.acquire()==GatewayAcquire::Installed&&entry.installs==2);
            vehicleRouter.enable(eligible);
            CHECK(life.enable(Session::Vehicle)&&vehicleCustom());
            CHECK(life.stop(Session::Vehicle,teardown(Session::Vehicle))&&entry.restores==2&&!entry.patched);
            CHECK(clumps.contains(static_cast<Clump*>(cloneA))&&visuals.state(1)==State::Active);
        }
        {   // Combined Run 1 failure: host validation of the second session's Prepare while the
            // first session's gateway is installed, in both activation orders.
            struct Code { std::array<unsigned char,16> live{}; std::uintptr_t entry{}, hook{}; bool patched=false; };
            const std::array<unsigned char,16> disk{0x8B,0x44,0x24,0x04,0x53,0x55,0x56,0x8B,0x74,0x24,0x14,0x57,0x85,0xF6,0x0F,0x84};
            const GatewayOps codeOps{nullptr,
                +[](void* u,bool& p) noexcept {auto& c=*static_cast<Code*>(u);p=false;if(c.patched)return false;
                    const auto patch=gatewayPatch(c.hook,c.entry);std::copy(patch.begin(),patch.end(),c.live.begin());c.patched=p=true;return true;},
                +[](void* u) noexcept {auto& c=*static_cast<Code*>(u);if(!c.patched)return false;
                    std::copy(originalEntry.begin(),originalEntry.end(),c.live.begin());c.patched=false;return true;},
                +[](void* u) noexcept {auto& c=*static_cast<Code*>(u);return c.patched&&gatewayTarget({c.live[0],c.live[1],c.live[2],c.live[3],c.live[4],c.live[5],c.live[6],c.live[7]},c.entry)==c.hook;}};
            for (const Session first : {Session::Vehicle, Session::Weapon}) {
                const Session second = first==Session::Vehicle?Session::Weapon:Session::Vehicle;
                Code code; code.live=disk; code.entry=eu10.clumpRender; code.hook=0x10001000;
                GatewayOps o=codeOps; o.user=&code;
                SessionDispatch dispatch; SessionLifecycle life(dispatch,o);
                FixedCloneSet none;
                LocalResolver weapons({lookupPed,model,stock,reg,has,unreg},GetCurrentThreadId(),355);
                DrawRouter vehicleRouter(resolver,backend,visuals,GetCurrentThreadId());
                DrawRouter weaponRouter(weapons,backend,visuals,GetCurrentThreadId());
                weaponRouter.configure({weaponDrawCaller,weaponLeftDrawCaller},&none);
                auto routerOf=[&](Session s)->DrawRouter&{return s==Session::Vehicle?vehicleRouter:weaponRouter;};
                // The host check each Prepare runs on the RpClumpRender span (own hook only while installed).
                auto hostApproved=[&]{return entrySpanApproved(code.live,disk,code.entry,life.installed()?code.hook:0);};
                CHECK(hostApproved());                                                   // first Prepare: pristine entry
                CHECK(dispatch.attach(first,routerOf(first))&&life.acquire()==GatewayAcquire::Installed&&code.live!=disk);
                // Previous behaviour (exact disk comparison only): the second Prepare was refused.
                CHECK(!entrySpanApproved(code.live,disk,code.entry,0));
                // Fixed: the exact own gateway patch is accepted for the second Prepare.
                CHECK(hostApproved());
                CHECK(dispatch.attach(second,routerOf(second))&&life.acquire()==GatewayAcquire::Shared);
                // Still rejected while installed: foreign targets, altered patch bytes, altered code after the patch.
                auto altered=code.live;
                const auto foreign=gatewayPatch(code.hook+0x10,code.entry); std::copy(foreign.begin(),foreign.end(),altered.begin());
                CHECK(!entrySpanApproved(altered,disk,code.entry,code.hook));
                altered=code.live; altered[6]=0xCC; CHECK(!entrySpanApproved(altered,disk,code.entry,code.hook));
                altered=code.live; altered[7]=0x00; CHECK(!entrySpanApproved(altered,disk,code.entry,code.hook));
                altered=code.live; altered[12]^=0xFF; CHECK(!entrySpanApproved(altered,disk,code.entry,code.hook));
                CHECK(!entrySpanApproved(code.live,disk,code.entry+0x50,code.hook));      // patch encoded for another entry (US vs EU)
                auto otherDisk=disk; otherDisk[0]=0x55;                                   // unexpected original code
                CHECK(!entrySpanApproved(code.live,otherDisk,code.entry,code.hook));
                // Shutdown in reverse order: the entry stays patched (and approved) until the last stop.
                CHECK(life.stop(second,[]() noexcept {return true;})&&life.installed()&&hostApproved());
                CHECK(life.stop(first,[]() noexcept {return true;})&&!life.installed()&&code.live==disk);
                // After the final restore the own patch is no longer acceptable.
                const auto own=gatewayPatch(code.hook,code.entry); altered=disk; std::copy(own.begin(),own.end(),altered.begin());
                CHECK(!entrySpanApproved(altered,disk,code.entry,life.installed()?code.hook:0)&&hostApproved());
            }
        }
        {   // Uncertain gateway integrity: a session Prepare fails closed before any allocation,
            // in both activation orders, and normal coexistence is unaffected.
            struct Entry { bool patched=false, uncertain=false, tampered=false, failRestore=false; int allocations=0; };
            const GatewayOps uOps{nullptr,
                +[](void* u,bool& p) noexcept {auto& e=*static_cast<Entry*>(u);p=false;if(e.patched)return false;e.patched=p=true;return !e.uncertain;},
                +[](void* u) noexcept {auto& e=*static_cast<Entry*>(u);if(e.failRestore||!e.patched)return false;e.patched=false;return true;},
                +[](void* u) noexcept {auto& e=*static_cast<Entry*>(u);return e.patched&&!e.tampered&&!e.uncertain;},
                +[](void* u) noexcept {return static_cast<Entry*>(u)->uncertain;}};
            for (const Session first : {Session::Vehicle, Session::Weapon}) {
                const Session second = first==Session::Vehicle?Session::Weapon:Session::Vehicle;
                Entry entry; GatewayOps o=uOps; o.user=&entry;
                SessionDispatch dispatch; SessionLifecycle life(dispatch,o);
                DrawRouter vehicleRouter(resolver,backend,visuals,GetCurrentThreadId());
                FixedCloneSet none;
                LocalResolver weapons({lookupPed,model,stock,reg,has,unreg},GetCurrentThreadId(),355);
                DrawRouter weaponRouter(weapons,backend,visuals,GetCurrentThreadId());
                weaponRouter.configure({weaponDrawCaller,weaponLeftDrawCaller},&none);
                auto routerOf=[&](Session s)->DrawRouter&{return s==Session::Vehicle?vehicleRouter:weaponRouter;};
                // The export pattern: the gate runs first; only an allowed Prepare allocates.
                auto prepare=[&]{if(!life.prepareAllowed())return false;++entry.allocations;return true;};
                CHECK(prepare()&&entry.allocations==1);                                   // pristine entry
                CHECK(dispatch.attach(first,routerOf(first))&&life.acquire()==GatewayAcquire::Installed&&life.enable(first));
                CHECK(prepare()&&entry.allocations==2);                                   // normal coexistence: intact own gateway
                CHECK(dispatch.attach(second,routerOf(second))&&life.acquire()==GatewayAcquire::Shared&&life.enable(second));
                // Foreign change of the entry while installed: refused before allocation.
                entry.tampered=true; CHECK(!prepare()&&entry.allocations==2); entry.tampered=false;
                // A patch/restore left the entry unproven: refused before allocation, nothing reallocated.
                entry.uncertain=true; CHECK(!prepare()&&entry.allocations==2);
                CHECK(!life.enable(first));                                               // enable uses intact(): uncertain is not intact
                entry.uncertain=false; CHECK(prepare()&&entry.allocations==3);            // proven again: allowed
                CHECK(life.stop(second,[]() noexcept {return true;})&&life.stop(first,[]() noexcept {return true;})&&!entry.patched);
                // Uncertain after the final restore (no gateway installed): still refused.
                entry.uncertain=true; CHECK(!prepare()&&entry.allocations==3);
                entry.uncertain=false; CHECK(prepare()&&entry.allocations==4);
            }
            {   // The install itself leaves the patch uncertain: the lifecycle records it as installed,
                // refuses to enable, refuses a later Prepare, and still restores on stop.
                Entry entry; entry.uncertain=true; GatewayOps o=uOps; o.user=&entry;
                SessionDispatch dispatch; SessionLifecycle life(dispatch,o);
                DrawRouter vehicleRouter(resolver,backend,visuals,GetCurrentThreadId());
                CHECK(dispatch.attach(Session::Vehicle,vehicleRouter));
                CHECK(life.acquire()==GatewayAcquire::Failed&&life.installed()&&entry.patched);
                CHECK(!life.enable(Session::Vehicle)&&!dispatch.routed(Session::Vehicle));
                CHECK(!life.prepareAllowed());
                entry.uncertain=false;                                                    // proven again before cleanup
                CHECK(life.stop(Session::Vehicle,[]() noexcept {return true;})&&!entry.patched&&life.prepareAllowed());
            }
            {   // No uncertainty callback (optional): behaviour is unchanged for existing interfaces.
                const GatewayOps plain{nullptr,uOps.install,uOps.restore,uOps.intact};
                Entry entry; GatewayOps o=plain; o.user=&entry;
                SessionDispatch dispatch; SessionLifecycle life(dispatch,o);
                CHECK(life.prepareAllowed());
            }
        }
        {   // Gateway refusals: install failure, foreign change of the shared entry.
            FakeEntry entry; SessionDispatch dispatch; SessionLifecycle life(dispatch,withEntry(entry));
            DrawRouter vehicleRouter(resolver,backend,visuals,GetCurrentThreadId());
            vehicleRouter.enable(eligible);
            CHECK(dispatch.attach(Session::Vehicle,vehicleRouter));
            entry.failInstall=true;
            CHECK(life.acquire()==GatewayAcquire::Failed&&!life.installed()&&!life.enable(Session::Vehicle));
            entry.failInstall=false;
            CHECK(life.acquire()==GatewayAcquire::Installed&&life.enable(Session::Vehicle));
            entry.tampered=true;                                                          // another hook replaced the entry
            CHECK(life.acquire()==GatewayAcquire::Failed&&!life.enable(Session::Vehicle));
            entry.tampered=false;
            CHECK(life.stop(Session::Vehicle,[]() noexcept {return true;})&&!entry.patched);
        }
        {   // Shared texture dictionary fault with both sessions active: no session renders custom again.
            for(auto& p:peds){p=Entity{};p.model=355;}
            ResidentBackend weaponBackend(ops,GetCurrentThreadId(),root/"UnityAssets");
            LocalResolver weapons({lookupPed,model,stock,reg,has,unreg},GetCurrentThreadId(),355);
            FixedCloneSet set;
            CHECK(set.load(weaponBackend,1,*registry.find("variant_a"))==nullptr&&set.load(weaponBackend,2,*registry.find("variant_b"))==nullptr);
            CHECK(weapons.bind({1,1,1},0)&&weapons.bind({1,3,1},2));
            DrawRouter weaponRouter(weapons,weaponBackend,visuals,GetCurrentThreadId());
            weaponRouter.configure({weaponDrawCaller,weaponLeftDrawCaller},&set);
            weaponRouter.enable(eligible);
            DrawRouter vehicleRouter(resolver,backend,visuals,GetCurrentThreadId());
            vehicleRouter.enable(eligible);
            FakeEntry entry; SessionDispatch dispatch; SessionLifecycle life(dispatch,withEntry(entry));
            CHECK(dispatch.attach(Session::Vehicle,vehicleRouter)&&life.acquire()==GatewayAcquire::Installed&&life.enable(Session::Vehicle));
            CHECK(dispatch.attach(Session::Weapon,weaponRouter)&&life.acquire()==GatewayAcquire::Shared&&life.enable(Session::Weapon));
            auto* wa=&peds[0].stock;
            CHECK(dispatch.draw(wa,weaponDrawCaller,render)==wa&&lastDraw!=wa&&!dispatch.sharedFault());
            CHECK(current==nullptr);
            dictStuck=true;                                                               // the vehicle clone draw cannot restore the dictionary
            CHECK(dispatch.draw(a,drawCaller,render)==a&&lastDraw==cloneA);
            CHECK(current==&changedDictionary&&(vehicleRouter.faults()&faultDictionary));
            CHECK(dispatch.sharedFault()&&!dispatch.routed(Session::Vehicle)&&!dispatch.routed(Session::Weapon));
            CHECK(weaponRouter.faults()==0);                                              // the weapon router itself is healthy...
            CHECK(dispatch.draw(wa,weaponDrawCaller,render)==wa&&lastDraw==wa);          // ...but no longer renders custom
            CHECK(dispatch.draw(a,drawCaller,render)==a&&lastDraw==a);
            CHECK(!life.enable(Session::Weapon)&&!life.enable(Session::Vehicle));         // re-enable refused (sticky)
            CHECK(!dispatch.route(Session::Weapon,true)&&!dispatch.route(Session::Vehicle,true));
            dictStuck=false; current=nullptr;                                             // the engine state recovers
            CHECK(!life.enable(Session::Weapon)&&dispatch.sharedFault());                 // still refused for this process
            // Safe stop of both sessions: resources released, entry restored by the last session.
            CHECK(life.stop(Session::Weapon,[&]() noexcept {weaponRouter.disable();return set.release(weaponBackend)&&weapons.clear()&&weaponBackend.empty();}));
            CHECK(entry.patched&&life.stop(Session::Vehicle,[&]() noexcept {vehicleRouter.disable();return true;}));
            CHECK(!entry.patched&&entry.restores==1&&!dispatch.any());
            CHECK(router.faults()==0&&router.draw(a,drawCaller,render)==a&&lastDraw==cloneA); // independent router state untouched
        }
    }
    std::thread wrong([&] {
        CHECK(!backend.beginLoad(*registry.find("variant_a"),99));
        CHECK(!resolver.resolve({1,1,1}));
        CHECK(router.draw(a,drawCaller,render)==a && lastDraw==a);
    });
    wrong.join();
    allowed=false;CHECK(router.draw(a,drawCaller,render)==a&&lastDraw==a);allowed=true;
    *vehicles[0].ref=nullptr;vehicles[0].ref=nullptr;
    CHECK(router.draw(a,drawCaller,render)==a&&lastDraw==a);
    visuals.endSession();visuals.drain();CHECK(resolver.clear());
    CHECK(backend.empty()&&clumps.empty()&&dictionaries.empty());
    CHECK(backend.beginLoad(*registry.find("variant_a"),77));backend.cancelAll();
    CHECK(backend.empty()&&clumps.empty()&&dictionaries.empty());
    {   // Weapon prototype: per-ped weapon clones at the two weapon draw call sites only.
        for(auto& p:peds){p=Entity{};p.model=355;}
        ResidentBackend weaponBackend(ops,GetCurrentThreadId(),root/"UnityAssets");
        LocalResolver weapons({lookupPed,model,stock,reg,has,unreg},GetCurrentThreadId(),355);
        FixedCloneSet set;
        unity::VehicleAsset unverified=*registry.find("variant_a"); unverified.verified_files.reset();
        CHECK(std::string_view(set.load(weaponBackend,1,unverified))=="load_rejected"&&set.empty());
        CHECK(set.load(weaponBackend,1,*registry.find("variant_a"))==nullptr);
        CHECK(set.load(weaponBackend,2,*registry.find("variant_b"))==nullptr);
        CHECK(std::string_view(set.load(weaponBackend,2,*registry.find("variant_b")))=="clone_id_duplicate");
        CHECK(std::string_view(set.load(weaponBackend,0,*registry.find("variant_b")))=="clone_id_invalid");
        CHECK(set.drawSelection(1)&&set.drawSelection(2)&&!set.drawSelection(3)&&!set.drawSelection(0)&&*set.drawSelection(1)!=*set.drawSelection(2));
        CHECK(clumps.size()==4&&dictionaries.size()==2);
        peds[1].model=356; CHECK(!weapons.bind({1,2,1},1)); peds[1].model=355; // must hold the base weapon
        CHECK(weapons.bind({1,1,1},0)&&weapons.bind({1,2,1},1)&&weapons.bind({1,3,1},2));
        DrawRouter weaponRouter(weapons,weaponBackend,visuals,GetCurrentThreadId());
        weaponRouter.configure({weaponDrawCaller,weaponLeftDrawCaller},&set);
        weaponRouter.enable(eligible);
        auto* wa=&peds[0].stock;auto* wb=&peds[1].stock;auto* wc=&peds[2].stock;
        wa->matrix.pos[0]=3; wb->matrix.pos[0]=5;
        CHECK(weaponRouter.draw(wa,weaponDrawCaller,render)==wa&&lastDraw!=wa&&drawnX==3&&current==nullptr);
        auto* cloneWA=lastDraw;
        CHECK(clumps.contains(static_cast<Clump*>(cloneWA))&&ltm(cloneWA)->pos[0]==0); // clone root restored after the draw
        wa->matrix.pos[0]=-3; // dual-wield left hand: same weapon object, mirrored hand matrix
        CHECK(weaponRouter.draw(wa,weaponLeftDrawCaller,render)==wa&&lastDraw==cloneWA&&drawnX==-3);
        CHECK(weaponRouter.draw(wb,weaponDrawCaller,render)==wb&&lastDraw!=wb&&lastDraw!=cloneWA&&drawnX==5);
        CHECK(weaponRouter.draw(wc,weaponDrawCaller,render)==wc&&lastDraw==wc);         // stock weapon
        CHECK(weaponRouter.draw(wa,drawCaller,render)==wa&&lastDraw==wa);               // vehicle call site: stock
        CHECK(weaponRouter.draw(wa,weaponDrawCaller+1,render)==wa&&lastDraw==wa);       // any other call site: stock
        CHECK(router.draw(wa,weaponDrawCaller,render)==wa&&lastDraw==wa);               // vehicle router ignores weapon draws
        peds[0].model=-1; // switched weapon (or unarmed): stock path
        CHECK(weaponRouter.draw(wa,weaponDrawCaller,render)==wa&&lastDraw==wa);
        peds[0].model=355; // switched back: the same session clone again
        CHECK(weaponRouter.draw(wa,weaponDrawCaller,render)==wa&&lastDraw==cloneWA);
        CHECK(weaponRouter.draw(wb,weaponDrawCaller,render)==wb&&lastDraw!=wb);
        *peds[1].ref=nullptr;peds[1].ref=nullptr; // ped deleted: the engine cleared the reference
        CHECK(weaponRouter.draw(wb,weaponDrawCaller,render)==wb&&lastDraw==wb);
        peds[1].live=false;
        CHECK(weaponRouter.faults()==0);
        weaponRouter.disable();
        CHECK(weaponRouter.draw(wa,weaponDrawCaller,render)==wa&&lastDraw==wa);
        CHECK(set.release(weaponBackend)&&set.empty()&&!set.drawSelection(1));
        CHECK(weapons.clear()&&weaponBackend.empty()&&clumps.empty()&&dictionaries.empty());
        static_assert(weaponDrawCaller==0x73308C&&weaponLeftDrawCaller==0x73311E&&weaponDrawCall+5==weaponDrawCaller&&weaponLeftDrawCall+5==weaponLeftDrawCaller);
        static_assert(pedPoolPointer==0xB74490&&getPed==0x54FF90&&pedWeaponObject==0x4F4&&pedWeaponModel==0x740&&renderWeaponPeds==0x732F30);
        static_assert(script::CreateChar==0x009A&&script::SetCharHeading==0x0173&&script::GiveWeaponToChar==0x01B2&&
            script::SetCurrentCharWeapon==0x01B9&&script::MarkCharAsNoLongerNeeded==0x01C2);
        script::Code give(script::GiveWeaponToChar);
        give.integer(5).integer(30).integer(120);
        const unsigned char expectedGive[]={0xB2,0x01, 0x01,5,0,0,0, 0x01,30,0,0,0, 0x01,120,0,0,0};
        CHECK(give.ok()&&give.size()==sizeof(expectedGive)&&!std::memcmp(give.data(),expectedGive,sizeof(expectedGive)));
    }
    {   // Test-ped ownership: a failed release keeps tracking, can be retried, and blocks creation.
        script::OwnedHandles<2> owned;
        std::map<std::uint32_t,bool> live{{0x101,true},{0x202,true}};
        auto alive=[&](std::uint32_t h){auto it=live.find(h);return it!=live.end()&&it->second;};
        bool failRelease=true; int calls=0;
        auto release=[&](std::uint32_t h){++calls;if(failRelease&&h==0x202)return false;live[h]=false;return true;};
        static_assert(script::OwnedHandles<2>::size()==2);
        CHECK(owned.empty()&&!owned.cleanupPending());
        auto none=owned.release(alive,release);
        CHECK(none.clean()&&none.released==0&&none.gone==0&&calls==0&&!owned.cleanupPending());
        owned.set(0,0x101); owned.set(1,0x202);
        CHECK(!owned.empty());
        // Partial failure: the failed handle stays owned and cleanup is pending.
        auto first=owned.release(alive,release);
        CHECK(!first.clean()&&first.released==1&&first.failed==1&&first.gone==0&&calls==2);
        CHECK(owned[0]==0&&owned[1]==0x202&&!owned.empty()&&owned.cleanupPending());
        // Pruning does not forget a ped that still exists, so creation stays blocked.
        owned.prune(alive);
        CHECK(owned[1]==0x202&&owned.cleanupPending());
        // Retry still failing: nothing is forgotten, the released handle is not touched again.
        auto again=owned.release(alive,release);
        CHECK(!again.clean()&&again.failed==1&&again.released==0&&calls==3&&owned[1]==0x202&&owned.cleanupPending());
        // Retry succeeding: ownership resolves and cleanup is no longer pending.
        failRelease=false;
        auto retry=owned.release(alive,release);
        CHECK(retry.clean()&&retry.released==1&&calls==4&&owned.empty()&&!owned.cleanupPending());
        // A ped the game deleted after a failed release is forgotten without a release call.
        owned.set(0,0x303); live[0x303]=true; failRelease=true;
        auto release303=[&](std::uint32_t){++calls;return false;};
        CHECK(!owned.release(alive,release303).clean()&&owned.cleanupPending()&&calls==5);
        live[0x303]=false;
        owned.prune(alive);
        CHECK(owned.empty()&&!owned.cleanupPending());
        owned.set(1,0x404);
        auto gone=owned.release(alive,release);
        CHECK(gone.clean()&&gone.gone==1&&gone.released==0&&calls==5&&owned.empty()&&!owned.cleanupPending());
        // Successful release of both peds in one pass.
        owned.set(0,0x505); owned.set(1,0x606); live[0x505]=live[0x606]=true; failRelease=false;
        auto both=owned.release(alive,release);
        CHECK(both.clean()&&both.released==2&&calls==7&&owned.empty()&&!owned.cleanupPending());
    }
    {   // Test-vehicle ownership: three cars, alive only while the handle resolves to model 560.
        script::OwnedHandles<3> cars;
        std::map<std::uint32_t,int> models{{0x1100,560},{0x1200,560},{0x1300,560}};
        auto alive=[&](std::uint32_t h){auto it=models.find(h);return it!=models.end()&&it->second==560;};
        std::map<std::uint32_t,bool> failing{{0x1200,true}}; int calls=0;
        auto release=[&](std::uint32_t h){++calls;if(failing[h])return false;models.erase(h);return true;};
        static_assert(script::OwnedHandles<3>::size()==3);
        cars.set(0,0x1100); cars.set(1,0x1200); cars.set(2,0x1300);
        // Duplicate protection: a spawn sees owned cars after pruning and must refuse.
        cars.prune(alive); CHECK(!cars.empty()&&!cars.cleanupPending());
        // One release fails: only that car stays owned, cleanup pending, a new spawn stays refused.
        auto first=cars.release(alive,release);
        CHECK(!first.clean()&&first.released==2&&first.failed==1&&calls==3);
        CHECK(cars[0]==0&&cars[1]==0x1200&&cars[2]==0&&cars.cleanupPending());
        cars.prune(alive); CHECK(!cars.empty()&&cars.cleanupPending());
        // Retry fails again without touching released cars, then succeeds.
        CHECK(!cars.release(alive,release).clean()&&calls==4&&cars[1]==0x1200);
        failing[0x1200]=false;
        auto retry=cars.release(alive,release);
        CHECK(retry.clean()&&retry.released==1&&calls==5&&cars.empty()&&!cars.cleanupPending());
        // The slot now holds another model (handle reused by a different vehicle): gone, never released.
        cars.set(2,0x1400); models[0x1400]=411;
        auto reused=cars.release(alive,release);
        CHECK(reused.clean()&&reused.gone==1&&reused.released==0&&calls==5&&cars.empty());
        // Failed car destroyed by the game: pruned, pending clears, spawning is allowed again.
        cars.set(0,0x1500); models[0x1500]=560; failing[0x1500]=true;
        CHECK(!cars.release(alive,release).clean()&&cars.cleanupPending()&&calls==6);
        models.erase(0x1500); cars.prune(alive);
        CHECK(cars.empty()&&!cars.cleanupPending());
    }
    {   // Uncertain entity state (pool or entity unreadable): ownership is kept, never released blind.
        using script::EntityState;
        script::OwnedHandles<3> cars;
        std::map<std::uint32_t,EntityState> state{{0x2100,EntityState::Present},{0x2200,EntityState::Unknown},{0x2300,EntityState::Present}};
        auto probe=[&](std::uint32_t h){return state.at(h);};
        int calls=0;
        auto release=[&](std::uint32_t h){++calls;state[h]=EntityState::Removed;return true;};
        cars.set(0,0x2100); cars.set(1,0x2200); cars.set(2,0x2300);
        // Prune keeps the unknown car and reports it: a spawn must be refused.
        CHECK(cars.prune(probe)==1&&cars[1]==0x2200&&!cars.empty());
        auto first=cars.release(probe,release);
        CHECK(!first.clean()&&first.released==2&&first.uncertain==1&&first.failed==0&&first.gone==0&&calls==2);
        CHECK(cars[0]==0&&cars[1]==0x2200&&cars[2]==0&&cars.cleanupPending());     // no release call on the unknown car
        // Still unreadable on retry: kept, still pending, still no blind release.
        CHECK(!cars.release(probe,release).clean()&&calls==2&&cars[1]==0x2200&&cars.cleanupPending());
        CHECK(cars.prune(probe)==1&&cars.cleanupPending());
        // Readable again and present: the retry releases it and cleanup resolves.
        state[0x2200]=EntityState::Present;
        auto retry=cars.release(probe,release);
        CHECK(retry.clean()&&retry.released==1&&calls==3&&cars.empty()&&!cars.cleanupPending());
        // Readable again and confirmed removed: forgotten without a release call.
        cars.set(0,0x2400); state[0x2400]=EntityState::Unknown;
        CHECK(!cars.release(probe,release).clean()&&cars.cleanupPending()&&calls==3);
        state[0x2400]=EntityState::Removed;
        CHECK(cars.prune(probe)==0&&cars.empty()&&!cars.cleanupPending());
        // A failed release and an unknown car together stay pending until both resolve.
        cars.set(0,0x2500); cars.set(1,0x2600); state[0x2500]=EntityState::Present; state[0x2600]=EntityState::Unknown;
        auto failing=[&](std::uint32_t){++calls;return false;};
        auto mixed=cars.release(probe,failing);
        CHECK(mixed.failed==1&&mixed.uncertain==1&&!mixed.clean()&&calls==4&&!cars.empty()&&cars.cleanupPending());
        state[0x2600]=EntityState::Present;
        CHECK(cars.release(probe,release).clean()&&calls==6&&cars.empty()&&!cars.cleanupPending());
    }
    const auto patch=gatewayPatch(drawEntry+0x100,drawEntry);
    CHECK(patch[0]==0xE9&&patch[1]==0xFB&&patch[2]==0&&patch[5]==0x90&&patch[6]==0x90&&patch[7]==originalEntry[7]);
    const auto euPatch=gatewayPatch(eu10.clumpRender+0x100,eu10.clumpRender);
    CHECK(euPatch==patch);
    {   // Per-draw clone presentation math (paint markers, wheel frames, wheel pose).
        const std::uint8_t grey[3]{170,172,178}, dark[3]{70,72,78}, other[3]{60,255,0};
        CHECK(paintSlot(grey)==1&&paintSlot(dark)==2&&paintSlot(other)==0&&paintSlot(nullptr)==0);
        // Revision 5.2: completeness needs a complete scan, the baseline count found, and all mirrored.
        CHECK(presentationComplete(false,{4,4,4,false}));
        CHECK(!presentationComplete(false,{4,4,3,false})&&!presentationComplete(false,{4,4,1,false})); // incomplete mirroring
        CHECK(!presentationComplete(false,{4,3,3,false})&&!presentationComplete(false,{4,0,0,false})); // incomplete discovery
        CHECK(!presentationComplete(false,{4,4,4,true})&&!presentationComplete(false,{4,3,3,true}));  // unreadable frames
        CHECK(!presentationComplete(false,{0,0,0,false})&&!presentationComplete(false,{4,6,4,false})&&!presentationComplete(false,{4,5,5,false}));
        CHECK(presentationComplete(true,{4,3,1,true})&&presentationComplete(true,{0,0,0,false}));
        scanTests();
        auto diag=[](float x,float y,float z){ Matrix m{}; m.right[0]=x; m.up[1]=y; m.at[2]=z; return m; };
        CHECK(wheelChildScale(diag(0.7f,0.7f,0.7f),0.7f)==0.7f && wheelChildScale(diag(-0.7f,-0.7f,0.7f),0.7f)==-0.7f);
        auto moved=diag(0.7f,0.7f,0.7f); moved.pos[1]=0.1f;
        auto turned=diag(0.7f,0.7f,0.7f); turned.right[1]=0.2f;
        CHECK(wheelChildScale(moved,0.7f)==0.f && wheelChildScale(turned,0.7f)==0.f &&
            wheelChildScale(diag(0.7f,0.7f,0.7f),0.8f)==0.f && wheelChildScale(diag(0.7f,-0.7f,0.7f),0.7f)==0.f);
        auto at=[&](float x,float y){ auto m=diag(1,1,1); m.pos[0]=x; m.pos[1]=y; return m; };
        CHECK(wheelNode(at(-0.8f,1.3f))==carWheelLF && wheelNode(at(-0.8f,-1.2f))==carWheelLB &&
            wheelNode(at(0.8f,1.3f))==carWheelRF && wheelNode(at(0.8f,-1.2f))==carWheelRB);
        // Stock left-front wheel: spin about X, steer about Z, stock scale 0.7, side flip.
        const float spin=0.6f, steer=0.2f, s=0.7f;
        Matrix stockWheel{};
        const float cs=std::cos(spin), ss=std::sin(spin), ct=std::cos(steer), st=std::sin(steer);
        const float rows[3][3]={{-ct*s,-st*s,0},{st*cs*s,-ct*cs*s,ss*s},{-st*ss*s,ct*ss*s,cs*s}};
        for(int i=0;i<3;++i){ stockWheel.right[i]=rows[0][i]; stockWheel.up[i]=rows[1][i]; stockWheel.at[i]=rows[2][i]; }
        stockWheel.pos[0]=-0.81f; stockWheel.pos[1]=1.25f; stockWheel.pos[2]=-0.31f;
        auto rest=at(-0.9f,1.4f); rest.pos[2]=-0.2f;
        Matrix pose{};
        CHECK(mirroredWheel(stockWheel,rest,-s,s,0.05f,pose));
        // child(diag(r,r,s)) * pose reproduces the stock wheel rows; position is the clone's plus travel.
        bool same=true;
        for(int i=0;i<3;++i){
            same=same&&std::fabs(-s*pose.right[i]-stockWheel.right[i])<1e-5f&&std::fabs(-s*pose.up[i]-stockWheel.up[i])<1e-5f&&
                std::fabs(s*pose.at[i]-stockWheel.at[i])<1e-5f;
        }
        CHECK(same && pose.pos[0]==-0.9f && pose.pos[1]==1.4f && std::fabs(pose.pos[2]-(-0.15f))<1e-6f && pose.flags==0);
        Matrix nan=stockWheel; nan.up[1]=std::numeric_limits<float>::quiet_NaN();
        Matrix flat=stockWheel; flat.at[0]=flat.at[1]=flat.at[2]=0.f;
        CHECK(!mirroredWheel(nan,rest,-s,s,0.f,pose) && !mirroredWheel(flat,rest,-s,s,0.f,pose) &&
            !mirroredWheel(stockWheel,rest,-s,s,3.f,pose) && !mirroredWheel(stockWheel,rest,-0.5f,s,0.f,pose) &&
            !mirroredWheel(stockWheel,rest,-s,s,std::numeric_limits<float>::infinity(),pose));
        static_assert(automobileCarNodes==0x648&&vehiclePrimaryColour==0x434&&vehicleSecondaryColour==0x435&&vehicleColourTable==0xB4E480);
        static_assert(frameModelling==0x10&&atomicGeometry==0x18&&atomicClumpLink==0x40&&geometryMaterials==0x20&&materialColour==4);
        static_assert(sizeof(PresentationState::Frame)==80&&alignof(PresentationState::Frame)==16);
    }
    {   // Run 3 F7 crash regression: the patch must decode to the hook on each profile's live entry.
        constexpr std::uintptr_t hook=0x67274E30;
        for(const auto* profile:hostProfiles){
            const auto encoded=gatewayPatch(hook,profile->clumpRender);
            CHECK(gatewayTarget(encoded,profile->clumpRender)==hook);
        }
        // A US-relative encoding written at the EU entry lands 0x50 bytes inside the hook.
        CHECK(gatewayTarget(gatewayPatch(hook,us10.clumpRender),eu10.clumpRender)==hook+0x50);
        auto broken=gatewayPatch(hook,eu10.clumpRender); broken[0]=0xE8;
        CHECK(gatewayTarget(broken,eu10.clumpRender)==0);
        auto overwritten=gatewayPatch(hook,eu10.clumpRender); overwritten[7]=0x90;
        CHECK(gatewayTarget(overwritten,eu10.clumpRender)==0);
        CHECK(gatewayTarget(originalEntry,eu10.clumpRender)==0);
    }
    CHECK(us10.clumpRender==drawEntry && eu10.clumpRender==drawEntry+0x50 && us10.sha256!=eu10.sha256);
    {   // Script encoding per plugin-sdk CallCommandById: opcode LE, 0x01+i32, 0x06+f32, 0x03+u16 local.
        script::Code create(script::CreateCar);
        create.integer(560).real(1.5f).real(-2.f).real(-100.f).output();
        const unsigned char expected[]={0xA5,0x00, 0x01,0x30,0x02,0,0, 0x06,0,0,0xC0,0x3F, 0x06,0,0,0,0xC0, 0x06,0,0,0xC8,0xC2, 0x03,0,0};
        CHECK(create.ok()&&create.size()==sizeof(expected)&&!std::memcmp(create.data(),expected,sizeof(expected)));
        script::Code coords(script::GetCharCoordinates);
        coords.integer(7).output().output().output();
        CHECK(coords.ok()&&coords.size()==2+5+3*3&&coords.data()[0]==0xA0&&coords.data()[1]==0x00&&coords.data()[3]==7&&coords.data()[10]==0x03&&coords.data()[11]==1&&coords.data()[13]==0x03&&coords.data()[14]==2);
        // Player position goes through the char-based commands; the GTA3-era player
        // opcodes 0x0054/0x0170 are unimplemented (default case) in both SA images.
        static_assert(script::GetPlayerChar==0x01F5&&script::GetCharCoordinates==0x00A0&&script::GetCharHeading==0x0172);
        script::Code playerChar(script::GetPlayerChar);
        playerChar.integer(0).output();
        const unsigned char expectedChar[]={0xF5,0x01, 0x01,0,0,0,0, 0x03,0,0};
        CHECK(playerChar.ok()&&playerChar.size()==sizeof(expectedChar)&&!std::memcmp(playerChar.data(),expectedChar,sizeof(expectedChar)));
        script::Code heading(script::GetCharHeading);
        heading.integer(7).output();
        CHECK(heading.ok()&&heading.size()==10&&heading.data()[0]==0x72&&heading.data()[1]==0x01);
        script::Code many(script::LoadAllModelsNow);
        for(int i=0;i<32;++i) many.output();
        CHECK(!many.ok());
        script::Code none(script::LoadAllModelsNow);
        CHECK(none.ok()&&none.size()==2&&none.data()[0]==0x8B&&none.data()[1]==0x03);
        // Heading 0 faces +Y: cars 8 m ahead, left-to-right along +X, turned to face the player.
        const auto p=script::sideBySide(10.f,20.f,0.f);
        CHECK(std::fabs(p[0].x-6.f)<1e-4f&&std::fabs(p[1].x-10.f)<1e-4f&&std::fabs(p[2].x-14.f)<1e-4f);
        CHECK(std::fabs(p[1].y-28.f)<1e-4f&&std::fabs(p[0].heading-180.f)<1e-4f);
        const auto q=script::sideBySide(0.f,0.f,90.f);
        CHECK(std::fabs(q[1].x+8.f)<1e-3f&&std::fabs(q[1].y)<1e-3f&&std::fabs(q[0].y+4.f)<1e-3f&&std::fabs(q[0].heading-270.f)<1e-4f);
        static_assert(script::localVarsOffset==0x3C&&script::currentIpOffset==0x14&&script::notFlagOffset==0xD2&&scriptProcessOneCommand==0x469EB0);
    }
    std::puts("native residency, independent draws, stock fallback, reference reuse and cleanup passed");
}

