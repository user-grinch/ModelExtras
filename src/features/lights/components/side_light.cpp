#include "pch.h"
#include "side_light.h"
#include "utils/util.h"
#include "utils/car.h"
#include "utils/render.h"
#include "../damage.h"
#include "defines.h"

void SideLightComponent::RegisterMaterials(std::unordered_map<uint32_t, eMaterialType>& matMap) {
    matMap[VEHCOL_SIDELIGHT_LEFT.ToInt()] = eMaterialType::SideLightLeft;
    matMap[VEHCOL_SIDELIGHT_RIGHT.ToInt()] = eMaterialType::SideLightRight;
}

eMaterialType SideLightComponent::GetMatType(CRGBA matCol) {
    if (matCol == VEHCOL_SIDELIGHT_LEFT) return eMaterialType::SideLightLeft;
    if (matCol == VEHCOL_SIDELIGHT_RIGHT) return eMaterialType::SideLightRight;
    return eMaterialType::UnknownMaterial;
}

bool SideLightComponent::TryRegisterDummy(CVehicle* pVeh, RwFrame* pFrame, const std::string_view name, VehLightData& data) {
    if (auto d = Util::GetCharsAfterPrefix(name, "sidelight_", 1)) {
        DummyConfig c = LightManager::CreateBaseConfig(pVeh, pFrame);
        c.corona.color = {255, 145, 0, static_cast<unsigned char>(LightsConfig::Get().gGlobalCoronaIntensity)};
        c.shadow.color = {255, 145, 0, static_cast<unsigned char>(LightsConfig::Get().gGlobalShadowIntensity)};
        c.corona.lightingType = eLightingMode::Directional;
        if (d == "L") {
            c.lightType = eMaterialType::SideLightLeft;
            c.dummyPos = eDummyPos::Left;
        } else {
            c.lightType = eMaterialType::SideLightRight;
            c.dummyPos = eDummyPos::Right;
        }
        data.dummies[c.lightType].push_back(VehicleDummy(c));
        return true;
    }
    return false;
}

void SideLightComponent::Render(CVehicle* pControlVeh, CVehicle* pTowedVeh, VehLightData& data) {
    if (!CarUtil::AreLightsOn(pControlVeh)) return;
    auto damage = LightDamageState::Get(pControlVeh);
    LightManager::RenderLights(pControlVeh, pTowedVeh, data, eMaterialType::SideLightLeft, true, "indicator", 1.85f, false, damage.isMiddleLeftOk);
    LightManager::RenderLights(pControlVeh, pTowedVeh, data, eMaterialType::SideLightRight, true, "indicator", 1.85f, false, damage.isMiddleRightOk);
}

void SideLightComponent::ProcessPointLights(CVehicle* pControlVeh, VehLightData& controlData, CVehicle* pTargetVeh, VehLightData& targetData) {
    bool isHeadlightsOn = CarUtil::AreLightsOn(pControlVeh);

    if (isHeadlightsOn) {
        for (eMaterialType type : {eMaterialType::SideLightLeft, eMaterialType::SideLightRight}) {
            if (!LightManager::IsDummyAvailable(targetData, type) || !targetData.bLightStates[type]) continue;

            bool isLeft = (type == eMaterialType::SideLightLeft);
            ePanels wingEnum = isLeft ? ePanels::WING_FRONT_LEFT : ePanels::WING_FRONT_RIGHT;
            ePanels rearWingEnum = isLeft ? ePanels::WING_REAR_LEFT : ePanels::WING_REAR_RIGHT;
            if (Util::IsPanelDamaged(pTargetVeh, wingEnum) || Util::IsPanelDamaged(pTargetVeh, rearWingEnum)) {
                continue;
            }

            for (auto& e : targetData.dummies[type]) {
                e->Update();
                const bool isSpotlight = (e->GetRef().corona.lightingType != eLightingMode::NonDirectional);
                RenderUtil::RegisterPointLight(&e->Get(), e->Get().corona.color, 1.5f, isSpotlight);
            }
        }
    }
}
