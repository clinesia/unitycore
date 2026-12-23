#include "native_fixture.h"
#include <cstdio>
// Usage:
//   UnityCoreNativeFixture <new-dir>                                   synthetic markers
//   UnityCoreNativeFixture <new-dir> <a.dff> <a.txd> <b.dff> <b.txd>   owner-supplied variants
// Owner files are validated by the existing native preflight and the vehicle
// visual subset before signing with an ephemeral key. No private key is written.
namespace {
bool load(const wchar_t* path, unity::AssetBytes& out) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const auto size = in.tellg();
    if (size < 12 || size > static_cast<std::streamoff>(32 * 1024 * 1024)) return false;
    out.resize(static_cast<std::size_t>(size));
    in.seekg(0);
    return static_cast<bool>(in.read(reinterpret_cast<char*>(out.data()), size));
}
}
int wmain(int argc,wchar_t** argv){
    try {
        if (argc==2) {
            if (!fixture::create(argv[1])) return 1;
            std::puts("signed isolated fixture created");
            return 0;
        }
        if (argc!=6) { std::fputs("usage: UnityCoreNativeFixture <new-dir> [a.dff a.txd b.dff b.txd]\n", stderr); return 2; }
        std::array<unity::AssetBytes,4> files;
        for (int i=0;i<4;++i) if (!load(argv[2+i],files[i])) { std::fprintf(stderr,"cannot read input %d\n",i+1); return 1; }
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
