#include "blockesp.hpp"
#include "config/ConfigManager.hpp"

#include "core/RenderState.hpp"
#include "core/memory/Hooks.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/sdk/Offsets.hpp>
#include <bedrocktools/sdk/Types.hpp>
#include <bedrocktools/sdk/render/Block.hpp>
#include <pl/ModMenu.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
using BlockPos = bedrocktools::sdk::BlockPos;
using Vec3 = bedrocktools::sdk::Vec3;
using TessellatorBeginFn = void (*)(void*, void*, int, int, int);
using TessellatorColorFn = void (*)(void*, float, float, float, float);
using TessellatorVertexFn = void (*)(void*, float, float, float);
using RenderMeshFn = void (*)(void*, void*, void*, char*);
using BlockSourceGetBlockFn = void* (*)(void*, const BlockPos&);

struct HashedString {
    std::uint64_t hash;
    std::string value;
    const HashedString* lastMatch;

    explicit HashedString(const char* text)
        : hash(hashString(text ? std::string_view(text) : std::string_view())),
          value(text ? text : ""), lastMatch(nullptr) {}

private:
    static std::uint64_t hashString(std::string_view text) {
        if (text.empty()) return 0;
        constexpr std::uint64_t offset = 0xCBF29CE484222325ULL;
        constexpr std::uint64_t prime = 0x100000001B3ULL;
        std::uint64_t result = offset;
        for (unsigned char ch : text) result = static_cast<std::uint64_t>(ch) ^ (prime * result);
        return result;
    }
};

struct MaterialPtr {
    void* sharedPtrData[2]{nullptr, nullptr};
    MaterialPtr() = default;
    MaterialPtr(const MaterialPtr&) = delete;
    MaterialPtr& operator=(const MaterialPtr&) = delete;
    MaterialPtr(MaterialPtr&& other) noexcept
        : sharedPtrData{other.sharedPtrData[0], other.sharedPtrData[1]} {
        other.sharedPtrData[0] = nullptr;
        other.sharedPtrData[1] = nullptr;
    }
    MaterialPtr& operator=(MaterialPtr&& other) noexcept {
        if (this != &other) {
            sharedPtrData[0] = other.sharedPtrData[0];
            sharedPtrData[1] = other.sharedPtrData[1];
            other.sharedPtrData[0] = nullptr;
            other.sharedPtrData[1] = nullptr;
        }
        return *this;
    }
    explicit operator bool() const { return sharedPtrData[0] != nullptr; }
};

struct BlockMarker {
    BlockPos pos;
    std::uint32_t color;
};

constexpr int kHorizontalRadius = 12;
constexpr int kVerticalRadius = 6;
constexpr int kScanEveryTicks = 5;
constexpr std::size_t kMaxMarkers = 192;

BlockEspModule* g_blockEsp = nullptr;
TessellatorBeginFn g_tessBegin = nullptr;
TessellatorColorFn g_tessColor = nullptr;
TessellatorVertexFn g_tessVertex = nullptr;
RenderMeshFn g_renderMesh = nullptr;
BlockSourceGetBlockFn g_getBlock = nullptr;
void* g_renderLevelOriginal = nullptr;
std::uintptr_t g_renderMaterialGroup = 0;
MaterialPtr g_selectionMaterial;
std::mutex g_markersMutex;
std::vector<BlockMarker> g_markers;
int g_tickCounter = 0;
std::uintptr_t g_lastDimension = 0;

std::uintptr_t resolveAdrp(std::uint32_t* instructions, std::size_t count, std::uint32_t targetReg) {
    if (!instructions) return 0;
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint32_t instruction = instructions[i];
        if ((instruction & 0x1F) != targetReg) continue;
        if ((instruction & 0x9F000000) == 0x90000000) {
            const auto page = (reinterpret_cast<std::uintptr_t>(&instructions[i]) & ~0xFFFULL)
                + (static_cast<std::int64_t>(
                    static_cast<std::uint64_t>(((instruction >> 3) & 0x1FFFFC) |
                                               ((instruction >> 29) & 3)) << 43) >> 31);
            for (std::size_t j = i + 1; j < count; ++j) {
                const std::uint32_t add = instructions[j];
                if ((add & 0xFF000000) == 0x91000000 &&
                    ((add >> 5) & 0x1F) == targetReg && (add & 0x1F) == targetReg) {
                    std::uint32_t immediate = (add >> 10) & 0xFFF;
                    if (add & 0x400000) immediate <<= 12;
                    return page + immediate;
                }
                if ((add & 0x1F) == targetReg) break;
            }
        }
        if ((instruction & 0x9F000000) == 0x10000000) {
            const auto immediate = static_cast<std::int64_t>(
                static_cast<std::uint64_t>(((instruction >> 3) & 0x1FFFFC) |
                                           (instruction >> 29)) << 43) >> 43;
            return reinterpret_cast<std::uintptr_t>(&instructions[i]) + immediate;
        }
    }
    return 0;
}

MaterialPtr getMaterial(const char* name) {
    if (!g_renderMaterialGroup) return {};
    auto** vtable = *reinterpret_cast<void***>(g_renderMaterialGroup);
    constexpr std::size_t getMaterialSlot =
        bedrocktools::sdk::offsets::VTable::RenderMaterialGroup_getMaterial;
    if (!vtable || !vtable[getMaterialSlot]) return {};
    using GetMaterialFn = MaterialPtr (*)(void*, const HashedString*);
    HashedString key(name);
    return reinterpret_cast<GetMaterialFn>(vtable[getMaterialSlot])(
        reinterpret_cast<void*>(g_renderMaterialGroup), &key);
}

void ensureMaterial() {
    if (!g_selectionMaterial && g_renderMaterialGroup)
        g_selectionMaterial = getMaterial("selection_box");
}

bool endsWith(std::string_view value, std::string_view suffix) {
    return value.size() >= suffix.size() &&
           value.substr(value.size() - suffix.size()) == suffix;
}

std::uint32_t classifyBlock(std::string_view fullName, const BlockEspModule& module) {
    const auto separator = fullName.find(':');
    const std::string_view name = separator == std::string_view::npos
        ? fullName : fullName.substr(separator + 1);

    if (module.showOres &&
        (endsWith(name, "_ore") || name == "ancient_debris")) {
        return 0xFF38C8FF; // bright cyan: ores
    }

    if (module.showContainers &&
        (endsWith(name, "chest") || name == "barrel" || endsWith(name, "shulker_box"))) {
        return 0xFFFFB347; // orange: storage
    }

    if (module.showBedsAndUtility &&
        (endsWith(name, "_bed") || name == "bed" || name == "spawner" ||
         name == "trial_spawner" || name == "vault" || name == "beacon" ||
         name == "end_portal_frame" || name == "respawn_anchor")) {
        return 0xFFFF55D6; // magenta: objectives / utility
    }

    return 0;
}

void clearMarkers() {
    std::lock_guard lock(g_markersMutex);
    g_markers.clear();
}

const std::vector<BlockPos>& scanOffsets() {
    static const std::vector<BlockPos> offsets = [] {
        std::vector<BlockPos> values;
        values.reserve((kHorizontalRadius * 2 + 1) * (kHorizontalRadius * 2 + 1) *
                       (kVerticalRadius * 2 + 1));
        for (int x = -kHorizontalRadius; x <= kHorizontalRadius; ++x)
            for (int y = -kVerticalRadius; y <= kVerticalRadius; ++y)
                for (int z = -kHorizontalRadius; z <= kHorizontalRadius; ++z)
                    values.push_back({x, y, z});
        std::sort(values.begin(), values.end(), [](const BlockPos& left, const BlockPos& right) {
            const int leftDistance = left.x * left.x + left.y * left.y + left.z * left.z;
            const int rightDistance = right.x * right.x + right.y * right.y + right.z * right.z;
            return leftDistance < rightDistance;
        });
        return values;
    }();
    return offsets;
}

void scanNearbyBlocks(void* player) {
    if (!g_blockEsp || !g_blockEsp->enabled || !player || !g_getBlock ||
        (!g_blockEsp->showOres && !g_blockEsp->showContainers && !g_blockEsp->showBedsAndUtility)) {
        clearMarkers();
        return;
    }

    const auto playerAddress = reinterpret_cast<std::uintptr_t>(player);
    const auto stateVector = *reinterpret_cast<std::uintptr_t*>(
        playerAddress + bedrocktools::sdk::offsets::Actor::mStateVectorComponent);
    const auto dimension = *reinterpret_cast<std::uintptr_t*>(
        playerAddress + bedrocktools::sdk::offsets::Actor::mDimension);

    if (stateVector < 0x1000 || dimension < 0x1000) {
        clearMarkers();
        return;
    }

    const auto blockSource = *reinterpret_cast<std::uintptr_t*>(
        dimension + bedrocktools::sdk::offsets::Dimension::mBlockSource);
    if (blockSource < 0x1000) {
        clearMarkers();
        return;
    }

    const Vec3 position = *reinterpret_cast<const Vec3*>(stateVector);
    if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z)) {
        clearMarkers();
        return;
    }

    if (g_lastDimension != dimension) {
        clearMarkers();
        g_lastDimension = dimension;
    }

    const BlockPos center{
        static_cast<int>(std::floor(position.x)),
        static_cast<int>(std::floor(position.y)),
        static_cast<int>(std::floor(position.z))
    };

    std::vector<BlockMarker> found;
    found.reserve(kMaxMarkers);
    void* source = reinterpret_cast<void*>(blockSource);

    for (const BlockPos& offset : scanOffsets()) {
        const BlockPos blockPos{
            center.x + offset.x,
            center.y + offset.y,
            center.z + offset.z
        };
        void* block = g_getBlock(source, blockPos);
        if (!block || reinterpret_cast<std::uintptr_t>(block) < 0x1000) continue;

        const auto* fullName = reinterpret_cast<bedrocktools::sdk::Block*>(block)->fullName();
        if (!fullName || fullName->empty() || fullName->size() > 128) continue;

        const std::uint32_t color = classifyBlock(*fullName, *g_blockEsp);
        if (color != 0) found.push_back({blockPos, color});
        if (found.size() >= kMaxMarkers) break;
    }

    std::lock_guard lock(g_markersMutex);
    g_markers.swap(found);
}

void blockEspTick(void* player) {
    if (!g_blockEsp || !g_blockEsp->enabled) {
        clearMarkers();
        return;
    }
    if (++g_tickCounter < kScanEveryTicks) return;
    g_tickCounter = 0;
    scanNearbyBlocks(player);
}

void drawBlockBox(void* tessellator, const BlockMarker& marker,
                  float cameraX, float cameraY, float cameraZ) {
    const float x0 = static_cast<float>(marker.pos.x) - cameraX;
    const float y0 = static_cast<float>(marker.pos.y) - cameraY;
    const float z0 = static_cast<float>(marker.pos.z) - cameraZ;
    const float x1 = x0 + 1.0f;
    const float y1 = y0 + 1.0f;
    const float z1 = z0 + 1.0f;

    const std::array<Vec3, 8> corners{{
        {x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1},
        {x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1}
    }};
    constexpr std::array<std::array<int, 2>, 12> edges{{
        {{0,1}}, {{1,2}}, {{2,3}}, {{3,0}},
        {{4,5}}, {{5,6}}, {{6,7}}, {{7,4}},
        {{0,4}}, {{1,5}}, {{2,6}}, {{3,7}}
    }};

    const std::uint32_t color = marker.color;
    g_tessColor(tessellator,
        static_cast<float>((color >> 16) & 0xFF) / 255.0f,
        static_cast<float>((color >> 8) & 0xFF) / 255.0f,
        static_cast<float>(color & 0xFF) / 255.0f,
        static_cast<float>((color >> 24) & 0xFF) / 255.0f);

    for (const auto& edge : edges) {
        const Vec3& from = corners[static_cast<std::size_t>(edge[0])];
        const Vec3& to = corners[static_cast<std::size_t>(edge[1])];
        g_tessVertex(tessellator, from.x, from.y, from.z);
        g_tessVertex(tessellator, to.x, to.y, to.z);
    }
}

void blockEspRenderHook(void* renderer, void* screenContext, void* third) {
    using RenderLevelFn = void (*)(void*, void*, void*);
    auto original = reinterpret_cast<RenderLevelFn>(g_renderLevelOriginal);
    if (original) original(renderer, screenContext, third);

    if (!g_blockEsp || !g_blockEsp->enabled ||
        !g_tessBegin || !g_tessColor || !g_tessVertex || !g_renderMesh ||
        !screenContext || reinterpret_cast<std::uintptr_t>(screenContext) < 0x1000) {
        return;
    }

    const auto tessellatorAddress = *reinterpret_cast<std::uintptr_t*>(
        reinterpret_cast<std::uintptr_t>(screenContext) +
        bedrocktools::sdk::offsets::ScreenContext::mTessellator);
    if (tessellatorAddress < 0x1000) return;

    const auto rendererAddress = reinterpret_cast<std::uintptr_t>(renderer);
    if (rendererAddress < 0x1000) return;
    const auto playerRenderer = *reinterpret_cast<std::uintptr_t*>(
        rendererAddress + bedrocktools::sdk::offsets::LevelRenderer::mLevelRendererPlayer);
    if (playerRenderer < 0x1000) return;

    const auto camera = *reinterpret_cast<const Vec3*>(
        playerRenderer + bedrocktools::sdk::offsets::LevelRendererPlayer::mCamPos);
    if (!std::isfinite(camera.x) || !std::isfinite(camera.y) || !std::isfinite(camera.z)) return;

    std::vector<BlockMarker> markers;
    {
        std::lock_guard lock(g_markersMutex);
        markers = g_markers;
    }
    if (markers.empty()) return;

    ensureMaterial();
    void* material = g_selectionMaterial
        ? static_cast<void*>(&g_selectionMaterial)
        : reinterpret_cast<void*>(playerRenderer +
            bedrocktools::sdk::offsets::LevelRendererPlayer::mSelectionOverlayMaterial);
    if (!material) return;

    bedrocktools::core::ScopedShaderColor shaderColor(screenContext);
    if (!shaderColor) return;

    void* tessellator = reinterpret_cast<void*>(tessellatorAddress);
    g_tessBegin(tessellator, nullptr, 4, static_cast<int>(markers.size() * 24), 0);
    for (const auto& marker : markers)
        drawBlockBox(tessellator, marker, camera.x, camera.y, camera.z);

    char pad[0x58]{};
    g_renderMesh(screenContext, tessellator, material, pad);
}
} // namespace

BlockEspModule::BlockEspModule()
    : Module("Block ESP", "Highlights nearby ores, storage blocks, beds and utility blocks through terrain.") {
    g_blockEsp = this;
}

BlockEspModule::~BlockEspModule() {
    if (m_tickSubscription) {
        bedrocktools::events::bus().unsubscribe(m_tickSubscription);
        m_tickSubscription = 0;
    }
    if (m_hookHandle) {
        bedrocktools::hooks::remove(reinterpret_cast<bedrocktools::hooks::Handle>(m_hookHandle));
        m_hookHandle = nullptr;
    }
    if (g_blockEsp == this) g_blockEsp = nullptr;
}

void BlockEspModule::onInit() {
    const auto renderLevel = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::RenderLevel);
    if (renderLevel) m_patchTarget = reinterpret_cast<void*>(renderLevel);

    const auto begin = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::TessellatorBegin);
    if (begin) g_tessBegin = reinterpret_cast<TessellatorBeginFn>(begin);

    const auto color = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::TessellatorColor);
    if (color) g_tessColor = reinterpret_cast<TessellatorColorFn>(color);

    const auto vertex = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::TessellatorVertex);
    if (vertex) g_tessVertex = reinterpret_cast<TessellatorVertexFn>(vertex);

    const auto renderMesh = bedrocktools::memory::resolve(
        bedrocktools::memory::SignatureId::MeshHelpersRenderMeshImmediately2);
    if (renderMesh) g_renderMesh = reinterpret_cast<RenderMeshFn>(renderMesh);

    const auto materialGroup = bedrocktools::memory::resolve(
        bedrocktools::memory::SignatureId::RenderMaterialGroupCommon);
    if (materialGroup) {
        const auto groupAddress = resolveAdrp(reinterpret_cast<std::uint32_t*>(materialGroup), 2, 0);
        if (groupAddress) {
            g_renderMaterialGroup = groupAddress +
                bedrocktools::sdk::offsets::MaterialGroup::mRenderMaterialGroupOffset;
        }
    }

    const auto getBlock = bedrocktools::memory::resolve(
        bedrocktools::memory::SignatureId::BlockSourceGetBlock);
    if (getBlock) g_getBlock = reinterpret_cast<BlockSourceGetBlockFn>(getBlock);

    m_tickSubscription = bedrocktools::events::bus().subscribe<bedrocktools::events::LocalPlayerTickEvent>(
        [](auto& event) { blockEspTick(event.player); });
}

void BlockEspModule::applyPatch() {
    if (m_hookHandle || !m_patchTarget) return;
    m_hookHandle = bedrocktools::hooks::install(
        m_patchTarget, reinterpret_cast<void*>(blockEspRenderHook), &g_renderLevelOriginal);
}

void BlockEspModule::onEnable() {
    applyPatch();
}

void BlockEspModule::onDisable() {
    clearMarkers();
}

void BlockEspModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    showOres = j.value("showOres", showOres);
    showContainers = j.value("showContainers", showContainers);
    showBedsAndUtility = j.value("showBedsAndUtility", showBedsAndUtility);
}

void BlockEspModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    j["showOres"] = showOres;
    j["showContainers"] = showContainers;
    j["showBedsAndUtility"] = showBedsAndUtility;
}

bool BlockEspModule::onMenuConfigChanged(std::string_view key, std::string_view value) {
    const bool enabled = value == "true" || value == "1";
    if (key == "showOres") showOres = enabled;
    else if (key == "showContainers") showContainers = enabled;
    else if (key == "showBedsAndUtility") showBedsAndUtility = enabled;
    else return false;

    clearMarkers();
    bedrocktools::config::ConfigManager::get().save();
    return true;
}

void BlockEspModule::onMenuRegistered() {
    using namespace pl::modmenu;
    ConfigSchemaBuilder schema;
    schema.defaultCategory("esp").category("esp", "ESP", "Block highlight categories");

    auto addToggle = [&](const char* id, const char* title, const char* description, bool value) {
        ConfigNodeV2 node;
        node.id = id;
        node.key = id;
        node.title = title;
        node.description = description;
        node.category = "esp";
        node.type = ConfigControlTypeV2::Toggle;
        node.defaultValue = value ? "true" : "false";
        schema.node(std::move(node));
    };

    addToggle("showOres", "Ores", "Highlight overworld and Nether ores, including ancient debris.", showOres);
    addToggle("showContainers", "Storage", "Highlight chests, barrels and shulker boxes.", showContainers);
    addToggle("showBedsAndUtility", "Beds and Utility", "Highlight beds, spawners, vaults, beacons and portal frames.", showBedsAndUtility);
    setConfigSchemaJson(moduleId, schema.toJson());
}
