#include "pch.h"
#include "utils/datamgr.h"
#include "utils/meevents.h"
#include "carcols.h"
#include "core/colors.h"
#include <CGeneral.h>
#include <CVehicleModelInfo.h>
#include <rwcore.h>
#include <rpworld.h>
#include <RenderWare.h>
#include <algorithm>
#include <array>

namespace
{
const CRGBA kFallbackColor{255, 255, 255, 255};

int GetPaintSlot(const RwRGBA &type) noexcept
{
    if (type.red == VEHCOL_PRIMARY.r && type.green == VEHCOL_PRIMARY.g)
    {
        return 0; // Blue channel can carry extra per-model flags on modded DFFs
    }
    if (type.red == VEHCOL_SECONDARY.r && type.green == VEHCOL_SECONDARY.g && type.blue == VEHCOL_SECONDARY.b)
    {
        return 1;
    }
    if (type.red == VEHCOL_TERTIARY.r && type.green == VEHCOL_TERTIARY.g && type.blue == VEHCOL_TERTIARY.b)
    {
        return 2;
    }
    if (type.red == VEHCOL_QUATARNARY.r && type.green == VEHCOL_QUATARNARY.g && type.blue == VEHCOL_QUATARNARY.b)
    {
        return 3;
    }
    return -1;
}

CRGBA GetVanillaColor(uint8_t idx) noexcept
{
    // Vanilla ms_vehicleColourTable at 0xB4E480 has 128 entries; limit adjusters relocate 0x4C8390 when extending it.
    const CRGBA *colorTable = *reinterpret_cast<CRGBA *const *>(0x4C8390);
    if (!colorTable || (colorTable == reinterpret_cast<const CRGBA *>(0xB4E480) && idx >= 128))
    {
        return kFallbackColor;
    }
    const CRGBA &c = colorTable[idx];
    return CRGBA(c.r, c.g, c.b, 255);
}

std::array<uint8_t, 4> GetVehicleVanillaSlots(const CVehicle *pVeh) noexcept
{
    return {
        pVeh->m_nPrimaryColor,
        pVeh->m_nSecondaryColor,
        pVeh->m_nTertiaryColor,
        pVeh->m_nQuaternaryColor
    };
}

CRGBA ResolvePaletteColor(const ModelCarcols &cfg, int idx) noexcept
{
    if (idx >= 0 && static_cast<size_t>(idx) < cfg.colors.size())
    {
        return cfg.colors[static_cast<size_t>(idx)];
    }
    if (idx >= 0 && idx <= 255)
    {
        // Legacy ImVehFt .ivfc variations can reference vanilla carcols.dat color indices directly.
        return GetVanillaColor(static_cast<uint8_t>(idx));
    }
    return kFallbackColor;
}

int ReadJsonInt(const nlohmann::json &obj, const char *key, int fallback) noexcept
{
    auto it = obj.find(key);
    return (it != obj.end() && it->is_number()) ? it->get<int>() : fallback;
}
} // namespace

void Carcols::EnsureInitialized(CVehicle *pVeh, CarcolsData &data)
{
    if (data.initialized && data.boundModel == pVeh->m_nModelIndex)
    {
        return;
    }

    if (data.boundModel != -1 && data.boundModel != pVeh->m_nModelIndex)
    {
        data.variationIdx = -1;
    }

    data.initialized = true;
    data.boundModel = pVeh->m_nModelIndex;
    data.baseSlot = GetVehicleVanillaSlots(pVeh);
    data.customMask = 0;
    data.explicitOverride = false;

    auto it = s_ModelConfigs.find(pVeh->m_nModelIndex);
    if (it == s_ModelConfigs.end() || it->second.variations.empty())
    {
        data.variationIdx = -1;
        return;
    }

    const ModelCarcols &cfg = it->second;
    if (data.variationIdx < 0 || static_cast<size_t>(data.variationIdx) >= cfg.variations.size())
    {
        data.variationIdx = static_cast<int>(CGeneral::GetRandomNumberInRange(0, static_cast<int>(cfg.variations.size())));
    }

    const CarcolsVariation &var = cfg.variations[static_cast<size_t>(data.variationIdx)];
    for (int slot = 0; slot < 4; ++slot)
    {
        data.colors[slot] = ResolvePaletteColor(cfg, var[slot]);
    }
    data.customMask = 0x0Fu;
}

CRGBA Carcols::ResolveSlotColor(CVehicle *pVeh, int slot, uint8_t curIdx, bool hasRemapTex)
{
    if (pVeh && m_bEnabled)
    {
        auto &data = m_VehData.Get(pVeh);
        EnsureInitialized(pVeh, data);

        // Once a slot's committed vanilla color changes (purchase, Pay 'n' Spray, trainer, script),
        // clear its custom mask bit permanently so repainting back to baseSlot later won't snap back
        // to the old custom color. Preview-only changes only alter ms_currentCol (curIdx).
        if (GetVehicleVanillaSlots(pVeh)[slot] != data.baseSlot[slot])
        {
            data.customMask &= static_cast<uint8_t>(~(1u << slot));
        }

        // Preserve vanilla white base tint on slot 0 when a vehicle paintjob remap is active (unless set via API),
        // and release any slot whose vanilla color index changed (mod shop preview/buy, Pay 'n' Spray, trainer).
        const bool blockedByRemap = (slot == 0 && hasRemapTex && !data.explicitOverride);
        if (!blockedByRemap && (data.customMask & (1u << slot)) && curIdx == data.baseSlot[slot])
        {
            return data.colors[slot];
        }
    }
    return GetVanillaColor(curIdx);
}

void Carcols::OnRespray(CVehicle *pVeh)
{
    if (!pVeh || !m_bEnabled)
    {
        return;
    }

    auto &data = m_VehData.Get(pVeh);
    data.initialized = true;
    data.boundModel = pVeh->m_nModelIndex;
    data.variationIdx = -1;
    data.explicitOverride = false;
    data.customMask = 0;
    data.baseSlot = GetVehicleVanillaSlots(pVeh);
}

void Carcols::ReloadConfig()
{
    const bool previous = m_bActive;
    CBaseFeature::ReloadConfig();
    m_bEnabled = m_bActive;
    if (previous == m_bActive || !CPools::ms_pVehiclePool)
    {
        return;
    }
    for (auto *vehicle : CPools::ms_pVehiclePool)
    {
        if (vehicle)
        {
            OnToggle(vehicle, m_bActive);
        }
    }
}

void Carcols::OnToggle(CVehicle *pVeh, bool enabled)
{
    if (!pVeh)
    {
        return;
    }
    if (enabled)
    {
        RefreshVehicle(pVeh);
    }
    else
    {
        m_VehData.Get(pVeh) = CarcolsData(pVeh);
    }
}

void Carcols::ClearConfigs()
{
    s_ModelConfigs.clear();
}

void Carcols::Init()
{
    ReloadConfig();
    MEEvents::vehResprayEvent.after += OnRespray;
    DataMgr::RegisterListener("carcols", [](int model, const nlohmann::json &data) {
        Carcols::Parse(data, model);
    });
}

bool Carcols::GetColor(CVehicle *pVeh, RpMaterial *pMat, CRGBA &col)
{
    if (!pMat)
    {
        return false;
    }

    const RwRGBA *matColor = RpMaterialGetColor(pMat);
    if (!matColor)
    {
        return false;
    }

    const int slot = GetPaintSlot(*matColor);
    if (slot < 0)
    {
        return false;
    }

    col = ResolveSlotColor(pVeh, slot, CVehicleModelInfo::ms_currentCol[slot], CVehicleModelInfo::ms_pRemapTexture != nullptr);
    return true;
}

CRGBA Carcols::GetSlotColor(CVehicle *pVeh, int slot)
{
    if (!pVeh || slot < 0 || slot >= 4)
    {
        return kFallbackColor;
    }
    return ResolveSlotColor(pVeh, slot, GetVehicleVanillaSlots(pVeh)[slot], pVeh->m_pRemapTexture != nullptr);
}

bool Carcols::SetVehicleColors(CVehicle *pVeh, const std::array<CRGBA, 4> &cols)
{
    if (!pVeh || !m_bEnabled)
    {
        return false;
    }

    auto &data = m_VehData.Get(pVeh);
    data.variationIdx = -1;
    data.explicitOverride = true;
    data.initialized = true;
    data.boundModel = pVeh->m_nModelIndex;
    data.baseSlot = GetVehicleVanillaSlots(pVeh);
    data.colors = cols;
    for (CRGBA &c : data.colors)
    {
        c.a = 255;
    }
    data.customMask = 0x0Fu;
    return true;
}

int Carcols::GetVariationCount(int modelIndex)
{
    if (!m_bEnabled)
    {
        return 0;
    }
    auto it = s_ModelConfigs.find(modelIndex);
    return (it != s_ModelConfigs.end()) ? static_cast<int>(it->second.variations.size()) : 0;
}

int Carcols::GetVariation(CVehicle *pVeh)
{
    if (!pVeh || !m_bEnabled)
    {
        return -1;
    }
    auto &data = m_VehData.Get(pVeh);
    EnsureInitialized(pVeh, data);
    return data.variationIdx;
}

bool Carcols::SetVariation(CVehicle *pVeh, int variationIndex)
{
    if (!pVeh || !m_bEnabled || variationIndex < 0)
    {
        return false;
    }

    auto it = s_ModelConfigs.find(pVeh->m_nModelIndex);
    if (it == s_ModelConfigs.end() || static_cast<size_t>(variationIndex) >= it->second.variations.size())
    {
        return false;
    }

    const ModelCarcols &cfg = it->second;
    const CarcolsVariation &var = cfg.variations[static_cast<size_t>(variationIndex)];

    auto &data = m_VehData.Get(pVeh);
    data.variationIdx = variationIndex;
    data.explicitOverride = false;
    data.initialized = true;
    data.boundModel = pVeh->m_nModelIndex;
    data.baseSlot = GetVehicleVanillaSlots(pVeh);
    for (int slot = 0; slot < 4; ++slot)
    {
        data.colors[slot] = ResolvePaletteColor(cfg, var[slot]);
    }
    data.customMask = 0x0Fu;
    return true;
}

void Carcols::RefreshVehicle(CVehicle *pVeh)
{
    if (!pVeh)
    {
        return;
    }

    auto &data = m_VehData.Get(pVeh);
    auto it = s_ModelConfigs.find(pVeh->m_nModelIndex);
    if (it == s_ModelConfigs.end() || data.variationIdx < 0 || static_cast<size_t>(data.variationIdx) >= it->second.variations.size())
    {
        data.variationIdx = -1;
    }
    data.initialized = false;
    data.explicitOverride = false;
    data.customMask = 0;
}

void Carcols::Parse(const nlohmann::json &data, int model)
{
    s_ModelConfigs.erase(model);
    if (!data.contains("carcols") || !data["carcols"].is_object())
    {
        return;
    }

    const auto &carcols = data["carcols"];
    ModelCarcols cfg;

    if (carcols.contains("colors") && carcols["colors"].is_array())
    {
        for (const auto &c : carcols["colors"])
        {
            if (!c.is_object())
            {
                continue;
            }
            const int r = std::clamp(ReadJsonInt(c, "red", 255), 0, 255);
            const int g = std::clamp(ReadJsonInt(c, "green", 255), 0, 255);
            const int b = std::clamp(ReadJsonInt(c, "blue", 255), 0, 255);
            cfg.colors.emplace_back(
                static_cast<uint8_t>(r),
                static_cast<uint8_t>(g),
                static_cast<uint8_t>(b),
                static_cast<uint8_t>(255));
        }
    }

    bool usedVanillaFallback = false;
    if (carcols.contains("variations") && carcols["variations"].is_array())
    {
        for (const auto &v : carcols["variations"])
        {
            if (!v.is_object())
            {
                continue;
            }
            const CarcolsVariation var{
                ReadJsonInt(v, "primary", 0),
                ReadJsonInt(v, "secondary", 0),
                ReadJsonInt(v, "tertiary", 0),
                ReadJsonInt(v, "quaternary", 0)
            };

            const bool valid = std::all_of(var.begin(), var.end(), [&cfg](int idx) {
                return idx >= 0 && (static_cast<size_t>(idx) < cfg.colors.size() || idx <= 255);
            });
            if (!valid)
            {
                LOG(ERROR) << std::format(
                    "[Carcols] Carcols index out of bounds for model '{}': "
                    "primary={}, secondary={}, tertiary={}, quaternary={}, palette={}, vanilla_max=255",
                    model, var[0], var[1], var[2], var[3], cfg.colors.size());
                continue;
            }

            if (std::any_of(var.begin(), var.end(), [&cfg](int idx) { return static_cast<size_t>(idx) >= cfg.colors.size(); }))
            {
                usedVanillaFallback = true;
            }

            cfg.variations.push_back(var);
        }
    }

    if (usedVanillaFallback)
    {
        LOG_VERBOSE("[Carcols] Model '{}' references vanilla carcols.dat fallback indices outside its {}-color palette.",
            model, cfg.colors.size());
    }

    if (!cfg.variations.empty())
    {
        s_ModelConfigs[model] = std::move(cfg);
    }
}
