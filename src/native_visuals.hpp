#pragma once
#include "native_assets.h"
#include "offline_visuals.hpp"

namespace unity::prototype {
using namespace unitycore::p3b;

// Minimal ABI projection of the SDK RwMatrix, not an engine-owned object.
struct alignas(16) Matrix {
    float right[3]; std::uint32_t flags;
    float up[3]; std::uint32_t pad1;
    float at[3]; std::uint32_t pad2;
    float pos[3]; std::uint32_t pad3;
};
static_assert(sizeof(Matrix) == 64);
using Render = void* (__cdecl*)(void*);
struct NativeOps {
    RenderWareApi streams;
    void* (__cdecl* cloneClump)(void*);
    void* (*frame)(void*) noexcept;
    Matrix* (__cdecl* ltm)(void*);
    void* (__cdecl* transform)(void*, const Matrix*, int);
    void* (__cdecl* update)(void*);
};

class ResidentBackend final : public IAssetBackend {
public:
    using Prepare = decltype(&prepare_native_asset);
    ResidentBackend(NativeOps ops, DWORD thread, std::filesystem::path root,
        Prepare prepare = prepare_native_asset)
        : ops_(ops), thread_(thread), root_(std::move(root)), prepare_(prepare) {}
    bool beginLoad(const VehicleAsset&, LoadTicket) noexcept override;
    std::optional<LoadTicket> poll() noexcept override;
    std::optional<std::optional<TemplateId>> takeResult(LoadTicket) noexcept override;
    void cancel(LoadTicket) noexcept override;
    void cancelAll() noexcept override;
    std::optional<CloneId> clone(TemplateId) noexcept override;
    void destroyClone(CloneId) noexcept override;
    void releaseTemplate(TemplateId) noexcept override;
    void* clump(CloneId) const noexcept;
    bool healthy() const noexcept { return healthy_; }
    bool empty() const noexcept;
    const NativeOps& ops() const noexcept { return ops_; }
private:
    struct Template { TemplateId id{}; ResidentNativeAsset resource; };
    struct Clone { CloneId id{}; TemplateId owner{}; void* ptr{}; };
    struct Result { LoadTicket ticket{}; std::optional<TemplateId> id; bool notified{}; };
    bool owner() const noexcept { return thread_ && thread_ == GetCurrentThreadId(); }
    NativeOps ops_;
    DWORD thread_;
    std::filesystem::path root_;
    Prepare prepare_;
    std::array<Template, maxTemplates> templates_{};
    std::array<Clone, maxInstances> clones_{};
    std::array<Result, maxPending> results_{};
    std::uint64_t next_{1};
    bool healthy_{true};
};

struct EntityOps {
    void* (*lookup)(std::uint32_t) noexcept;
    int (*model)(void*) noexcept;
    void* (*stock)(void*) noexcept;
    void (*registerRef)(void*, void**) noexcept;
    int (*hasRef)(void*, void**) noexcept;
    void (*unregisterRef)(void*, void**) noexcept;
};

// Stable reference storage must remain allocated until the engine clears or
// unregisters every reference. One local fixture assignment per explicit spawn.
class LocalResolver final : public IEntityResolver {
public:
    explicit LocalResolver(EntityOps ops, DWORD thread) : ops_(ops), thread_(thread) {}
    LocalResolver(const LocalResolver&) = delete;
    LocalResolver& operator=(const LocalResolver&) = delete;
    bool bind(const VehicleKey&, std::uint32_t handle) noexcept;
    std::optional<LocalEntity> resolve(const VehicleKey&) noexcept override;
    std::optional<VehicleKey> match(void* stock) noexcept;
    void* entity(const VehicleKey&) noexcept;
    bool clear() noexcept;
private:
    struct Binding {
        VehicleKey key{};
        std::uint32_t handle{};
        std::uint64_t lifetime{};
        void* reference{};
        void* original{};
    };
    bool valid(Binding&) noexcept;
    EntityOps ops_;
    DWORD thread_;
    std::array<Binding, 3> bindings_{};
    std::uint64_t nextLife_{1};
};

using Eligible = bool (__cdecl*)(void* entity, void* stock) noexcept;
inline constexpr std::uintptr_t drawCaller = 0x5343A1;
inline constexpr std::uintptr_t drawEntry = 0x749B20;
inline constexpr std::array<unsigned char, 8> originalEntry{0x8B,0x44,0x24,0x04,0x53,0x55,0x56,0x8B};
// The rel32 displacement is relative to the entry the patch is written at, so the
// caller must pass the live profile entry (1.0 EU differs from 1.0 US by +0x50).
std::array<unsigned char, 8> gatewayPatch(std::uintptr_t target, std::uintptr_t entry) noexcept;
// Absolute JMP target encoded by a gateway patch written at entry; 0 if not a gateway patch.
std::uintptr_t gatewayTarget(const std::array<unsigned char, 8>& patch, std::uintptr_t entry) noexcept;

// --- Per-draw presentation of a private vehicle clone (pure data and math) ---
// Applied immediately before the clone draw and undone immediately after it, on
// the render owner thread, the same set/reset pattern as the stock
// CVehicleModelInfo::SetEditableMaterials / ResetEditableMaterials.
struct PresentationState {
    struct Frame { Matrix saved; void* frame; std::array<std::uint8_t, 16 - sizeof(void*)> pad; };
    struct Colour { void* material; std::uint8_t saved[4]; };
    std::array<Frame, 6> frames{};
    unsigned frameCount{};
    std::array<Colour, 48> colours{};
    unsigned colourCount{};
    unsigned wheels{};      // clone wheel frames mirrored to their stock wheel
    unsigned wheelFrames{}; // clone wheel frames found
    unsigned expectedWheels{};     // baseline wheel frame count of this clone (captured at enable)
    bool discoveryIncomplete{};    // any clone atomic or frame could not be fully read or walked
};
// A moving clone is presentable only when wheel discovery was complete (every
// atomic and frame read, atomic list fully walked), found exactly the baseline
// number of wheel frames captured for this clone, and mirrored every one of
// them. Completeness is never inferred from the frames that happened to be found.
// A stationary clone may keep static wheels.
struct WheelDiscovery { unsigned expected, found, mirrored; bool incomplete; };
bool presentationComplete(bool stationary, const WheelDiscovery& wheels) noexcept;
// Walks the atomic list of a clone clump (RpClump list head 0x08, RpAtomic
// inClumpLink 0x40, RwObject parent 0x04, RwFrame::modelling 0x10) through an
// injected reader and classifies each atomic's frame as a wheel child frame.
// walked: the list returned to its head within the bound and every atomic and
// link was readable. framesReadable: every atomic frame, and the parent dummy of
// every wheel frame, was read. visit (optional) is called for each atomic;
// returning false aborts the scan.
using ReadMemory = bool (*)(const void* address, void* out, std::size_t size) noexcept;
using AtomicVisit = bool (__cdecl*)(void* context, std::uintptr_t atomic, float lateral, void* dummy) noexcept;
struct WheelScan { unsigned found{}; bool walked{}, framesReadable{}, aborted{}; };
inline constexpr unsigned maxCloneAtomics = 64;
WheelScan scanClone(const void* clump, float scale, ReadMemory read, AtomicVisit visit = nullptr,
    void* context = nullptr) noexcept;
// false: do not draw the clone this time (the stock clump is drawn instead).
using Present = bool (__cdecl*)(void* entity, void* clone, PresentationState& state) noexcept;
using Restore = bool (__cdecl*)(const PresentationState& state) noexcept;

// Neutral paint written by remap_vehicle_colours for the primary / secondary
// placeholders; these mark the paintable materials of a prepared clone.
inline constexpr std::array<std::uint8_t, 3> primaryPaint{170, 172, 178};
inline constexpr std::array<std::uint8_t, 3> secondaryPaint{70, 72, 78};
// 1 primary, 2 secondary, 0 not paintable.
int paintSlot(const std::uint8_t* rgb) noexcept;

// plugin-sdk eCarNodes wheel nodes (CAutomobile::m_aCarNodes at 0x648).
inline constexpr int carWheelRF = 2, carWheelRB = 4, carWheelLF = 5, carWheelLB = 7;
inline constexpr unsigned faultRoot = 1, faultDictionary = 2, faultPresentation = 4;
// Signed lateral scale r of a wheel child frame written by vehicle_visual_subset
// (right=(r,0,0), up=(0,r,0), at=(0,0,s), pos=0, |r|=s), or 0 if not one.
float wheelChildScale(const Matrix& child, float scale) noexcept;
// Stock wheel node for a clone wheel dummy from its rest position (x<0 left, y>=0 front).
int wheelNode(const Matrix& dummyRest) noexcept;
// Clone dummy matrix D such that child*D equals the stock wheel dummy matrix
// (spin, steering, stock scale and side), keeping the clone's own wheel
// position plus the stock suspension travel. RenderWare row-vector convention:
// atomic LTM = child.modelling * dummy.modelling * parent LTM. Rejects
// non-finite or degenerate input.
bool mirroredWheel(const Matrix& stock, const Matrix& dummyRest, float lateral, float scale,
    float suspension, Matrix& out) noexcept;

class DrawRouter {
public:
    DrawRouter(LocalResolver& resolver, ResidentBackend& backend, VisualSystem& visuals, DWORD thread)
        : resolver_(resolver), backend_(backend), visuals_(visuals), thread_(thread) {}
    // No draw is substituted until a runtime driver supplies a verified pass predicate.
    void enable(Eligible eligible, Present present = nullptr, Restore restore = nullptr) noexcept {
        present_ = present; restore_ = restore; eligible_ = eligible;
    }
    void disable() noexcept { eligible_ = nullptr; }
    // Sticky for the router lifetime: once an undo fails no clone is drawn again and
    // the runtime driver must stop the session (bits: faultRoot, faultDictionary, faultPresentation).
    unsigned faults() const noexcept { return faults_; }
    bool drawing() const noexcept { return inDraw_; }
    void* draw(void* stock, std::uintptr_t caller, Render original) noexcept;
private:
    LocalResolver& resolver_;
    ResidentBackend& backend_;
    VisualSystem& visuals_;
    DWORD thread_;
    Eligible eligible_{};
    Present present_{};
    Restore restore_{};
    unsigned faults_{};
    bool inDraw_{};
};
}


