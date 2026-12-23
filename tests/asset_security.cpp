// Automated tampering tests. No framework; exit code != 0 on any failure.
#include <chrono>
#include <cstdio>
#include <random>

#include "uc_signing.h"

namespace fs = std::filesystem;
using namespace uc;
using security::Status;
using nlohmann::json;

static int g_pass = 0, g_fail = 0, g_skip = 0;
static void Expect(const char* name, Status got, Status want) {
    if (got == want) { ++g_pass; return; }
    ++g_fail;
    std::printf("FAIL %-44s got=%s want=%s\n", name, security::StatusName(got), security::StatusName(want));
}
static void Skip(const char* name, const char* why) { ++g_skip; std::printf("SKIP %s (%s)\n", name, why); }
static std::span<const std::uint8_t> Span(const std::string& s) { return {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()}; }

static const std::string kHash(64, 'a');
static std::string Doc(const std::string& dff = "vehicles/a/a.dff", const std::string& id = "sultan_01",
                       const std::string& txd = "vehicles/a/a.txd") {
    json v = {{"asset_id", id}, {"base_model", 560}, {"dff", dff}, {"dff_size", 4}, {"dff_sha256", kHash},
              {"txd", txd}, {"txd_size", 4}, {"txd_sha256", kHash}};
    return json{{"schema_version", 1}, {"manifest_version", 5}, {"vehicles", json::array({v})}}.dump();
}
static std::string Replace(std::string s, const std::string& a, const std::string& b) {
    auto p = s.find(a); if (p != std::string::npos) s.replace(p, a.size(), b); return s;
}
static Status Parse(const std::string& s, const security::Limits& l = {}) {
    security::Manifest m; return security::ParseManifest(Span(s), l, m);
}

// ---- on-disk fixture ------------------------------------------------------
struct Fixture {
    fs::path root, outside;
    std::vector<std::uint8_t> priv, pub;
    security::Limits lim;
    explicit Fixture(const char* tag) {
        std::random_device rd;
        root = fs::temp_directory_path() / ("ucsec_" + std::string(tag) + "_" + std::to_string(rd()));
        outside = root.string() + "_outside";
        fs::create_directories(root / "vehicles" / "a"); fs::create_directories(outside);
        signing::GenerateKeyPair(priv, pub);  // ephemeral dev keypair per fixture
        Put("vehicles/a/a.dff", "DFF1"); Put("vehicles/a/a.txd", "TXD1");
        json v = {{"asset_id", "sultan_01"}, {"base_model", 560}, {"dff", "vehicles/a/a.dff"}, {"txd", "vehicles/a/a.txd"}};
        std::string t = json{{"vehicles", json::array({v})}}.dump();
        signing::WriteAll(root / "manifest.json", t.data(), t.size());
        Status s = signing::SignAssetRoot(root, priv, 5);
        if (s != Status::Ok) std::printf("fixture signing failed: %s\n", security::StatusName(s));
    }
    ~Fixture() { std::error_code ec; fs::remove_all(root, ec); fs::remove_all(outside, ec); }
    void Put(const char* rel, const std::string& c) { signing::WriteAll(root / rel, c.data(), c.size()); }
    Status Verify(std::string* d = nullptr) {
        security::Manifest m;
        Status s = security::VerifyManifestFile(root.wstring(), pub, lim, m, d);
        return s != Status::Ok ? s : security::VerifyAllFiles(root.wstring(), m, lim, d);
    }
    std::vector<std::uint8_t> Read(const char* rel) { std::vector<std::uint8_t> b; signing::ReadAll(root / rel, b); return b; }
    void Write(const char* rel, const std::vector<std::uint8_t>& b) { signing::WriteAll(root / rel, b.data(), b.size()); }
};

int main() {
    // ---------- parse-level: strict JSON / schema / path ----------
    Expect("valid doc parses", Parse(Doc()), Status::Ok);
    Expect("empty input", Parse(""), Status::BadJson);
    Expect("trailing garbage", Parse(Doc() + "x"), Status::BadJson);
    Expect("second document appended", Parse(Doc() + "{}"), Status::BadJson);
    Expect("comment prefix", Parse("/*x*/" + Doc()), Status::BadJson);
    Expect("UTF-8 BOM", Parse("\xEF\xBB\xBF" + Doc()), Status::BadJson);
    Expect("invalid UTF-8 in string", Parse(Replace(Doc(), "sultan_01", "sult\xFF")), Status::BadJson);
    Expect("duplicate key", Parse(Replace(Doc(), "\"base_model\":560", "\"base_model\":560,\"base_model\":561")), Status::BadJson);
    Expect("deep nesting", Parse(std::string(40, '[') + std::string(40, ']')), Status::BadJson);
    Expect("unknown top-level field", Parse(Replace(Doc(), "{\"manifest_version\"", "{\"extra\":1,\"manifest_version\"")), Status::BadSchema);
    Expect("unknown vehicle field", Parse(Replace(Doc(), "\"base_model\":560", "\"base_model\":560,\"extra\":1")), Status::BadSchema);
    Expect("missing field", Parse(Replace(Doc(), "\"base_model\":560,", "")), Status::BadSchema);
    Expect("schema_version 2", Parse(Replace(Doc(), "\"schema_version\":1", "\"schema_version\":2")), Status::BadSchema);
    Expect("base_model float", Parse(Replace(Doc(), "560", "560.0")), Status::BadSchema);
    Expect("base_model string", Parse(Replace(Doc(), "560", "\"560\"")), Status::BadSchema);
    Expect("base_model negative", Parse(Replace(Doc(), "560", "-1")), Status::BadSchema);
    Expect("base_model 399", Parse(Replace(Doc(), "560", "399")), Status::BadSchema);
    Expect("base_model 612", Parse(Replace(Doc(), "560", "612")), Status::BadSchema);
    Expect("uppercase hex", Parse(Replace(Doc(), kHash, std::string(64, 'A'))), Status::BadSchema);
    Expect("short hash", Parse(Replace(Doc(), kHash, "abcd")), Status::BadSchema);
    Expect("size zero", Parse(Replace(Doc(), "\"dff_size\":4", "\"dff_size\":0")), Status::BadSchema);
    Expect("bad asset_id charset", Parse(Doc("vehicles/a/a.dff", "bad id!")), Status::BadSchema);
    Expect("dff with .txd extension", Parse(Doc("vehicles/a/a.txd")), Status::BadPath);
    Expect("txd with .dff extension", Parse(Doc("vehicles/a/a.dff", "x", "vehicles/a/b.dff")), Status::BadPath);
    {   // duplicates across two vehicles
        json d = json::parse(Doc()); json v = d["vehicles"][0];
        d["vehicles"].push_back(v);
        Expect("duplicate asset_id", Parse(d.dump()), Status::BadSchema);
        d["vehicles"][1]["asset_id"] = "other";
        Expect("duplicate file path", Parse(d.dump()), Status::BadSchema);
        security::Limits l; l.max_vehicles = 1;
        Expect("too many vehicles", Parse(d.dump(), l), Status::LimitExceeded);
    }
    { security::Limits l; l.max_manifest_bytes = 100; Expect("manifest too large", Parse(Doc(), l), Status::LimitExceeded); }
    { security::Limits l; l.max_file_bytes = 2; Expect("declared size over max_file_bytes", Parse(Doc(), l), Status::LimitExceeded); }
    { security::Limits l; l.max_total_bytes = 7; Expect("declared total over max_total_bytes", Parse(Doc(), l), Status::LimitExceeded); }

    const char* bad_paths[] = {"../x.dff", "vehicles/../../x.dff", "/abs/x.dff", "C:/x.dff", "C:x.dff", "a\\b.dff",
        "a//b.dff", "./a.dff", "a/./b.dff", "CON.dff", "a/nul.dff", "a/COM1.dff", "a/lpt9.txt.dff", "a.dff.", "a/b.dff ",
        "a:stream.dff", ".hidden.dff", "a/b/", "", "\\\\server\\share\\x.dff", "a/\x01.dff", "\xC3\xBCnicode.dff",
        "a/~1.dff", "a/b?.dff", "a/a..dff", "a/a/a/a/a/a/a/a/a/x.dff"};
    for (const char* p : bad_paths) Expect(("bad path: " + std::string(p)).c_str(), Parse(Doc(p)), Status::BadPath);
    Expect("path too long", Parse(Doc(std::string(300, 'a') + ".dff")), Status::BadPath);
    Expect("direct ValidateRelativePath ok", security::ValidateRelativePath("vehicles/a/a.dff", {}), Status::Ok);

    // ---------- crypto ----------
    {
        Fixture f("crypto");
        Expect("valid signed tree verifies", f.Verify(), Status::Ok);
        auto mf = f.Read("manifest.json"); auto sig = f.Read("manifest.sig");
        auto flipped = mf; flipped[mf.size() / 2] ^= 1;
        security::Manifest m;
        Expect("manifest 1-bit flip", security::VerifyManifest(flipped, sig, f.pub, f.lim, m), Status::BadSignature);
        auto sig2 = sig; sig2[10] ^= 1;
        Expect("signature 1-bit flip", security::VerifyManifest(mf, sig2, f.pub, f.lim, m), Status::BadSignature);
        auto trunc = sig; trunc.pop_back();
        Expect("signature truncated", security::VerifyManifest(mf, trunc, f.pub, f.lim, m), Status::BadSignatureFormat);
        auto longer = sig; longer.push_back(0);
        Expect("signature extended", security::VerifyManifest(mf, longer, f.pub, f.lim, m), Status::BadSignatureFormat);
        Expect("signature all zero", security::VerifyManifest(mf, std::vector<std::uint8_t>(64, 0), f.pub, f.lim, m), Status::BadSignature);
        std::vector<std::uint8_t> p2, k2; signing::GenerateKeyPair(p2, k2);
        Expect("wrong public key", security::VerifyManifest(mf, sig, k2, f.lim, m), Status::BadSignature);
        auto badkey = f.pub; badkey[0] ^= 1;
        Expect("malformed public key header", security::VerifyManifest(mf, sig, badkey, f.lim, m), Status::BadKey);
        Expect("short public key", security::VerifyManifest(mf, sig, std::span(f.pub).first(40), f.lim, m), Status::BadKey);
        // valid signature must not bypass strict validation
        std::string evil = Doc("../escape.dff");
        std::array<std::uint8_t, 64> es{}; signing::Sign(f.priv, Span(evil), es);
        Expect("signed manifest with traversal path", security::VerifyManifest(Span(evil), es, f.pub, f.lim, m), Status::BadPath);
        std::string dup = Replace(Doc(), "\"base_model\":560", "\"base_model\":560,\"base_model\":561");
        signing::Sign(f.priv, Span(dup), es);
        Expect("signed manifest with duplicate key", security::VerifyManifest(Span(dup), es, f.pub, f.lim, m), Status::BadJson);
        security::Limits floor = f.lim; floor.min_manifest_version = 6;
        Expect("rollback: version below floor", security::VerifyManifest(mf, sig, f.pub, floor, m), Status::Rollback);
        floor.min_manifest_version = 5;
        Expect("version equal to floor accepted", security::VerifyManifest(mf, sig, f.pub, floor, m), Status::Ok);
    }
    // ---------- on-disk tampering ----------
    {   Fixture f("dff"); auto b = f.Read("vehicles/a/a.dff"); b[1] ^= 1; f.Write("vehicles/a/a.dff", b);
        Expect("DFF byte flipped (same size)", f.Verify(), Status::HashMismatch); }
    {   Fixture f("txd"); auto b = f.Read("vehicles/a/a.txd"); b[0] ^= 0x80; f.Write("vehicles/a/a.txd", b);
        Expect("TXD byte flipped (same size)", f.Verify(), Status::HashMismatch); }
    {   Fixture f("grow"); f.Put("vehicles/a/a.dff", "DFF1-extra");
        Expect("DFF size changed", f.Verify(), Status::SizeMismatch); }
    {   Fixture f("miss"); fs::remove(f.root / "vehicles/a/a.txd");
        Expect("TXD missing", f.Verify(), Status::NotFound); }
    {   Fixture f("man"); auto b = f.Read("manifest.json"); b.insert(b.begin() + 1, ' '); f.Write("manifest.json", b);
        Expect("manifest bytes altered on disk", f.Verify(), Status::BadSignature); }
    {   Fixture f("nosig"); fs::remove(f.root / "manifest.sig");
        Expect("manifest.sig missing", f.Verify(), Status::NotFound); }
    {   Fixture f("limit"); f.lim.max_file_bytes = 3;
        Expect("max_file_bytes enforced on load", f.Verify(), Status::LimitExceeded); }
    {   Fixture f("bigman"); f.lim.max_manifest_bytes = 50;
        Expect("max_manifest_bytes enforced on load", f.Verify(), Status::LimitExceeded); }
    {   Fixture f("dir"); fs::remove(f.root / "vehicles/a/a.dff"); fs::create_directory(f.root / "vehicles/a/a.dff");
        Expect("asset replaced by directory", f.Verify(), Status::BadPath); }
    {   Fixture f("lnk"); fs::path copy = f.outside / "a.dff"; signing::WriteAll(copy, "DFF1", 4);
        fs::remove(f.root / "vehicles/a/a.dff");
        try { fs::create_symlink(copy, f.root / "vehicles/a/a.dff");
              Expect("file symlink with matching hash", f.Verify(), Status::BadPath);
        } catch (const fs::filesystem_error&) { Skip("file symlink with matching hash", "symlink creation needs privilege/dev mode"); } }
    {   Fixture f("jct"); signing::WriteAll(f.outside / "a.dff", "DFF1", 4); signing::WriteAll(f.outside / "a.txd", "TXD1", 4);
        fs::remove_all(f.root / "vehicles/a");
        try { fs::create_directory_symlink(f.outside, f.root / "vehicles/a");
              Expect("directory symlink escaping root", f.Verify(), Status::BadPath);
        } catch (const fs::filesystem_error&) { Skip("directory symlink escaping root", "symlink creation needs privilege/dev mode"); } }
    {   Fixture f("rw"); // writer holding the file open must make the load fail, not race
        HANDLE h = CreateFileW((f.root / "vehicles/a/a.dff").c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        Status s = f.Verify(); if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        Expect("file open for writing by another process", s, Status::IoError); }

    std::printf("\nresults: %d passed, %d failed, %d skipped\n", g_pass, g_fail, g_skip);
    return g_fail == 0 ? 0 : 1;
}
