#pragma once
#include "gta_native_profile.h"
#include <array>
#include <cstdint>
#include <string_view>

// Development-only exact-host profiles for the native vehicle prototype.
//
// Each profile is selected only by the exact SHA-256 of the running gta_sa.exe.
// Every address below was derived from read-only static analysis of that exact
// executable (see docs/phase3b2-vehicle-runtime.md, section 2):
// - Version identity: the image entry signature used by common ASI loaders
//   (0x82457C == 0x94BF for 1.0 US, 0x8245BC == 0x94BF for 1.0 EU).
// - The 1.0 EU function bodies are byte-identical to the approved 1.0 US bodies
//   (32-byte comparison; only relocated rel32/absolute code operands differ),
//   relocated by +0x50 (RpClump block) and +0x40 (RwStream/RwFrame/RwTexDictionary).
// - Game functions, the CGame::Process call site, CEntity::Render and the data
//   globals below are byte-identical at identical addresses in both images.
// Live bytes are still compared against the on-disk image before any binding.
namespace unity::prototype {
struct HostProfile {
    std::string_view name;
    std::string_view sha256;
    std::uint32_t streamOpen, streamClose, streamFind, readDictionary, currentDictionary,
        setDictionary, destroyDictionary, readClump, destroyClump, cloneClump,
        frameLtm, frameTransform, frameUpdate, clumpRender;
};

// Identical in both supported images.
inline constexpr std::uint32_t vehiclePoolPointer = 0xB74494;
inline constexpr std::uint32_t engineInstance = 0xC97B24;
inline constexpr std::uint32_t getVehicle = 0x54FFF0;
inline constexpr std::uint32_t registerReference = 0x571B70;
inline constexpr std::uint32_t cleanupReference = 0x571A00;
inline constexpr std::uint32_t entityDrawCall = 0x53439C;  // CALL RpClumpRender in CEntity::Render
inline constexpr std::uint32_t entityDrawReturn = 0x5343A1;
// CRunningScript::ProcessOneCommand (plugin-sdk, __thiscall). Plain code, byte-identical
// in both images. CRunningScript::Init (0x4648E0) is a protection-section thunk in both
// images and is deliberately not used.
inline constexpr std::uint32_t scriptProcessOneCommand = 0x469EB0;
// SDK CPhysical layout (plugin-sdk VALIDATE_OFFSET): move/turn speed vectors.
inline constexpr std::uint32_t physicalMoveSpeed = 0x44, physicalTurnSpeed = 0x50;
// plugin-sdk layouts used by the per-draw clone presentation (read-only from the
// game): CAutomobile::m_aCarNodes (VALIDATE_OFFSET 0x648, RwFrame* per eCarNodes),
// CVehicle::m_nPrimaryColor / m_nSecondaryColor (0x434 / 0x435) and
// CVehicleModelInfo::ms_vehicleColourTable (CRGBA[128] at 0xB4E480; its code
// references sit at identical addresses in both supported images). RenderWare
// rpworld.h / rwcore.h: RwFrame::modelling 0x10; RpAtomic::geometry 0x18 and
// inClumpLink 0x40; RpClump atomic list head 0x08; RpGeometry::matList 0x20
// (materials, numMaterials); RpMaterial::color 0x04.
inline constexpr std::uint32_t automobileCarNodes = 0x648, vehiclePrimaryColour = 0x434, vehicleSecondaryColour = 0x435;
inline constexpr std::uint32_t vehicleColourTable = 0xB4E480, vehicleColourCount = 128;
inline constexpr std::uint32_t frameModelling = 0x10, atomicGeometry = 0x18, atomicClumpLink = 0x40, clumpAtomicList = 0x08;
inline constexpr std::uint32_t geometryMaterials = 0x20, materialColour = 0x04;
// Tuning (disassembly, same code and addresses in both images): SetupRender 0x6D64F0 publishes
// CVehicle+0x59C, the paint job texture, to SetEditableMaterialsCB 0x4C8220, which puts it on
// materials (texture at 0x00) whose texture name (RwTexture+0x10) marks it. 0x732250 reads the
// model id of an atomic at the plugin offset stored at 0x8D608C.
inline constexpr std::uint32_t vehicleRemapTexture = 0x59C, materialTexture = 0x00, textureName = 0x10;
inline constexpr std::uint32_t atomicIdOffset = 0x8D608C;
// Number plates (disassembly, same addresses in both images): SetupRender puts the plate of the car
// (CVehicle+0x588) on the plate material of its model (CBaseModelInfo* at modelInfos[id], +0x24) through
// 0x6A2F00. The background is plateBacks[2] in town 1, [1] in towns 3 and 4, else [0] (0x6FDE50).
inline constexpr std::uint32_t modelInfos = 0xA9B0C8, modelPlateMaterial = 0x24, plateBacks = 0xC3EF60, plateTown = 0xC81314;
// Offset of the 24-byte frame name plugin, stored by NodeNamePluginAttach 0x72FAB0; clones copy the name (0x72F9F0).
inline constexpr std::uint32_t frameNameOffset = 0xC87C5C;
// Car paint pipeline (disassembly, same addresses in both images). CCarFXRenderer::CustomCarPipeClumpSetup
// (clump) gives every atomic the reflective car pipeline through 0x5DA610, which prepares each
// material with 0x5DA560 and 0x5DA230. The game does this for its own cars; repeating it is harmless.
inline constexpr std::uint32_t carShineSetup = 0x5D5B40;
inline constexpr std::array<std::uint32_t, 4> carShineCode{carShineSetup, 0x5DA610, 0x5DA560, 0x5DA230};
// Weapon prototype (plugin-sdk, confirmed by static analysis of the approved EU image,
// byte-identical code at identical addresses in both images, see
// docs/weapon-runtime.md):
// - CPools::ms_pPedPool 0xB74490 and CPools::GetPed 0x54FF90 (reads that pool, entry size 0x7C4).
// - CPed::m_pWeaponObject 0x4F4 (RpClump from CWeaponModelInfo::CreateInstance in
//   CPed::AddWeaponModel 0x5E5ED0, which also stores CPed::m_nWeaponModelId 0x740).
// - CVisibilityPlugins::RenderWeaponPedsForPC 0x732F30 copies the hand bone matrix into
//   the weapon clump frame, then calls RpClumpRender (returns 0x73308C and 0x73311E).
inline constexpr std::uint32_t pedPoolPointer = 0xB74490;
inline constexpr std::uint32_t getPed = 0x54FF90;
inline constexpr std::uint32_t pedWeaponObject = 0x4F4, pedWeaponModel = 0x740;
inline constexpr std::uint32_t renderWeaponPeds = 0x732F30;
inline constexpr std::uint32_t weaponDrawCall = 0x733087, weaponLeftDrawCall = 0x733119; // CALL RpClumpRender (5 bytes)

inline constexpr HostProfile us10{"gta_sa 1.0 US", gta_profile::gta_hash,
    0x7ECEF0, 0x7ECE20, 0x7ED2D0, 0x804C30, 0x7F3A90, 0x7F3A70, 0x7F36A0,
    0x74B420, 0x74A310, 0x749F70, 0x7F0990, 0x7F0F70, 0x7F0910, 0x749B20};
inline constexpr HostProfile eu10{"gta_sa 1.0 EU",
    "403EB9EC0BE348615697363033C1166BBA8220A720D71A87576A6B2737A9B765",
    0x7ECF30, 0x7ECE60, 0x7ED310, 0x804C70, 0x7F3AD0, 0x7F3AB0, 0x7F36E0,
    0x74B470, 0x74A360, 0x749FC0, 0x7F09D0, 0x7F0FB0, 0x7F0950, 0x749B70};
inline constexpr std::array<const HostProfile*, 2> hostProfiles{&us10, &eu10};

constexpr std::array<std::uint32_t, 14> functions(const HostProfile& p) noexcept {
    return {p.streamOpen, p.streamClose, p.streamFind, p.readDictionary, p.currentDictionary,
        p.setDictionary, p.destroyDictionary, p.readClump, p.destroyClump, p.cloneClump,
        p.frameLtm, p.frameTransform, p.frameUpdate, p.clumpRender};
}
// Static consistency of the derived relocation (guards transcription errors).
constexpr bool euRelocationConsistent() noexcept {
    const auto us = functions(us10), eu = functions(eu10);
    for (std::size_t i = 0; i < us.size(); ++i) {
        const bool clumpBlock = us[i] >= 0x749000 && us[i] < 0x74C000;
        if (eu[i] != us[i] + (clumpBlock ? 0x50u : 0x40u)) return false;
    }
    return true;
}
static_assert(euRelocationConsistent());
}
