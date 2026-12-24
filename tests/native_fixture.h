#pragma once
#include "native_assets.h"
#include "uc_signing.h"
#include <array>
#include <bit>
#include <fstream>

namespace fixture {
using unity::AssetBytes;
inline void word(AssetBytes& out, std::uint32_t value) {
    for (unsigned i=0;i<4;++i) out.push_back(static_cast<std::uint8_t>(value>>(8*i)));
}
inline void real(AssetBytes& out, float value) { word(out, std::bit_cast<std::uint32_t>(value)); }
inline AssetBytes words(std::initializer_list<std::uint32_t> values) {
    AssetBytes out; for (auto v:values) word(out,v); return out;
}
inline AssetBytes join(std::initializer_list<AssetBytes> list) {
    AssetBytes out; for (const auto& v:list) out.insert(out.end(),v.begin(),v.end()); return out;
}
inline AssetBytes chunk(std::uint32_t type, AssetBytes bytes={}) {
    auto out=words({type,static_cast<std::uint32_t>(bytes.size()),0x1803FFFF});
    out.insert(out.end(),bytes.begin(),bytes.end()); return out;
}
inline AssetBytes model(bool tall) {
    auto frame=words({1});
    for (float v:{1.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f}) real(frame,v);
    word(frame,UINT32_MAX); word(frame,0);
    // Opaque prelit rectangular marker, intentionally simple for draw-routing validation.
    auto geo=words({0x0A,12,8,1});
    for (int i=0;i<8;++i) geo.insert(geo.end(),{static_cast<std::uint8_t>(tall?40:240),
        static_cast<std::uint8_t>(tall?180:80),static_cast<std::uint8_t>(tall?240:40),255});
    constexpr unsigned char faces[][3]={{0,2,1},{0,3,2},{4,5,6},{4,6,7},{0,1,5},{0,5,4},
        {1,2,6},{1,6,5},{2,3,7},{2,7,6},{3,0,4},{3,4,7}};
    for (const auto& f:faces) geo.insert(geo.end(),{f[1],0,f[0],0,0,0,f[2],0});
    for (float v:{0.f,0.f,0.f,4.f}) real(geo,v);
    word(geo,1); word(geo,0);
    const float width=tall?0.8f:1.0f, height=tall?2.f:0.75f;
    for (int layer=0;layer<2;++layer)
        for (int vertex=0;vertex<4;++vertex) {
            real(geo, vertex==0||vertex==3?-width:width);
            real(geo, vertex<2?-2.f:2.f);
            real(geo,layer?height:0.f);
        }
    auto mat=words({0,0xFFFFFFFF,0,0});
    for (float v:{1.f,1.f,1.f}) real(mat,v);
    auto material=chunk(7,join({chunk(1,mat),chunk(3)}));
    auto geometry=chunk(15,join({chunk(1,geo),chunk(8,join({chunk(1,words({1,UINT32_MAX})),material})),chunk(3)}));
    return chunk(16,join({chunk(1,words({1,0,0})),chunk(14,join({chunk(1,frame),chunk(3)})),
        chunk(26,join({chunk(1,words({1})),geometry})),chunk(20,join({chunk(1,words({0,0,5,0})),chunk(3)})),chunk(3)}));
}
inline AssetBytes dictionary() {
    auto texture=words({9,0}); texture.resize(72,0);
    const char name[]="fixture"; std::memcpy(texture.data()+8,name,sizeof(name));
    word(texture,0x200); word(texture,0x31545844);
    texture.insert(texture.end(),{4,0,4,0,4,1,4,8});
    word(texture,8); texture.resize(100,0);
    return chunk(22,join({chunk(1,{1,0,2,0}),chunk(21,join({chunk(1,texture),chunk(3)})),chunk(3)}));
}
// Development weapon fixture: UnityAssets\wa.*, wb.*, weapons.json (exact sizes and
// SHA-256) signed into weapons.sig with an ephemeral key; only the public key is kept.
inline std::string weaponManifest(const std::array<AssetBytes, 4>& files, std::uint32_t baseModel,
    std::uint64_t version = 1) {
    std::string entries;
    const char* names[4]={"wa.dff","wa.txd","wb.dff","wb.txd"};
    for (int v=0; v<2; ++v) {
        std::string refs;
        for (int k=0; k<2; ++k) {
            const auto& bytes=files[v*2+k];
            std::array<std::uint8_t,uc::security::kSha256Size> digest{};
            if (uc::security::Sha256(bytes,digest)!=uc::security::Status::Ok) return {};
            const char* kind=k?"txd":"dff";
            refs+=std::string(",\"")+kind+"\":\""+names[v*2+k]+"\",\""+kind+"_size\":"+std::to_string(bytes.size())+
                ",\""+kind+"_sha256\":\""+uc::security::ToHex(digest)+"\"";
        }
        entries+=std::string(v?",":"")+"{\"asset_id\":\"weapon_"+(v?"b":"a")+"\",\"base_model\":"+std::to_string(baseModel)+refs+"}";
    }
    return "{\"schema_version\":1,\"manifest_version\":"+std::to_string(version)+",\"weapons\":["+entries+"]}";
}
inline bool createWeapons(const std::filesystem::path& game, const std::array<AssetBytes, 4>* custom = nullptr,
    std::uint32_t baseModel = 355) {
    namespace fs=std::filesystem;
    if (!fs::create_directory(game)) return false; // never overwrites
    const auto root=game/L"UnityAssets";
    if (!fs::create_directory(root)) return false;
    const std::array<AssetBytes,4> files=custom?*custom:std::array<AssetBytes,4>{model(false),dictionary(),model(true),dictionary()};
    const char* names[4]={"wa.dff","wa.txd","wb.dff","wb.txd"};
    for (int i=0;i<4;++i) if (!uc::signing::WriteAll(root/names[i],files[i].data(),files[i].size())) return false;
    const auto manifest=weaponManifest(files,baseModel);
    std::vector<std::uint8_t> priv,pub;
    std::array<std::uint8_t,uc::security::kSignatureSize> sig{};
    const std::vector<std::uint8_t> bytes(manifest.begin(),manifest.end());
    return !manifest.empty() && uc::signing::WriteAll(root/"weapons.json",bytes.data(),bytes.size()) &&
        uc::signing::GenerateKeyPair(priv,pub)==uc::security::Status::Ok &&
        uc::signing::Sign(priv,bytes,sig)==uc::security::Status::Ok &&
        uc::signing::WriteAll(root/"weapons.sig",sig.data(),sig.size()) &&
        uc::signing::WriteAll(game/"fixture.public",pub.data(),pub.size());
}
inline bool create(const std::filesystem::path& game, const std::array<AssetBytes, 4>* custom = nullptr) {
    namespace fs=std::filesystem;
    // Refuse existing destinations; fixture generation never overwrites assets.
    if (!fs::create_directory(game)) return false;
    const auto root=game/L"UnityAssets";
    fs::create_directory(root);
    auto write=[&](const char* name,const AssetBytes& data) {
        return uc::signing::WriteAll(root/name,data.data(),data.size());
    };
    if (!write("a.dff",custom?(*custom)[0]:model(false)) || !write("b.dff",custom?(*custom)[2]:model(true)) ||
        !write("a.txd",custom?(*custom)[1]:dictionary()) || !write("b.txd",custom?(*custom)[3]:dictionary())) return false;
    const std::string manifest=R"({"vehicles":[{"asset_id":"variant_a","base_model":560,"dff":"a.dff","txd":"a.txd"},{"asset_id":"variant_b","base_model":560,"dff":"b.dff","txd":"b.txd"}]})";
    if (!uc::signing::WriteAll(root/"manifest.json",manifest.data(),manifest.size())) return false;
    std::vector<std::uint8_t> priv,pub;
    return uc::signing::GenerateKeyPair(priv,pub)==uc::security::Status::Ok &&
        uc::signing::SignAssetRoot(root,priv,1)==uc::security::Status::Ok &&
        uc::signing::WriteAll(game/"fixture.public",pub.data(),pub.size());
}
}

