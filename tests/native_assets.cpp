#include "native_assets.h"
#include "uc_signing.h"
#include "gta_native_profile.h"
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <initializer_list>
#include <fstream>

namespace {
using unity::AssetBytes;
using unity::NativeAssetData;
void require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
void word(AssetBytes& out, std::uint32_t value) {
    auto* bytes = reinterpret_cast<const std::uint8_t*>(&value);
    out.insert(out.end(), bytes, bytes + 4);
}
AssetBytes words(std::initializer_list<std::uint32_t> values) {
    AssetBytes out;
    for (auto value : values) word(out, value);
    return out;
}
AssetBytes chunk(std::uint32_t type, AssetBytes data = {}) {
    auto out = words({type, static_cast<std::uint32_t>(data.size()), 0x1803FFFF});
    out.insert(out.end(), data.begin(), data.end());
    return out;
}
AssetBytes join(std::initializer_list<AssetBytes> parts) {
    AssetBytes out;
    for (const auto& part : parts) out.insert(out.end(), part.begin(), part.end());
    return out;
}
struct RawAsset { AssetBytes dff, txd; };
RawAsset sample() {
    auto frame = words({1});
    frame.resize(60, 0);
    std::memset(frame.data() + 52, 0xff, 4);
    auto geometry_info = words({2, 1, 3, 1});
    // One triangle referencing three vertices and material zero.
    geometry_info.insert(geometry_info.end(), {1,0,0,0,0,0,2,0});
    geometry_info.resize(40, 0);
    word(geometry_info, 1); word(geometry_info, 0);
    geometry_info.resize(84, 0);
    auto material = chunk(7, join({chunk(1, AssetBytes(28, 0)), chunk(3)}));
    auto geometry = chunk(15, join({chunk(1, geometry_info),
        chunk(8, join({chunk(1, words({1, UINT32_MAX})), material})), chunk(3)}));
    auto dff = chunk(16, join({chunk(1, words({1,0,0})),
        chunk(14, join({chunk(1, frame), chunk(3)})),
        chunk(26, join({chunk(1, words({1})), geometry})),
        chunk(20, join({chunk(1, words({0,0,0,0})), chunk(3)})),
        chunk(3, chunk(0x253F2FA, {1,2,3,4}))}));
    const auto original_size = dff.size();
    dff.insert(dff.end(), {0,0,0,0}); // legacy trailing padding is not streamed
    auto texture = words({9, 0});
    texture.resize(72, 0);
    word(texture, 0x200); word(texture, 0x31545844);
    texture.insert(texture.end(), {4,0,4,0,4,1,4,8});
    word(texture, 8); texture.resize(100, 0);
    auto txd = chunk(22, join({chunk(1, {1,0,2,0}),
        chunk(21, join({chunk(1, texture), chunk(3)})), chunk(3)}));
    require(dff.size() == original_size + 4, "fixture layout");
    return {std::move(dff), std::move(txd)};
}

struct Fake {
    int opens{}, closes{}, dict_reads{}, clump_reads{}, dict_destroys{}, clump_destroys{};
    int fail{};
    bool order_ok = true;
    int original{}, dictionary{}, clump{}, stream{};
    void* current = &original;
} engine;
void* __cdecl open_stream(int type, int access, const void*) {
    ++engine.opens;
    engine.order_ok &= type == 3 && access == 1;
    if (engine.fail == 3 && engine.opens == 2) return nullptr;
    return &engine.stream;
}
int __cdecl close_stream(void*, void*) { ++engine.closes; return engine.fail == 6 && engine.closes == 2 ? 0 : 1; }
int __cdecl find_chunk(void*, std::uint32_t type, std::uint32_t*, std::uint32_t*) {
    engine.order_ok &= type == (engine.opens == 1 ? 22u : 16u);
    return !(engine.fail == 4 && engine.opens == 2);
}
void* __cdecl read_dictionary(void*) { ++engine.dict_reads; return engine.fail == 1 ? nullptr : &engine.dictionary; }
void* __cdecl current_dictionary() { return engine.current; }
void* __cdecl set_dictionary(void* value) { return engine.current = value; }
int __cdecl destroy_dictionary(void*) {
    ++engine.dict_destroys;
    engine.order_ok &= engine.current == &engine.original &&
        (engine.fail != 0 || engine.clump_destroys == 1);
    return engine.fail == 5 ? 0 : 1;
}
void* __cdecl read_clump(void*) {
    ++engine.clump_reads;
    engine.order_ok &= engine.current == &engine.dictionary;
    return engine.fail == 2 ? nullptr : &engine.clump;
}
int __cdecl destroy_clump(void*) { ++engine.clump_destroys; return 1; }
const unity::RenderWareApi api{open_stream, close_stream, find_chunk, read_dictionary,
    current_dictionary, set_dictionary, destroy_dictionary, read_clump, destroy_clump};
void reset(int fail) {
    engine = Fake{};
    engine.current = &engine.original;
    engine.fail = fail;
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        using namespace unity::gta_profile;
        constexpr std::array<unsigned char, 8> samp_call{0x00,0xE8,0x4A,0x3A,0xB6,0x0F,0xB9,0x90};
        require(call_bytes(process_game) == original_bytes, "original GTA call encoding");
        require(call_bytes(0x10000000 + samp_process_rva) == samp_call, "verified SA-MP call encoding");
        constexpr std::array<unsigned char, 8> observed_gta{0x90,0xE8,0x5A,0xD5,0xFF,0xFF,0xE9,0xA5};
        constexpr std::array<unsigned char, 8> observed_samp{0x90,0xE8,0x4A,0x3A,0x9A,0x03,0xE9,0xA5};
        constexpr auto live_samp = 0x03E40000u + samp_process_rva;
        require(calls(observed_gta, process_game) && !calls(observed_gta, live_samp), "adjacent audio patches preserve GTA CALL");
        require(calls(observed_samp, live_samp) && !calls(observed_samp, process_game), "late SA-MP wrapper recognized");
        const auto hooked = call_bytes(observed_samp, 0x65141000);
        require(hooked[0] == observed_samp[0] && hooked[6] == observed_samp[6] && hooked[7] == observed_samp[7] &&
            calls(hooked, 0x65141000), "hook changes only CALL displacement");
        require(call_bytes(hooked, live_samp) == observed_samp, "exact SA-MP CALL restored");
        auto modified_neighbors = hooked;
        modified_neighbors[0] ^= 1; modified_neighbors[7] ^= 1;
        require(calls(modified_neighbors, 0x65141000), "ownership independent of adjacent bytes");
        const auto restored = call_bytes(modified_neighbors, live_samp);
        require(restored[0] == modified_neighbors[0] && restored[7] == modified_neighbors[7] && calls(restored, live_samp),
            "restoration preserves later neighbor edits");
        auto foreign = hooked; foreign[1] = 0xE9;
        require(!calls(foreign, 0x65141000) && !calls(call_bytes(hooked, process_game), 0x65141000), "foreign branch and target refused");
        const auto as_word = [](const std::array<unsigned char, 8>& bytes) {
            LONG64 value{};
            std::memcpy(&value, bytes.data(), bytes.size());
            return value;
        };
        auto concurrent = observed_samp;
        concurrent[7] ^= 1;
        alignas(8) volatile LONG64 live_word = as_word(concurrent);
        require(InterlockedCompareExchange64(&live_word, as_word(hooked), as_word(observed_samp)) == as_word(concurrent) &&
            live_word == as_word(concurrent), "CAS rejects concurrent adjacent edit");
        const auto fresh_hook = call_bytes(concurrent, 0x65141000);
        require(InterlockedCompareExchange64(&live_word, as_word(fresh_hook), as_word(concurrent)) == as_word(concurrent) &&
            live_word == as_word(fresh_hook), "CAS installs using verified fresh snapshot");
        require(InterlockedCompareExchange64(&live_word, as_word(call_bytes(fresh_hook, live_samp)), as_word(fresh_hook)) == as_word(fresh_hook) &&
            live_word == as_word(concurrent), "CAS restores CALL without reverting adjacent edit");
        constexpr auto audio_base = 0x04AD0000u;
        constexpr std::array<unsigned char, 10> live_before{0xE9,0x94,0xB1,0x61,0x04,0x90,0x90,0x90,0x90,0x90};
        constexpr std::array<unsigned char, 5> live_after{0xE9,0xA5,0xB1,0x61,0x04};
        require(audio_preceding(audio_base) == live_before && audio_following(audio_base) == live_after, "verified audio adjacent jumps");
        constexpr std::array<unsigned char, 30> live_before_stub{0x9C,0x60,0xC7,0x05,0xD0,0xF0,0xC3,0,0,0,0,0,
            0xC7,0x05,0xB0,0xEC,0x24,0x05,1,0,0,0,0x61,0x9D,0xFF,0x25,0x08,0x16,0xBF,0x04};
        constexpr std::array<unsigned char, 36> live_after_stub{0x9C,0x60,0xC7,0x05,0xB0,0xEC,0x24,0x05,0,0,0,0,0x51,
            0xE8,0xC7,0xD2,0x7B,0,0xA3,0xB8,0xEC,0x24,0x05,0x61,0x9D,0xB9,0x90,0xBC,0xB6,0,0xFF,0x25,0x0C,0x16,0xBF,0x04};
        require(audio_before_entry(audio_base) == live_before_stub && audio_after_entry(audio_base) == live_after_stub,
            "relocation-aware audio trampoline signatures");
        require(audio_before_entry(audio_base + 0x10000) != live_before_stub &&
            audio_after_entry(audio_base + 0x10000) != live_after_stub, "audio relocation checks remain exact");
        const auto relocated = samp_entry_bytes(0x20000000);
        require(relocated[9] == 0x20 && relocated[14] == 0x20 && relocated[6] == 0x88 && relocated[11] == 0xA4,
            "SA-MP entry relocation encoding");
        if (argc == 3) {
            const std::filesystem::path dff(argv[1]), txd(argv[2]);
            NativeAssetData data;
            const auto reason = unity::prepare_native_asset(dff.parent_path().parent_path(),
                {"preflight", 560, dff, txd}, data);
            if (reason) throw std::runtime_error(reason);
            std::cout << "Local asset preflight validated\n";
            return 0;
        }
        auto raw = sample();
        const auto original_size = raw.dff.size();
        NativeAssetData data(raw.dff, raw.txd);
        require(!unity::validate_native_asset(data), "valid RenderWare data");
        require(data.dff_size() == original_size - 20, "collision plugin and trailing data removed");
        const auto reject = [](RawAsset invalid, const char* message) {
            NativeAssetData unvalidated(std::move(invalid.dff), std::move(invalid.txd));
            require(unity::validate_native_asset(unvalidated) != nullptr, message);
            reset(0);
            unity::NativeAssetProbe probe(std::move(unvalidated));
            require(probe.execute(api, GetCurrentThreadId()) != nullptr && engine.opens == 0,
                "invalid data cannot reach engine");
        };
        auto invalid = sample(); invalid.dff.resize(20);
        reject(std::move(invalid), "truncated DFF rejected");
        invalid = sample(); invalid.txd[8] = 0; invalid.txd[10] = 0;
        reject(std::move(invalid), "unsupported version rejected");
        invalid = sample(); invalid.txd[24] = 2;
        reject(std::move(invalid), "incorrect dictionary count rejected");
        invalid = sample(); invalid.txd[52] = 5;
        reject(std::move(invalid), "unsupported native texture platform rejected");
        invalid = sample(); invalid.txd[60] = '/';
        reject(std::move(invalid), "texture path rejected");
        namespace fs = std::filesystem;
        const auto fixture = fs::temp_directory_path() / (L"unitycore-native-" + std::to_wstring(GetCurrentProcessId()) +
            L"-" + std::to_wstring(GetTickCount64()));
        require(fs::create_directory(fixture), "unique test directory");
        struct Cleanup { fs::path path; ~Cleanup() { std::error_code error; fs::remove_all(path, error); } } cleanup{fixture};
        const auto root = fixture / L"UnityAssets";
        fs::create_directory(root);
        const auto write = [](const fs::path& path, const AssetBytes& bytes) {
            std::ofstream out(path, std::ios::binary);
            out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            require(!!out, "asset fixture write");
        };
        unity::VehicleAsset asset{"test", 560, root / L"test.dff", root / L"test.txd"};
        write(asset.dff, raw.dff);
        write(asset.txd, raw.txd);
        NativeAssetData prepared;
        require(!unity::prepare_native_asset(root, asset, prepared), "registered asset prepared");
        // The signed registry uses the existing verifier, then the exact returned bytes
        // are sanitized and loaded by the existing native preparation path.
        std::ofstream(root / "manifest.json") <<
            R"({"vehicles":[{"asset_id":"test","base_model":560,"dff":"test.dff","txd":"test.txd"}]})";
        std::vector<std::uint8_t> privateKey, publicKey;
        require(uc::signing::GenerateKeyPair(privateKey, publicKey) == uc::security::Status::Ok, "test key");
        require(uc::signing::SignAssetRoot(root, privateKey, 7) == uc::security::Status::Ok, "sign fixture");
        unity::AssetRegistry registry;
        require(std::string_view(registry.load_verified(fixture, publicKey, {})) == "assets_manifest_loaded",
            "signed registry loaded");
        const auto* signedAsset = registry.find("test");
        require(signedAsset && signedAsset->asset_version == 7 && signedAsset->verified_files, "signed revision");
        require(!unity::prepare_native_asset(root, *signedAsset, prepared), "verified native asset prepared");
        reset(0);
        unity::NativeAssetProbe verifiedProbe(prepared);
        require(!verifiedProbe.execute(api, GetCurrentThreadId()), "verified bytes reach native loader");
        auto modified = raw.dff;
        modified.back() ^= 1;
        write(asset.dff, modified);
        const auto tamper = unity::prepare_native_asset(root, *signedAsset, prepared);
        require(tamper && std::string_view(tamper) == uc::security::StatusName(uc::security::Status::HashMismatch),
            "same-size tampering rejected by existing hash verifier");
        reset(0);
        unity::NativeAssetProbe rejected(std::move(prepared));
        require(rejected.execute(api, GetCurrentThreadId()) != nullptr && engine.opens == 0, "tampered asset never reaches engine");
        fs::remove(asset.dff);
        require(unity::prepare_native_asset(root, asset, prepared) != nullptr, "missing file rejected");
        reset(0);
        unity::NativeAssetProbe stale(std::move(prepared));
        require(stale.execute(api, GetCurrentThreadId()) != nullptr && engine.opens == 0, "failed reload clears old data");
        asset.dff = fixture / L"outside.dff";
        write(asset.dff, raw.dff);
        require(unity::prepare_native_asset(root, asset, prepared) != nullptr, "outside root rejected");
        for (int failure = 0; failure <= 6; ++failure) {
            reset(failure);
            unity::NativeAssetProbe probe(data);
            require(probe.execute(api, GetCurrentThreadId() + 1) != nullptr && engine.opens == 0, "wrong thread rejected");
            const auto reason = probe.execute(api, GetCurrentThreadId());
            require((reason != nullptr) == (failure != 0), "native result");
            require(engine.order_ok && engine.current == &engine.original, "dictionary restored and cleanup order");
            require(engine.closes == engine.opens - (failure == 3 ? 1 : 0), "all opened streams closed");
            require(engine.dict_destroys == (failure == 1 ? 0 : 1), "dictionary ownership");
            require(engine.clump_destroys == (failure == 0 || failure >= 5 ? 1 : 0), "clump ownership");
            const auto opens = engine.opens;
            require(std::string_view(probe.execute(api, GetCurrentThreadId())) == "duplicate_load" && engine.opens == opens,
                "duplicate rejected");
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
