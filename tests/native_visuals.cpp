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
void* __cdecl setDict(void* p){return current=p;}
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
    {   // Presentation hooks: present -> clone draw -> restore, on the owner thread only.
        router.enable(eligible,present,restore);
        CHECK(router.draw(a,drawCaller,render)==a&&lastDraw==cloneA&&presented==1&&restored==1&&renderedBeforeRestore);
        CHECK(presentedEntity==&vehicles[0]&&presentedClone==cloneA&&ltm(cloneA)->pos[0]==0);
        CHECK(router.draw(c,drawCaller,render)==c&&lastDraw==c&&presented==1); // stock vehicle: not presented
        presentResult=false; // e.g. moving without mirrored wheels: stock drawn, partial state undone
        CHECK(router.draw(a,drawCaller,render)==a&&lastDraw==a&&presented==2&&restored==2&&renderedBeforeRestore);
        CHECK(router.faults()==0);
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

