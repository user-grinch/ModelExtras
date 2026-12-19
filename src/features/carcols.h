#pragma once
#include <plugin.h>
#include "core/base.h"
#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

using CarcolsVariation = std::array<int, 4>;

struct ModelCarcols
{
    std::vector<CRGBA> colors;
    std::vector<CarcolsVariation> variations;
};

struct CarcolsData
{
    int variationIdx = -1;
    int boundModel = -1;
    bool initialized = false;
    bool explicitOverride = false;
    uint8_t customMask = 0;            // Bit i set => slot i carries a custom RGB override
    std::array<uint8_t, 4> baseSlot{}; // Vanilla color indices when custom colors were bound
    std::array<CRGBA, 4> colors{};

    CarcolsData(CVehicle *) {}
    ~CarcolsData() {}
};

class Carcols : public CVehFeature<CarcolsData>
{
private:
    static inline bool m_bEnabled = false;
    static inline std::unordered_map<int, ModelCarcols> s_ModelConfigs;

    static void EnsureInitialized(CVehicle *pVeh, CarcolsData &data);
    static CRGBA ResolveSlotColor(CVehicle *pVeh, int slot, uint8_t curIdx, bool hasRemapTex);
    static void OnRespray(CVehicle *pVeh);

protected:
    void Init() override;
    void ReloadConfig() override;
    void Reload(CVehicle *pVeh) override { RefreshVehicle(pVeh); }
    void OnToggle(CVehicle *pVeh, bool enabled) override;

public:
    Carcols() : CVehFeature<CarcolsData>("Carcols", "FEATURES", eFeatureMatrix::IVFCarcols) {}
    static void ClearConfigs();
    static void Parse(const nlohmann::json &data, int model);
    static bool GetColor(CVehicle *pVeh, RpMaterial *pMat, CRGBA &col);
    static CRGBA GetSlotColor(CVehicle *pVeh, int slot);
    static bool SetVehicleColors(CVehicle *pVeh, const std::array<CRGBA, 4> &cols);
    static int GetVariationCount(int modelIndex);
    static int GetVariation(CVehicle *pVeh);
    static bool SetVariation(CVehicle *pVeh, int variationIndex);
    static void RefreshVehicle(CVehicle *pVeh);
};
