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
std::array<unsigned char, 8> gatewayPatch(std::uintptr_t target) noexcept;

class DrawRouter {
public:
    DrawRouter(LocalResolver& resolver, ResidentBackend& backend, VisualSystem& visuals, DWORD thread)
        : resolver_(resolver), backend_(backend), visuals_(visuals), thread_(thread) {}
    // No draw is substituted until a runtime driver supplies a verified pass predicate.
    void enable(Eligible eligible) noexcept { eligible_ = eligible; }
    void disable() noexcept { eligible_ = nullptr; }
    bool drawing() const noexcept { return inDraw_; }
    void* draw(void* stock, std::uintptr_t caller, Render original) noexcept;
private:
    LocalResolver& resolver_;
    ResidentBackend& backend_;
    VisualSystem& visuals_;
    DWORD thread_;
    Eligible eligible_{};
    bool inDraw_{};
};
}


