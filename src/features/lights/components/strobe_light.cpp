#include "pch.h"
#include "strobe_light.h"
#include "utils/modelinfomgr.h"
#include "utils/util.h"
#include "utils/render.h"

int GetStrobeIndex(CVehicle *pVeh, RpMaterial *pMat) {
    return pMat->color.blue;
}

void StrobeLightComponent::RegisterMaterials(std::unordered_map<uint32_t, eMaterialType>& matMap) {
    matMap[VEHCOL_STROBELIGHT.ToInt()] = eMaterialType::StrobeLight;
}

eMaterialType StrobeLightComponent::GetMatType(CRGBA matCol) {
    if (matCol == VEHCOL_STROBELIGHT) return eMaterialType::StrobeLight;
    return eMaterialType::UnknownMaterial;
}

bool StrobeLightComponent::TryRegisterDummy(CVehicle* pVeh, RwFrame* pFrame, const std::string_view name, VehLightData& data) {
    if (auto d = Util::GetDigitsAfter(name, "strobe_light")) {
        DummyConfig c = LightManager::CreateBaseConfig(pVeh, pFrame);
        c.lightType = eMaterialType::StrobeLight;
        c.dummyPos = eDummyPos::Front;
        c.dummyIdx = d.value();
        data.dummies[c.lightType].push_back(VehicleDummy(c));
        return true;
    }
    return false;
}

void StrobeLightComponent::Process(CVehicle* pVeh, VehLightData& data) {}

void StrobeLightComponent::Render(CVehicle* pControlVeh, CVehicle* pTowedVeh, VehLightData& data) {
    LightManager::RenderLight(pControlVeh, data, eMaterialType::StrobeLight, true);
}

void StrobeLightComponent::ProcessPointLights(CVehicle* pControlVeh, VehLightData& controlData, CVehicle* pTargetVeh, VehLightData& targetData) {
    if (pControlVeh != pTargetVeh) return;
    if (LightManager::IsDummyAvailable(targetData, eMaterialType::StrobeLight) && targetData.bLightStates[eMaterialType::StrobeLight]) {
        for (auto& dummy : targetData.dummies[eMaterialType::StrobeLight]) {
            dummy->Update();
            const auto& c = dummy->GetRef();
            if (c.strobe.enabled) {
                const bool isSpotlight = (c.corona.lightingType != eLightingMode::NonDirectional);
                RenderUtil::RegisterPointLight(&dummy->Get(), c.corona.color, 6.0f, isSpotlight);
            }
        }
    }
}
