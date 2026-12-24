#include "native_fixture.h"
#include "native_weapon_assets.h"
#include <cstdio>
#include <cwchar>
// Usage:
//   UnityCoreNativeFixture <new-dir>                                   synthetic markers
//   UnityCoreNativeFixture <new-dir> <a.dff> <a.txd> <b.dff> <b.txd>   owner-supplied variants
//   UnityCoreNativeFixture --weapons <new-dir> [<a.dff> <a.txd> <b.dff> <b.txd> [base_model]]
//       development weapon fixture (signed weapons.json; base_model defaults to 355, AK-47)
// Owner files are validated by the existing native preflight and the vehicle or
// weapon visual subset before signing with an ephemeral key. No private key is written.
namespace {
bool load(const wchar_t* path, unity::AssetBytes& out) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const auto size = in.tellg();
    if (size < 12 || size > static_cast<std::streamoff>(32 * 1024 * 1024)) return false;
    out.resize(static_cast<std::size_t>(size));
    in.seekg(0);
    return static_cast<bool>(in.read(reinterpret_cast<char*>(out.data()), size));
}
bool loadAll(wchar_t** paths, std::array<unity::AssetBytes,4>& files) {
    for (int i=0;i<4;++i) if (!load(paths[i],files[i])) { std::fprintf(stderr,"cannot read input %d\n",i+1); return false; }
    return true;
}
int weapons(int argc, wchar_t** argv) {
    if (argc!=3 && argc!=7 && argc!=8) {
        std::fputs("usage: UnityCoreNativeFixture --weapons <new-dir> [a.dff a.txd b.dff b.txd [base_model]]\n", stderr);
        return 2;
    }
    std::uint32_t baseModel=355;
    if (argc==8) {
        wchar_t* end{};
        const auto value=std::wcstoul(argv[7],&end,10);
        if (!end || *end || value<unity::min_weapon_model || value>unity::max_weapon_model) {
            std::fputs("base_model must be a weapon model id (321..372)\n", stderr); return 2;
        }
        baseModel=static_cast<std::uint32_t>(value);
    }
    if (argc==3) {
        if (!fixture::createWeapons(argv[2],nullptr,baseModel)) return 1;
        std::puts("signed isolated weapon fixture created");
        return 0;
    }
    std::array<unity::AssetBytes,4> files;
    if (!loadAll(argv+3,files)) return 1;
    for (int v=0; v<2; ++v) {
        unity::NativeAssetData data;
        std::uint32_t removed{};
        if (const auto reason=unity::prepare_weapon_bytes(files[v*2],files[v*2+1],data,&removed)) { std::fprintf(stderr,"weapon %c rejected: %s\n",'a'+v,reason); return 1; }
        std::printf("weapon %c accepted (gunflash atomics removed for the clone: %u)\n",'a'+v,removed);
    }
    if (!fixture::createWeapons(argv[2],&files,baseModel)) return 1;
    std::printf("signed isolated weapon fixture created from owner-supplied variants (base_model %u)\n",baseModel);
    return 0;
}
}
int wmain(int argc,wchar_t** argv){
    try {
        if (argc>=2 && std::wcscmp(argv[1],L"--weapons")==0) return weapons(argc,argv);
        if (argc==2) {
            if (!fixture::create(argv[1])) return 1;
            std::puts("signed isolated fixture created");
            return 0;
        }
        if (argc!=6) { std::fputs("usage: UnityCoreNativeFixture <new-dir> [a.dff a.txd b.dff b.txd]\n", stderr); return 2; }
        std::array<unity::AssetBytes,4> files;
        if (!loadAll(argv+2,files)) return 1;
        for (int v=0; v<2; ++v) {
            unity::NativeAssetData data(files[v*2],files[v*2+1]);
            if (const auto reason=unity::validate_native_asset(data)) { std::fprintf(stderr,"variant %c rejected: %s\n",'a'+v,reason); return 1; }
            if (const auto reason=unity::prepare_vehicle_visual(data,0.7f)) { std::fprintf(stderr,"variant %c vehicle subset rejected: %s\n",'a'+v,reason); return 1; }
        }
        if (!fixture::create(argv[1],&files)) return 1;
        std::puts("signed isolated fixture created from owner-supplied variants");
        return 0;
    } catch(...) {return 1;}
}
