#include "native_visuals.hpp"
#include "native_fixture.h"
#include <cstdlib>
#include <cstdio>
#include <map>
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
void* __cdecl render(void* p){lastDraw=p;drawnX=ltm(p)->pos[0];if(clumps.contains(static_cast<Clump*>(p)))current=&changedDictionary;return p;}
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
    const auto patch=gatewayPatch(drawEntry+0x100);
    CHECK(patch[0]==0xE9&&patch[1]==0xFB&&patch[2]==0&&patch[5]==0x90&&patch[6]==0x90&&patch[7]==originalEntry[7]);
    std::puts("native residency, independent draws, stock fallback, reference reuse and cleanup passed");
}

