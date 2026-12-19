#include "pch.h"
#include "indicator.h"
#include "utils/util.h"
#include "utils/car.h"
#include "utils/render.h"
#include "utils/samp.h"
#include "../damage.h"
#include <CPathFind.h>
#include "defines.h"

void IndicatorComponent::RegisterMaterials(std::unordered_map<uint32_t, eMaterialType>& matMap) {
    matMap[VEHCOL_INDICATOR_LEFT_REAR.ToInt()] = eMaterialType::IndicatorLightLeftRear;
    matMap[VEHCOL_INDICATOR_LEFT_SIDE.ToInt()] = eMaterialType::IndicatorLightLeftMiddle;
    matMap[VEHCOL_INDICATOR_LEFT_FRONT.ToInt()] = eMaterialType::IndicatorLightLeftFront;
    matMap[VEHCOL_INDICATOR_RIGHT_REAR.ToInt()] = eMaterialType::IndicatorLightRightRear;
    matMap[VEHCOL_INDICATOR_RIGHT_SIDE.ToInt()] = eMaterialType::IndicatorLightRightMiddle;
    matMap[VEHCOL_INDICATOR_RIGHT_FRONT.ToInt()] = eMaterialType::IndicatorLightRightFront;
}

eMaterialType IndicatorComponent::GetMatType(CRGBA matCol) {
    if (matCol == VEHCOL_INDICATOR_LEFT_REAR) return eMaterialType::IndicatorLightLeftRear;
    if (matCol == VEHCOL_INDICATOR_LEFT_SIDE) return eMaterialType::IndicatorLightLeftMiddle;
    if (matCol == VEHCOL_INDICATOR_LEFT_FRONT) return eMaterialType::IndicatorLightLeftFront;
    if (matCol == VEHCOL_INDICATOR_RIGHT_REAR) return eMaterialType::IndicatorLightRightRear;
    if (matCol == VEHCOL_INDICATOR_RIGHT_SIDE) return eMaterialType::IndicatorLightRightMiddle;
    if (matCol == VEHCOL_INDICATOR_RIGHT_FRONT) return eMaterialType::IndicatorLightRightFront;
    return eMaterialType::UnknownMaterial;
}

bool IndicatorComponent::TryRegisterDummy(CVehicle* pVeh, RwFrame* pFrame, const std::string_view name, VehLightData& data) {
    if (!name.starts_with("turnl") && !name.starts_with("indicator")) {
        return false;
    }

    bool isLeft = false;
    char pos = 'F';

    if (name.contains("_lf")) {
        isLeft = true; pos = 'F';
    } else if (name.contains("_rf")) {
        isLeft = false; pos = 'F';
    } else if (name.contains("_lr")) {
        isLeft = true; pos = 'R';
    } else if (name.contains("_rr")) {
        isLeft = false; pos = 'R';
    } else if (name.contains("_lm")) {
        isLeft = true; pos = 'M';
    } else if (name.contains("_rm")) {
        isLeft = false; pos = 'M';
    } else {
        return false;
    }

    DummyConfig c = LightManager::CreateBaseConfig(pVeh, pFrame);
    c.corona.color = {255, 145, 0, static_cast<unsigned char>(LightsConfig::Get().gGlobalCoronaIntensity)};
    c.shadow.color = {255, 145, 0, static_cast<unsigned char>(LightsConfig::Get().gGlobalShadowIntensity)};
    c.corona.lightingType = eLightingMode::Directional;

    switch (pos) {
        case 'M':
            c.lightType = isLeft ? eMaterialType::IndicatorLightLeftMiddle : eMaterialType::IndicatorLightRightMiddle;
            c.dummyPos = isLeft ? eDummyPos::Left : eDummyPos::Right;
            break;
        case 'R':
            c.lightType = isLeft ? eMaterialType::IndicatorLightLeftRear : eMaterialType::IndicatorLightRightRear;
            c.dummyPos = eDummyPos::Rear;
            break;
        case 'F':
        default:
            c.lightType = isLeft ? eMaterialType::IndicatorLightLeftFront : eMaterialType::IndicatorLightRightFront;
            c.dummyPos = eDummyPos::Front;
            break;
    }

    data.dummies[c.lightType].push_back(VehicleDummy(c));
    return true;
}

static bool GetCarPathLinkPosition(CCarPathLinkAddress &address, CVector2D &outPos) {
    uint16_t raw = *reinterpret_cast<uint16_t*>(&address);
    if (raw == 0xFFFF || raw == 0) return false;

    uint16_t linkId = raw & 0x3FF;
    uint16_t areaId = (raw >> 10) & 0x3F;

    if (areaId < NUM_PATH_MAP_AREAS && ThePaths.m_pNaviNodes[areaId] && linkId < ThePaths.m_dwNumCarPathLinks[areaId]) {
        outPos.x = static_cast<float>(ThePaths.m_pNaviNodes[areaId][linkId].m_vecPosn.x) / 8.0f;
        outPos.y = static_cast<float>(ThePaths.m_pNaviNodes[areaId][linkId].m_vecPosn.y) / 8.0f;
        return true;
    }
    return false;
}

static inline float GetZAngleForPoint(CVector2D const &point) {
    float angle = CGeneral::GetATanOfXY(point.x, point.y) * 57.295776f - 90.0f;
    while (angle < 0.0f)
        angle += 360.0f;
    return angle;
}

void IndicatorComponent::Process(CVehicle* pVeh, VehLightData& data) {
    static bool bSAMP = SAMP::IsPresent();

    auto vehHasDedicatedIndicators = [](CVehicle* pTarget, VehLightData& targetData) {
        return LightManager::IsMaterialAvailable(pTarget, INDICATOR_LIGHTS_TYPE) ||
               LightManager::IsDummyAvailable(targetData, INDICATOR_LIGHTS_TYPE) ||
               LightManager::IsMaterialAvailable(pTarget, {eMaterialType::STTLightLeft, eMaterialType::STTLightRight, eMaterialType::NABrakeLightLeft, eMaterialType::NABrakeLightRight}) ||
               LightManager::IsDummyAvailable(targetData, {eMaterialType::STTLightLeft, eMaterialType::STTLightRight, eMaterialType::NABrakeLightLeft, eMaterialType::NABrakeLightRight});
    };

    bool hasOwnIndicators = vehHasDedicatedIndicators(pVeh, data);

    data.bUsingGlobalIndicators = LightsConfig::Get().gbGlobalIndicatorLights &&
                                  !hasOwnIndicators &&
                                  (pVeh->m_nVehicleSubClass == VEHICLE_AUTOMOBILE || pVeh->m_nVehicleSubClass == VEHICLE_MTRUCK) &&
                                  !CModelInfo::IsBikeModel(pVeh->m_nModelIndex) &&
                                  pVeh->GetVehicleAppearance() == VEHICLE_APPEARANCE_AUTOMOBILE &&
                                  pVeh->bEngineOn && pVeh->m_fHealth > 0 && !pVeh->bIsDrowning && !pVeh->m_pAttachedTo;

    CVehicle* pTrailer = LightManager::GetAttachedTrailer(pVeh);
    bool hasTrailerIndicators = pTrailer && vehHasDedicatedIndicators(pTrailer, LightManager::m_VehData.Get(pTrailer));
    bool hasIndicators = hasOwnIndicators || data.bUsingGlobalIndicators || hasTrailerIndicators;

    if (!hasIndicators) {
        data.nIndicatorState = eIndicatorState::Off;
        return;
    }

    CPed* pPlayer = FindPlayerPed();
    if (pPlayer && pVeh->IsDriver(pPlayer) &&
        (pVeh->m_nVehicleSubClass == VEHICLE_AUTOMOBILE || pVeh->m_nVehicleSubClass == VEHICLE_BIKE || pVeh->m_nVehicleSubClass == VEHICLE_QUAD || pVeh->m_nVehicleSubClass == VEHICLE_MTRUCK))
    {
        if (InputMgr::IsKeyJustDown(LightsConfig::Get().nIndicatorNoneKey)) {
            data.nIndicatorState = eIndicatorState::Off;
            BlinkerState::Get().Reset();
            data.bWasAutoSteerActive = false;
            data.nAutoSteerPendingDir = eIndicatorState::Off;
            data.nAutoSteerStartTime = 0;
        } else if (InputMgr::IsKeyJustDown(LightsConfig::Get().nIndicatorLeftKey)) {
            data.nIndicatorState = eIndicatorState::LeftOn;
            data.bWasAutoSteerActive = false;
            data.nAutoSteerPendingDir = eIndicatorState::Off;
            data.nAutoSteerStartTime = 0;
        } else if (InputMgr::IsKeyJustDown(LightsConfig::Get().nIndicatorRightKey)) {
            data.nIndicatorState = eIndicatorState::RightOn;
            data.bWasAutoSteerActive = false;
            data.nAutoSteerPendingDir = eIndicatorState::Off;
            data.nAutoSteerStartTime = 0;
        } else if (InputMgr::IsKeyJustDown(LightsConfig::Get().nIndicatorBothKey)) {
            data.nIndicatorState = eIndicatorState::BothOn;
            data.bWasAutoSteerActive = false;
            data.nAutoSteerPendingDir = eIndicatorState::Off;
            data.nAutoSteerStartTime = 0;
        }

        if (LightsConfig::Get().bAutoIndicatorsOnSteer && data.nIndicatorState != eIndicatorState::BothOn) {
            bool bSteerLeft = (pVeh->m_fSteerAngle > 0.08f) || Util::IsKeyPressed('A') || Util::IsKeyPressed(VK_LEFT);
            bool bSteerRight = (pVeh->m_fSteerAngle < -0.08f) || Util::IsKeyPressed('D') || Util::IsKeyPressed(VK_RIGHT);

            eIndicatorState targetDir = eIndicatorState::Off;
            if (bSteerLeft && !bSteerRight) targetDir = eIndicatorState::LeftOn;
            else if (bSteerRight && !bSteerLeft) targetDir = eIndicatorState::RightOn;

            constexpr uint32_t AUTO_STEER_DELAY_MS = 450;

            if (targetDir != eIndicatorState::Off) {
                if (data.nAutoSteerPendingDir != targetDir) {
                    data.nAutoSteerPendingDir = targetDir;
                    data.nAutoSteerStartTime = CTimer::m_snTimeInMilliseconds;
                    if (data.bWasAutoSteerActive) {
                        data.nIndicatorState = eIndicatorState::Off;
                        data.bWasAutoSteerActive = false;
                    }
                } else if (CTimer::m_snTimeInMilliseconds - data.nAutoSteerStartTime >= AUTO_STEER_DELAY_MS) {
                    data.nIndicatorState = targetDir;
                    data.bWasAutoSteerActive = true;
                }
            } else {
                data.nAutoSteerPendingDir = eIndicatorState::Off;
                data.nAutoSteerStartTime = 0;
                if (data.bWasAutoSteerActive) {
                    data.nIndicatorState = eIndicatorState::Off;
                    data.bWasAutoSteerActive = false;
                }
            }
        }
    } else if (pVeh->m_pDriver && !bSAMP) {
        data.nIndicatorState = eIndicatorState::Off;
        CVector2D currPoint, nextPoint, prevPoint;
        bool hasCurr = GetCarPathLinkPosition(pVeh->m_autoPilot.m_nCurrentPathNodeInfo, currPoint);
        bool hasNext = GetCarPathLinkPosition(pVeh->m_autoPilot.m_nNextPathNodeInfo, nextPoint);
        bool hasPrev = GetCarPathLinkPosition(pVeh->m_autoPilot.m_nPreviousPathNodeInfo, prevPoint);

        if (hasCurr && hasNext) {
            CVector2D nextVec = nextPoint - currPoint;
            CVector2D currVec = hasPrev ? (currPoint - prevPoint) : CVector2D(pVeh->GetForward().x, pVeh->GetForward().y);

            if ((nextVec.x != 0.0f || nextVec.y != 0.0f) && (currVec.x != 0.0f || currVec.y != 0.0f)) {
                float angle = GetZAngleForPoint(nextVec) - GetZAngleForPoint(currVec);
                angle = Util::NormalizeAngle(angle);

                if (angle >= 30.0f && angle < 180.0f) {
                    data.nIndicatorState = eIndicatorState::LeftOn;
                } else if (angle <= 330.0f && angle > 180.0f) {
                    data.nIndicatorState = eIndicatorState::RightOn;
                }
            }
        }

        if (data.nIndicatorState == eIndicatorState::Off) {
            if (pVeh->m_autoPilot.m_nCurrentLane == 0 && pVeh->m_autoPilot.m_nNextLane == 1) {
                data.nIndicatorState = eIndicatorState::RightOn;
            } else if (pVeh->m_autoPilot.m_nCurrentLane == 1 && pVeh->m_autoPilot.m_nNextLane == 0) {
                data.nIndicatorState = eIndicatorState::LeftOn;
            }
        }
    }
}

void IndicatorComponent::Render(CVehicle* pControlVeh, CVehicle* pTowedVeh, VehLightData& data) {
    if (!BlinkerState::Get().bIndicatorsDelay || data.nIndicatorState == eIndicatorState::Off) return;

    auto damage = LightDamageState::Get(pControlVeh);
    bool isLeftFrontOk = damage.isFrontLeftOk;
    bool isRightFrontOk = damage.isFrontRightOk;
    bool isLeftRearOk = damage.isRearLeftOk;
    bool isRightRearOk = damage.isRearRightOk;
    bool isLeftMiddleOk = damage.isMiddleLeftOk;
    bool isRightMiddleOk = damage.isMiddleRightOk;

    bool isBike = CModelInfo::IsBikeModel(pControlVeh->m_nModelIndex);
    std::string shdwName = (isBike ? "taillight_bike" : "taillight");
    float shdwSz = 2.0f;

    if (data.nIndicatorState == eIndicatorState::BothOn || data.nIndicatorState == eIndicatorState::LeftOn) {
        LightManager::RenderLights(pControlVeh, pTowedVeh, data, eMaterialType::IndicatorLightLeftFront, true, "indicator", 1.0f, false, isLeftFrontOk);
        LightManager::RenderLights(pControlVeh, pTowedVeh, data, eMaterialType::IndicatorLightLeftMiddle, true, "indicator", 1.0f, false, isLeftMiddleOk);
        LightManager::RenderLights(pControlVeh, pTowedVeh, data, eMaterialType::IndicatorLightLeftRear, true, "indicator", 1.0f, false, isLeftRearOk);
        LightManager::RenderLights(pControlVeh, pTowedVeh, data, eMaterialType::STTLightLeft, true, shdwName, shdwSz, true, isLeftRearOk);
    }

    if (data.nIndicatorState == eIndicatorState::BothOn || data.nIndicatorState == eIndicatorState::RightOn) {
        LightManager::RenderLights(pControlVeh, pTowedVeh, data, eMaterialType::IndicatorLightRightFront, true, "indicator", 1.0f, false, isRightFrontOk);
        LightManager::RenderLights(pControlVeh, pTowedVeh, data, eMaterialType::IndicatorLightRightMiddle, true, "indicator", 1.0f, false, isRightMiddleOk);
        LightManager::RenderLights(pControlVeh, pTowedVeh, data, eMaterialType::IndicatorLightRightRear, true, "indicator", 1.0f, false, isRightRearOk);
        LightManager::RenderLights(pControlVeh, pTowedVeh, data, eMaterialType::STTLightRight, true, shdwName, shdwSz, true, isRightRearOk);
    }

    if (data.nIndicatorState == eIndicatorState::BothOn || data.nIndicatorState == eIndicatorState::LeftOn) {
        LightManager::RenderLights(pControlVeh, pTowedVeh, data, eMaterialType::NABrakeLightLeft, true, "indicator", 1.0f, false, isLeftRearOk);
    }

    if (data.nIndicatorState == eIndicatorState::BothOn || data.nIndicatorState == eIndicatorState::RightOn) {
        LightManager::RenderLights(pControlVeh, pTowedVeh, data, eMaterialType::NABrakeLightRight, true, "indicator", 1.0f, false, isRightRearOk);
    }
}

void IndicatorComponent::ProcessPointLights(CVehicle* pControlVeh, VehLightData& controlData, CVehicle* pTargetVeh, VehLightData& targetData) {
    if (controlData.nIndicatorState != eIndicatorState::Off) {
        float indRadius = 1.40f;

        if (BlinkerState::Get().bIndicatorsDelay) {
            auto renderIndPointLight = [&](eMaterialType type, bool isDamaged) {
                if (isDamaged || !LightManager::IsDummyAvailable(targetData, type) || !targetData.bLightStates[type]) return;
                for (auto& e : targetData.dummies[type]) {
                    e->Update();
                    const bool isSpotlight = (e->GetRef().corona.lightingType != eLightingMode::NonDirectional);
                    RenderUtil::RegisterPointLight(&e->Get(), e->Get().corona.color, indRadius, isSpotlight);
                }
            };

            if (controlData.nIndicatorState == eIndicatorState::BothOn || controlData.nIndicatorState == eIndicatorState::LeftOn) {
                bool isLeftFrontDamaged = !pTargetVeh->bSirenOrAlarm && (Util::IsLightDamaged(pTargetVeh, eLights::LIGHT_FRONT_LEFT) || Util::IsPanelDamaged(pTargetVeh, ePanels::WING_FRONT_LEFT));
                bool isLeftRearDamaged = Util::IsLightDamaged(pTargetVeh, eLights::LIGHT_REAR_LEFT) || Util::IsPanelDamaged(pTargetVeh, ePanels::WING_REAR_LEFT);
                renderIndPointLight(eMaterialType::IndicatorLightLeftFront, isLeftFrontDamaged);
                renderIndPointLight(eMaterialType::IndicatorLightLeftRear, isLeftRearDamaged);
                renderIndPointLight(eMaterialType::IndicatorLightLeftMiddle, Util::IsPanelDamaged(pTargetVeh, ePanels::WING_FRONT_LEFT));
                renderIndPointLight(eMaterialType::NABrakeLightLeft, isLeftRearDamaged);
                renderIndPointLight(eMaterialType::STTLightLeft, isLeftRearDamaged);
            }

            if (controlData.nIndicatorState == eIndicatorState::BothOn || controlData.nIndicatorState == eIndicatorState::RightOn) {
                bool isRightFrontDamaged = !pTargetVeh->bSirenOrAlarm && (Util::IsLightDamaged(pTargetVeh, eLights::LIGHT_FRONT_RIGHT) || Util::IsPanelDamaged(pTargetVeh, ePanels::WING_FRONT_RIGHT));
                bool isRightRearDamaged = Util::IsLightDamaged(pTargetVeh, eLights::LIGHT_REAR_RIGHT) || Util::IsPanelDamaged(pTargetVeh, ePanels::WING_REAR_RIGHT);
                renderIndPointLight(eMaterialType::IndicatorLightRightFront, isRightFrontDamaged);
                renderIndPointLight(eMaterialType::IndicatorLightRightRear, isRightRearDamaged);
                renderIndPointLight(eMaterialType::IndicatorLightRightMiddle, Util::IsPanelDamaged(pTargetVeh, ePanels::WING_FRONT_RIGHT));
                renderIndPointLight(eMaterialType::NABrakeLightRight, isRightRearDamaged);
                renderIndPointLight(eMaterialType::STTLightRight, isRightRearDamaged);
            }
        }
        else if (controlData.bUsingGlobalIndicators &&
                 !LightManager::IsMaterialAvailable(pTargetVeh, INDICATOR_LIGHTS_TYPE) &&
                 !LightManager::IsDummyAvailable(targetData, INDICATOR_LIGHTS_TYPE) &&
                 !LightManager::IsMaterialAvailable(pTargetVeh, {eMaterialType::NABrakeLightLeft, eMaterialType::NABrakeLightRight, eMaterialType::STTLightLeft, eMaterialType::STTLightRight}) &&
                 !LightManager::IsDummyAvailable(targetData, {eMaterialType::NABrakeLightLeft, eMaterialType::NABrakeLightRight, eMaterialType::STTLightLeft, eMaterialType::STTLightRight})) {
            bool isBike = CModelInfo::IsBikeModel(pTargetVeh->m_nModelIndex);

            for (bool isLeft : {true, false}) {
                bool isActive = isLeft ? (controlData.nIndicatorState == eIndicatorState::LeftOn || controlData.nIndicatorState == eIndicatorState::BothOn)
                                       : (controlData.nIndicatorState == eIndicatorState::RightOn || controlData.nIndicatorState == eIndicatorState::BothOn);
                if (!isActive) continue;

                eLights lightEnum = isLeft ? eLights::LIGHT_REAR_LEFT : eLights::LIGHT_REAR_RIGHT;
                ePanels wingEnum = isLeft ? ePanels::WING_REAR_LEFT : ePanels::WING_REAR_RIGHT;
                if (Util::IsLightDamaged(pTargetVeh, lightEnum) || Util::IsPanelDamaged(pTargetVeh, wingEnum)) continue;

                eMaterialType indType = isLeft ? eMaterialType::IndicatorLightLeftRear : eMaterialType::IndicatorLightRightRear;
                eMaterialType naType = isLeft ? eMaterialType::NABrakeLightLeft : eMaterialType::NABrakeLightRight;
                if (LightManager::IsDummyAvailable(targetData, {indType, naType})) continue;

                for (eMaterialType t : {isLeft ? eMaterialType::TailLightLeft : eMaterialType::TailLightRight, isLeft ? eMaterialType::BrakeLightLeft : eMaterialType::BrakeLightRight}) {
                    eMaterialType actualType = t;
                    if (!LightManager::IsDummyAvailable(targetData, actualType) && isBike) {
                        if (LightManager::IsDummyAvailable(targetData, eMaterialType::TailLightRight))
                            actualType = eMaterialType::TailLightRight;
                        else if (LightManager::IsDummyAvailable(targetData, eMaterialType::TailLightLeft))
                            actualType = eMaterialType::TailLightLeft;
                    }

                    if (LightManager::IsDummyAvailable(targetData, actualType) && targetData.bLightStates[actualType]) {
                        for (auto& e : targetData.dummies[actualType]) {
                            e->Update();
                            RenderUtil::RegisterPointLight(&e->Get(), e->Get().corona.color, indRadius, true);
                        }
                        break;
                    }
                }
            }
        }
    }
}

