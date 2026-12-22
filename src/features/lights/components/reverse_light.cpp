#include "pch.h"
#include "reverse_light.h"
#include "utils/util.h"
#include "utils/car.h"
#include "utils/render.h"
#include "../damage.h"
#include "defines.h"

void ReverseLightComponent::RegisterMaterials(std::unordered_map<uint32_t, eMaterialType>& matMap) {
    matMap[VEHCOL_REVERSELIGHT_LEFT.ToInt()] = eMaterialType::ReverseLightLeft;
    matMap[VEHCOL_REVERSELIGHT_RIGHT.ToInt()] = eMaterialType::ReverseLightRight;
}

eMaterialType ReverseLightComponent::GetMatType(CRGBA matCol) {
    if (matCol == VEHCOL_REVERSELIGHT_LEFT) return eMaterialType::ReverseLightLeft;
    if (matCol == VEHCOL_REVERSELIGHT_RIGHT) return eMaterialType::ReverseLightRight;
    return eMaterialType::UnknownMaterial;
}

bool ReverseLightComponent::TryRegisterDummy(CVehicle* pVeh, RwFrame* pFrame, const std::string_view name, VehLightData& data) {
    if (name.starts_with("revl") || name.starts_with("reversingl")) {
        bool isLeft = name.contains("_l") || name.contains("_l_");
        bool isRight = name.contains("_r") || name.contains("_r_");
        if (!isLeft && !isRight) return false;

        DummyConfig c = LightManager::CreateBaseConfig(pVeh, pFrame);
        c.dummyPos = eDummyPos::Rear;
        c.lightType = isLeft ? eMaterialType::ReverseLightLeft : eMaterialType::ReverseLightRight;
        c.corona.color = {255, 245, 225, static_cast<unsigned char>(LightsConfig::Get().gGlobalCoronaIntensity)};
        c.shadow.color = {255, 245, 225, static_cast<unsigned char>(LightsConfig::Get().gGlobalShadowIntensity)};
        c.corona.lightingType = eLightingMode::Directional;
        data.dummies[c.lightType].push_back(VehicleDummy(c));
        return true;
    }
    return false;
}

void ReverseLightComponent::Render(CVehicle* pControlVeh, CVehicle* pTowedVeh, VehLightData& data) {
    bool isBike = CModelInfo::IsBikeModel(pControlVeh->m_nModelIndex);
    std::string shdwName = (isBike ? "taillight_bike" : "reverse");
    float shdwSz = 2.0f;

    if (pControlVeh->m_nVehicleSubClass == VEHICLE_AUTOMOBILE || pControlVeh->m_nVehicleSubClass == VEHICLE_MTRUCK
        || pControlVeh->m_nVehicleSubClass == VEHICLE_QUAD || pControlVeh->m_nVehicleSubClass == VEHICLE_BIKE
        || pControlVeh->m_nVehicleSubClass == VEHICLE_TRAILER) 
    {
        bool reverseLightsOn = !isBike && pControlVeh->m_nCurrentGear == 0 && (Util::GetVehicleSpeed(pControlVeh) >= 0.001f) && pControlVeh->m_pDriver;
        if (reverseLightsOn) {
            auto damage = LightDamageState::Get(pControlVeh);
            LightManager::RenderLights(pControlVeh, pTowedVeh, data, eMaterialType::ReverseLightLeft, true, shdwName, shdwSz, false, damage.isRearLeftOk);
            LightManager::RenderLights(pControlVeh, pTowedVeh, data, eMaterialType::ReverseLightRight, true, shdwName, shdwSz, false, damage.isRearRightOk);
        }
    }
}

void ReverseLightComponent::ProcessPointLights(CVehicle* pControlVeh, VehLightData& controlData, CVehicle* pTargetVeh, VehLightData& targetData) {
    bool isReversing = (pControlVeh->m_nCurrentGear == 0) && (Util::GetVehicleSpeed(pControlVeh) >= 0.001f || pControlVeh->m_fBreakPedal > 0.05f) && (pControlVeh->m_pDriver != nullptr) && (pControlVeh->m_nVehicleSubClass == VEHICLE_AUTOMOBILE || pControlVeh->m_nVehicleSubClass == VEHICLE_MTRUCK || pControlVeh->m_nVehicleSubClass == VEHICLE_QUAD);

    if (isReversing) {
        for (eMaterialType type : {eMaterialType::ReverseLightLeft, eMaterialType::ReverseLightRight}) {
            if (!LightManager::IsDummyAvailable(targetData, type) || !targetData.bLightStates[type]) {
                continue;
            }

            bool isLeft = (type == eMaterialType::ReverseLightLeft);
            eLights lightEnum = isLeft ? eLights::LIGHT_REAR_LEFT : eLights::LIGHT_REAR_RIGHT;
            ePanels wingEnum = isLeft ? ePanels::WING_REAR_LEFT : ePanels::WING_REAR_RIGHT;
            if (Util::IsLightDamaged(pTargetVeh, lightEnum) || Util::IsPanelDamaged(pTargetVeh, wingEnum)) {
                continue;
            }

            for (auto& e : targetData.dummies[type]) {
                e->Update();
                const bool isSpotlight = (e->GetRef().corona.lightingType != eLightingMode::NonDirectional);
                RenderUtil::RegisterPointLight(&e->Get(), e->Get().corona.color, 3.2f, isSpotlight);
            }
        }
    }
}
