#include "pch.h"
#include "manager.h"
#include "utils/modelinfomgr.h"
#include "utils/render.h"
#include "utils/util.h"
#include "utils/car.h"
#include "utils/datamgr.h"
#include "defines.h"
#include "damage.h"
#include "components/headlight.h"
#include "components/indicator.h"
#include "components/reverse_light.h"
#include "components/brake_light.h"
#include "components/tail_light.h"
#include "components/stt_light.h"
#include "components/nabrake_light.h"
#include "components/fog_light.h"
#include "components/strobe_light.h"
#include "components/drl_light.h"
#include "components/side_light.h"
#include "components/spot_light.h"

void LightManager::Init() {
    m_Components.clear();
    m_MaterialMap.clear();

    m_Components.push_back(std::make_unique<HeadlightComponent>());
    m_Components.push_back(std::make_unique<IndicatorComponent>());
    m_Components.push_back(std::make_unique<ReverseLightComponent>());
    m_Components.push_back(std::make_unique<BrakeLightComponent>());
    m_Components.push_back(std::make_unique<TailLightComponent>());
    m_Components.push_back(std::make_unique<STTLightComponent>());
    m_Components.push_back(std::make_unique<NABrakeLightComponent>());
    m_Components.push_back(std::make_unique<FogLightComponent>());
    m_Components.push_back(std::make_unique<StrobeLightComponent>());
    m_Components.push_back(std::make_unique<DRLLightComponent>());
    m_Components.push_back(std::make_unique<SideLightComponent>());
    m_Components.push_back(std::make_unique<SpotLightComponent>());

    for (const auto& comp : m_Components) {
        comp->RegisterMaterials(m_MaterialMap);
    }
}

DummyConfig LightManager::CreateBaseConfig(CVehicle* pVeh, RwFrame* pFrame) {
    DummyConfig c;
    c.frame = pFrame;
    c.position = pFrame->modelling.pos;
    c.pVeh = pVeh;
    c.corona.size = LightsConfig::Get().gfGlobalCoronaSize;
    c.corona.color = {255, 242, 225, static_cast<unsigned char>(LightsConfig::Get().gGlobalCoronaIntensity)};
    c.corona.lightingType = eLightingMode::NonDirectional;
    c.shadow.size = LightsConfig::Get().gfLightShadowSizeMul;
    c.shadow.color = {255, 242, 225, static_cast<unsigned char>(LightsConfig::Get().gGlobalShadowIntensity)};
    return c;
}

eMaterialType LightManager::GetMatType(RpMaterial* pMat) {
    if (Util::IsAntiPatternLightMaterial(pMat)) {
        return eMaterialType::UnknownMaterial;
    }

    CRGBA matCol = *reinterpret_cast<CRGBA*>(RpMaterialGetColor(pMat));
    matCol.a = 255;

    auto it = m_MaterialMap.find(matCol.ToInt());
    if (it != m_MaterialMap.end()) {
        return it->second;
    }

    return eMaterialType::UnknownMaterial;
}

void LightManager::RegisterDummy(CVehicle* pVeh, RwFrame* pFrame, const std::string_view name) {
    if (!pVeh || !pFrame) return;

    VehLightData& data = m_VehData.Get(pVeh);

    if (!rwLinkListEmpty(&pFrame->objectList)) {
        // Pop-up headlights are animated geometry frames (RpAtomic attached), not empty dummies.
        // Only HeadlightComponent inspects non-empty frames to detect pop-up lights.
        for (const auto& comp : m_Components) {
            if (dynamic_cast<HeadlightComponent*>(comp.get())) {
                comp->TryRegisterDummy(pVeh, pFrame, name, data);
                break;
            }
        }
        return;
    }

    for (const auto& comp : m_Components) {
        if (comp->TryRegisterDummy(pVeh, pFrame, name, data)) return;
    }
}

void LightManager::Process(CVehicle* pVeh) {
    if (!pVeh) return;

    VehLightData& data = m_VehData.Get(pVeh);
    if (LightsConfig::Get().bLightsRequireEngine && Util::IsEngineOff(pVeh)) {
        data.bLongLightsOn = false;
        pVeh->bLightsOn = false;
    }

    for (const auto& comp : m_Components) {
        comp->Process(pVeh, data);
    }
}

static float GetCoronaDistanceMulForLight(eMaterialType lightType) {
    if (lightType == eMaterialType::HeadLightLeft || lightType == eMaterialType::HeadLightRight || lightType == eMaterialType::HighBeamLeft || lightType == eMaterialType::HighBeamRight) {
        return RenderUtil::GetHeadLightCoronaDistanceMul();
    }
    if (lightType == eMaterialType::TailLightLeft || lightType == eMaterialType::TailLightRight ||
        lightType == eMaterialType::BrakeLightLeft || lightType == eMaterialType::BrakeLightRight ||
        lightType == eMaterialType::ReverseLightLeft || lightType == eMaterialType::ReverseLightRight ||
        lightType == eMaterialType::STTLightLeft || lightType == eMaterialType::STTLightRight ||
        lightType == eMaterialType::NABrakeLightLeft || lightType == eMaterialType::NABrakeLightRight) {
        return RenderUtil::GetTailLightCoronaDistanceMul();
    }
    return RenderUtil::GetCoronaDistanceMul();
}

void LightManager::EnableDummy(int id, VehicleDummy *dummy, CVehicle *pVeh, float szMul, float alphaMul) {
    if (LightsConfig::Get().gbLightCoronasFeature && alphaMul > 0.01f) {
        DummyConfig &c = dummy->Get();
        CRGBA origColor = c.corona.color;
        c.corona.color.a = static_cast<unsigned char>(std::clamp(static_cast<float>(origColor.a) * alphaMul, 0.0f, 255.0f));
        float distMul = GetCoronaDistanceMulForLight(c.lightType);
        if (c.corona.lightingType == eLightingMode::NonDirectional) {
            float nearClip = (c.lightType == eMaterialType::StrobeLight) ? -1.0f : 0.15f;
            RenderUtil::RegisterCorona(pVeh, (reinterpret_cast<unsigned int>(pVeh) * 255) + 255 + id, c.position, c.corona.color, c.corona.size * szMul, distMul, c.corona.textureType, nearClip);
        } else {
            RenderUtil::RegisterCoronaDirectional(&dummy->Get(), c.rotation.angle, 180.0f, szMul, c.corona.lightingType == eLightingMode::Inversed, distMul);
        }
        c.corona.color = origColor;
    }
}

static bool RenderDummyElements(CVehicle* pVeh, VehLightData& data, eMaterialType type, float factor, const std::string& texture, float sz, bool highlight, bool isDummyOk, bool materialsOnly) {
    if (!LightManager::IsDummyAvailable(data, type)) return false;

    bool hasActiveDummy = false;
    int id = static_cast<int>(type) * 1000;
    bool isBike = pVeh->m_nVehicleSubClass == VEHICLE_BIKE;

    for (auto& dummy : data.dummies[type]) {
        const DummyConfig& c = dummy->GetRef();
        dummy->Update();
        RwFrame *parent = RwFrameGetParent(dummy->Get().frame);
        bool isDamaged = false;
        if (c.damagePanel != -1 || c.damageDoor != -1) {
            isDamaged = CarUtil::IsDummyDamaged(pVeh, c);
        } else if (parent) {
            isDamaged = Util::IsFrameDamaged(pVeh, parent);
        }
        if (!isDamaged && parent) {
            isDamaged = !FrameUtil::IsOkAtomicVisible(parent);
        }
        bool atomicCheck = !isBike && pVeh->GetIsOnScreen() && isDamaged;

        if (atomicCheck || !isDummyOk) {
            continue;
        }

        hasActiveDummy = true;

        if (type == eMaterialType::StrobeLight) {
            size_t timer = CTimer::m_snTimeInMilliseconds;
            if (timer - c.strobe.timer > c.strobe.delay) {
                dummy->Get().strobe.enabled = !c.strobe.enabled;
                dummy->Get().strobe.timer = timer;
            }

            if (c.strobe.enabled) {
                ModelInfoMgr::EnableStrobeMaterial(pVeh, c.dummyIdx);
            } else {
                continue;
            }
        }

        if (materialsOnly) {
            continue;
        }

        float szMul = 1.0f;
        if (type == eMaterialType::HeadLightLeft || type == eMaterialType::HeadLightRight) {
            if (!LightManager::IsDummyAvailable(data, {eMaterialType::HighBeamLeft, eMaterialType::HighBeamRight})) {
                szMul = 1.0f + 2.0f * data.fHighBeamFactor;
            }
            if (highlight && !data.bLongLightsOn) {
                szMul = std::max(szMul, 3.00f);
            }
        } else if (highlight) {
            szMul = (type == eMaterialType::TailLightLeft || type == eMaterialType::TailLightRight) ? 1.50f : 3.00f;
        }
        LightManager::EnableDummy((int)pVeh + 42 + id++, &dummy, pVeh, szMul, factor);

        if (c.shadow.render && factor > 0.01f) {
            std::string tex = c.shadow.texture.empty() ? texture : c.shadow.texture;
            if (c.shadow.texture.empty() && (type == eMaterialType::HeadLightLeft || type == eMaterialType::HeadLightRight) && data.fHighBeamFactor > 0.3f) {
                tex = "headlight_long";
            }
            if (!tex.empty()) {
                RenderUtil::RegisterShadowDirectional(&dummy->Get(), tex, sz * c.shadow.size, factor);
            }
        }
    }

    return hasActiveDummy;
}

void LightManager::Render(CVehicle* pControlVeh, CVehicle* pTowedVeh) {
    if (!pControlVeh) return;
    if (!pTowedVeh) pTowedVeh = pControlVeh;
    if (pControlVeh != pTowedVeh && (pTowedVeh->m_nVehicleSubClass != VEHICLE_TRAILER && !CModelInfo::IsTrailerModel(pTowedVeh->m_nModelIndex))) {
        pTowedVeh = pControlVeh;
    }

    if (pControlVeh != pTowedVeh && pTowedVeh->m_pRwClump) {
        pTowedVeh->UpdateRwFrame();
    }

    VehLightData& data = m_VehData.Get(pControlVeh);
    eIndicatorState indState = data.nIndicatorState;

    data.bLightRenderedThisFrame.fill(false);
    if (pControlVeh != pTowedVeh) {
        m_VehData.Get(pTowedVeh).bLightRenderedThisFrame.fill(false);
    }

    bool isAlarmActive = pControlVeh->m_nAlarmState != 0 && pControlVeh->m_nAlarmState != 0xFFFF;

    if (LightsConfig::Get().bLightsRequireEngine && Util::IsEngineOff(pControlVeh)) {
        pControlVeh->bLightsOn = false;
        pControlVeh->m_renderLights.m_bLeftFront = false;
        pControlVeh->m_renderLights.m_bRightFront = false;
        pControlVeh->m_renderLights.m_bLeftRear = false;
        pControlVeh->m_renderLights.m_bRightRear = false;

        if (!isAlarmActive && indState == eIndicatorState::Off) {
            return;
        }
    }

    // Fix for UIF SAMP server https://github.com/user-grinch/ModelExtras/issues/112
    // Don't clear light state when lights are forced on/already on via SAMP or alarm is active
    if (((Util::IsEngineOff(pControlVeh) && indState == eIndicatorState::Off && !isAlarmActive) && !CarUtil::IsLightsForcedOn(pControlVeh) && !pControlVeh->bLightsOn) || CarUtil::IsLightsForcedOff(pControlVeh)) {
        pControlVeh->bLightsOn = false;
        pControlVeh->m_renderLights.m_bLeftFront = false;
        pControlVeh->m_renderLights.m_bRightFront = false;
        pControlVeh->m_renderLights.m_bLeftRear = false;
        pControlVeh->m_renderLights.m_bRightRear = false;
    }

    // Fix for park car alarm lights
    // Allow through if lights, indicators, or alarm are explicitly on
    if (pControlVeh->m_fHealth <= 0.0f || ((Util::IsEngineOff(pControlVeh) && indState == eIndicatorState::Off && !isAlarmActive) && !CarUtil::IsLightsForcedOn(pControlVeh) && !pControlVeh->bLightsOn)) {
        return;
    }

    for (const auto& comp : m_Components) {
        comp->Render(pControlVeh, pTowedVeh, data);
    }

    auto ProcessFadeOut = [](CVehicle* pVeh, VehLightData& vData) {
        for (int t = 0; t < eMaterialType::TotalMaterial; ++t) {
            eMaterialType type = static_cast<eMaterialType>(t);
            if (!vData.bLightRenderedThisFrame[type] && vData.fLightFactor[type] > 0.001f) {
                bool isDamagedLight = false;
                if (type == eMaterialType::HeadLightLeft || type == eMaterialType::HighBeamLeft) {
                    isDamagedLight = Util::IsLightDamaged(pVeh, eLights::LIGHT_FRONT_LEFT) || Util::IsPanelDamaged(pVeh, ePanels::WING_FRONT_LEFT);
                } else if (type == eMaterialType::HeadLightRight || type == eMaterialType::HighBeamRight) {
                    isDamagedLight = Util::IsLightDamaged(pVeh, eLights::LIGHT_FRONT_RIGHT) || Util::IsPanelDamaged(pVeh, ePanels::WING_FRONT_RIGHT);
                } else if (type == eMaterialType::TailLightLeft || type == eMaterialType::BrakeLightLeft || type == eMaterialType::ReverseLightLeft) {
                    isDamagedLight = Util::IsLightDamaged(pVeh, eLights::LIGHT_REAR_LEFT) || Util::IsPanelDamaged(pVeh, ePanels::WING_REAR_LEFT);
                } else if (type == eMaterialType::TailLightRight || type == eMaterialType::BrakeLightRight || type == eMaterialType::ReverseLightRight) {
                    isDamagedLight = Util::IsLightDamaged(pVeh, eLights::LIGHT_REAR_RIGHT) || Util::IsPanelDamaged(pVeh, ePanels::WING_REAR_RIGHT);
                }

                if (isDamagedLight) {
                    vData.fLightFactor[type] = 0.0f;
                    continue;
                }

                float inertia = GetLightInertia(pVeh, vData, type);
                if (inertia > 0.0001f) {
                    float step = (CTimer::ms_fTimeStep / 50.0f) / inertia;
                    vData.fLightFactor[type] = std::max(0.0f, vData.fLightFactor[type] - step);
                } else {
                    vData.fLightFactor[type] = 0.0f;
                }

                if (vData.fLightFactor[type] > 0.001f) {
                    float sz = (type == eMaterialType::HeadLightLeft || type == eMaterialType::HeadLightRight) ? LightsConfig::Get().headlightSz : 1.0f;
                    std::string tex = (type == eMaterialType::HeadLightLeft || type == eMaterialType::HeadLightRight) ? ((vData.fHighBeamFactor > 0.3f) ? "headlight_long" : "headlight_short") : "";
                    RenderDummyElements(pVeh, vData, type, vData.fLightFactor[type], tex, sz, false, true, false);
                    ModelInfoMgr::EnableMaterial(pVeh, type);
                } else {
                    if ((type == eMaterialType::HeadLightLeft || type == eMaterialType::HeadLightRight) &&
                        vData.fLightFactor[eMaterialType::HeadLightLeft] <= 0.001f &&
                        vData.fLightFactor[eMaterialType::HeadLightRight] <= 0.001f) {
                        vData.fHighBeamFactor = 0.0f;
                        vData.bLongLightsOn = false;
                    }
                }
            }
        }
    };

    ProcessFadeOut(pControlVeh, data);
    if (pControlVeh != pTowedVeh) {
        ProcessFadeOut(pTowedVeh, m_VehData.Get(pTowedVeh));
    }
}

void LightManager::RenderLight(CVehicle* pVeh, VehLightData& data, eMaterialType type, bool isOn, const std::string& texture, float sz, bool highlight, bool isDummyOk, bool materialsOnly) {
    if (!isOn || !data.bLightStates[type]) return;

    float inertia = GetLightInertia(pVeh, data, type);
    if (!data.bLightRenderedThisFrame[type]) {
        data.bLightRenderedThisFrame[type] = true;
        if (inertia > 0.0001f) {
            float step = (CTimer::ms_fTimeStep / 50.0f) / inertia;
            data.fLightFactor[type] = std::min(1.0f, data.fLightFactor[type] + step);
        } else {
            data.fLightFactor[type] = 1.0f;
        }
    }

    if (type == eMaterialType::HeadLightLeft || type == eMaterialType::HeadLightRight) {
        float target = (data.bLongLightsOn && isOn) ? 1.0f : 0.0f;
        if (inertia > 0.0001f) {
            float hbStep = (CTimer::ms_fTimeStep / 50.0f) / inertia;
            if (data.fHighBeamFactor < target) {
                data.fHighBeamFactor = std::min(target, data.fHighBeamFactor + hbStep);
            } else if (data.fHighBeamFactor > target) {
                data.fHighBeamFactor = std::max(target, data.fHighBeamFactor - hbStep);
            }
        } else {
            data.fHighBeamFactor = target;
        }
    }

    bool isAvailable = IsDummyAvailable(data, type);
    bool hasActiveDummy = RenderDummyElements(pVeh, data, type, data.fLightFactor[type], texture, sz, highlight, isDummyOk, materialsOnly);

    if ((!isAvailable || hasActiveDummy) && isDummyOk) {
        ModelInfoMgr::EnableMaterial(pVeh, type);
    }
}

static bool IsTrailerCompatibleLight(eMaterialType type) {
    switch (type) {
        case eMaterialType::TailLightLeft:
        case eMaterialType::TailLightRight:
        case eMaterialType::BrakeLightLeft:
        case eMaterialType::BrakeLightRight:
        case eMaterialType::ReverseLightLeft:
        case eMaterialType::ReverseLightRight:
        case eMaterialType::FogLightLeft:
        case eMaterialType::FogLightRight:
        case eMaterialType::SideLightLeft:
        case eMaterialType::SideLightRight:
        case eMaterialType::AllDayLight:
        case eMaterialType::DayLight:
        case eMaterialType::NightLight:
        case eMaterialType::IndicatorLightLeftFront:
        case eMaterialType::IndicatorLightRightFront:
        case eMaterialType::IndicatorLightLeftRear:
        case eMaterialType::IndicatorLightRightRear:
        case eMaterialType::IndicatorLightLeftMiddle:
        case eMaterialType::IndicatorLightRightMiddle:
        case eMaterialType::STTLightLeft:
        case eMaterialType::STTLightRight:
        case eMaterialType::NABrakeLightLeft:
        case eMaterialType::NABrakeLightRight:
            return true;
        default:
            return false;
    }
}

void LightManager::RenderLights(CVehicle* pControlVeh, CVehicle* pTowedVeh, VehLightData& data, eMaterialType type, bool isOn, const std::string& texture, float sz, bool highlight, bool isDummyOk, bool materialsOnly) {
    if (data.bLightStates[type]) {
        RenderLight(pControlVeh, data, type, isOn, texture, sz, highlight, isDummyOk, materialsOnly);
    }

    if (pControlVeh != pTowedVeh && IsTrailerCompatibleLight(type) && m_VehData.Get(pTowedVeh).bLightStates[type]) {
        auto towedDamage = LightDamageState::Get(pTowedVeh);
        bool isTowedOk = true;
        switch (type) {
            case eMaterialType::FogLightLeft:
                isTowedOk = towedDamage.isHeadlightLeftOk;
                break;
            case eMaterialType::FogLightRight:
                isTowedOk = towedDamage.isHeadlightRightOk;
                break;
            case eMaterialType::IndicatorLightLeftFront:
                isTowedOk = towedDamage.isFrontLeftOk;
                break;
            case eMaterialType::IndicatorLightRightFront:
                isTowedOk = towedDamage.isFrontRightOk;
                break;
            case eMaterialType::TailLightLeft:
            case eMaterialType::BrakeLightLeft:
            case eMaterialType::ReverseLightLeft:
            case eMaterialType::IndicatorLightLeftRear:
            case eMaterialType::STTLightLeft:
            case eMaterialType::NABrakeLightLeft:
                isTowedOk = towedDamage.isRearLeftOk;
                break;
            case eMaterialType::TailLightRight:
            case eMaterialType::BrakeLightRight:
            case eMaterialType::ReverseLightRight:
            case eMaterialType::IndicatorLightRightRear:
            case eMaterialType::STTLightRight:
            case eMaterialType::NABrakeLightRight:
                isTowedOk = towedDamage.isRearRightOk;
                break;
            case eMaterialType::SideLightLeft:
            case eMaterialType::IndicatorLightLeftMiddle:
                isTowedOk = towedDamage.isMiddleLeftOk;
                break;
            case eMaterialType::SideLightRight:
            case eMaterialType::IndicatorLightRightMiddle:
                isTowedOk = towedDamage.isMiddleRightOk;
                break;
            default:
                isTowedOk = true;
                break;
        }
        RenderLight(pTowedVeh, m_VehData.Get(pTowedVeh), type, isOn, texture, sz, highlight, isTowedOk, materialsOnly);
    }
}

bool LightManager::IsDummyAvailable(VehLightData& data, eMaterialType type) {
    if (type < 0 || type >= eMaterialType::TotalMaterial) return false;
    return !data.dummies[type].empty();
}

bool LightManager::IsDummyAvailable(VehLightData& data, std::initializer_list<eMaterialType> types) {
    for (eMaterialType type : types) {
        if (IsDummyAvailable(data, type)) return true;
    }
    return false;
}

bool LightManager::IsMaterialAvailable(CVehicle* pVeh, eMaterialType type) {
    return ModelInfoMgr::IsMaterialAvailable(pVeh, type);
}

bool LightManager::IsMaterialAvailable(CVehicle* pVeh, std::initializer_list<eMaterialType> types) {
    for (eMaterialType type : types) {
        if (IsMaterialAvailable(pVeh, type)) return true;
    }
    return false;
}

CVehicle* LightManager::GetAttachedTrailer(CVehicle* pVeh) {
    if (!pVeh || !pVeh->m_pTrailer || pVeh->m_pTrailer == pVeh) return nullptr;
    CVehicle* pTrailer = pVeh->m_pTrailer;
    if (pTrailer->m_nVehicleSubClass == VEHICLE_TRAILER || CModelInfo::IsTrailerModel(pTrailer->m_nModelIndex)) {
        return pTrailer;
    }
    return nullptr;
}

bool LightManager::IsIndicatorOn(CVehicle* pVeh) {
    if (!pVeh || pVeh->m_fHealth <= 0.0f || !BlinkerState::Get().bIndicatorsDelay) {
        return false;
    }
    if (pVeh->m_nVehicleSubClass != VEHICLE_AUTOMOBILE && pVeh->m_nVehicleSubClass != VEHICLE_MTRUCK &&
        pVeh->m_nVehicleSubClass != VEHICLE_BIKE && pVeh->m_nVehicleSubClass != VEHICLE_QUAD) {
        return false;
    }
    VehLightData& data = m_VehData.Get(pVeh);
    if (data.nIndicatorState == eIndicatorState::Off) {
        return false;
    }
    auto hasIndLights = [](CVehicle* target, VehLightData& targetData) {
        return IsMaterialAvailable(target, INDICATOR_LIGHTS_TYPE) ||
               IsDummyAvailable(targetData, INDICATOR_LIGHTS_TYPE) ||
               IsMaterialAvailable(target, {eMaterialType::STTLightLeft, eMaterialType::STTLightRight, eMaterialType::NABrakeLightLeft, eMaterialType::NABrakeLightRight}) ||
               IsDummyAvailable(targetData, {eMaterialType::STTLightLeft, eMaterialType::STTLightRight, eMaterialType::NABrakeLightLeft, eMaterialType::NABrakeLightRight});
    };
    CVehicle* pTrailer = GetAttachedTrailer(pVeh);
    return data.bUsingGlobalIndicators ||
           hasIndLights(pVeh, data) ||
           (pTrailer && hasIndLights(pTrailer, m_VehData.Get(pTrailer)));
}

void LightManager::ProcessPointLights(CVehicle *pVeh) {
    if (!LightsConfig::Get().gbLightPointLights || !ModelInfoMgr::IsReady(pVeh) || pVeh->m_fHealth <= 0.0f || pVeh->m_nVehicleSubClass == VEHICLE_BMX || pVeh->m_nVehicleSubClass == VEHICLE_TRAILER || CModelInfo::IsTrailerModel(pVeh->m_nModelIndex)) {
        return;
    }

    const float maxDist = gbProperShadersDetected ? 350.0f : 75.0f;
    if (MathUtil::DistanceSquared(pVeh->GetPosition(), TheCamera.GetPosition()) > (maxDist * maxDist)) {
        return;
    }

    VehLightData &data = m_VehData.Get(pVeh);

    if (LightsConfig::Get().bLightsRequireEngine && Util::IsEngineOff(pVeh)) {
        pVeh->bLightsOn = false;
        bool isAlarmActive = pVeh->m_nAlarmState != 0 && pVeh->m_nAlarmState != 0xFFFF;
        if (!isAlarmActive && data.nIndicatorState == eIndicatorState::Off) {
            return;
        }
    }

    CarUtil::SyncRwFrame(pVeh);

    for (const auto& comp : m_Components) {
        comp->ProcessPointLights(pVeh, data, pVeh, data);
    }

    if (CVehicle* pTrailer = GetAttachedTrailer(pVeh); pTrailer && pTrailer->m_pRwClump && ModelInfoMgr::IsReady(pTrailer) && pTrailer->m_fHealth > 0.0f) {
        CarUtil::SyncRwFrame(pTrailer);
        VehLightData& trailerData = m_VehData.Get(pTrailer);
        for (const auto& comp : m_Components) {
            comp->ProcessPointLights(pVeh, data, pTrailer, trailerData);
        }
    }
}

void LightManager::Reload(CVehicle* pVeh) {
    LightsConfig::Get().InitConfig();
    if (pVeh) {
        m_VehData.Get(pVeh).ClearDummies();
        DataMgr::Reload(pVeh->m_nModelIndex);
    }
}

bool LightManager::IsBraking(CVehicle* pVeh) {
    if (!pVeh || !pVeh->m_pDriver) {
        return false;
    }

    if (pVeh->m_fBreakPedal > 0.05f) {
        return true;
    }

    if (LightsConfig::Get().bPlayerIdleBrakeLights) {
        CPed* pPlayer = FindPlayerPed();
        if (pPlayer && pVeh->IsDriver(pPlayer)) {
            if (pVeh->m_nVehicleSubClass == VEHICLE_AUTOMOBILE || pVeh->m_nVehicleSubClass == VEHICLE_MTRUCK || 
                pVeh->m_nVehicleSubClass == VEHICLE_QUAD || pVeh->m_nVehicleSubClass == VEHICLE_BIKE) 
            {
                if (!CarUtil::IsEngineOff(pVeh) && pVeh->m_fHealth > 0.0f) {
                    if (pVeh->m_fGasPedal <= 0.05f && CarUtil::GetVehicleSpeed(pVeh) < 0.5f) {
                        return true;
                    }
                }
            }
        }
    }

    return false;
}

const char* LightManager::GetLightGroupKey(eMaterialType type) {
    switch (type) {
    case eMaterialType::HeadLightLeft:
    case eMaterialType::HeadLightRight:
    case eMaterialType::HighBeamLeft:
    case eMaterialType::HighBeamRight:
        return "headlights";
    case eMaterialType::TailLightLeft:
    case eMaterialType::TailLightRight:
    case eMaterialType::STTLightLeft:
    case eMaterialType::STTLightRight:
        return "taillights";
    case eMaterialType::BrakeLightLeft:
    case eMaterialType::BrakeLightRight:
    case eMaterialType::NABrakeLightLeft:
    case eMaterialType::NABrakeLightRight:
        return "brakelights";
    case eMaterialType::ReverseLightLeft:
    case eMaterialType::ReverseLightRight:
        return "reverselights";
    case eMaterialType::IndicatorLightLeftFront:
    case eMaterialType::IndicatorLightRightFront:
    case eMaterialType::IndicatorLightLeftRear:
    case eMaterialType::IndicatorLightRightRear:
    case eMaterialType::IndicatorLightLeftMiddle:
    case eMaterialType::IndicatorLightRightMiddle:
        return "indicators";
    case eMaterialType::FogLightLeft:
    case eMaterialType::FogLightRight:
        return "foglights";
    case eMaterialType::SideLightLeft:
    case eMaterialType::SideLightRight:
        return "sidelights";
    case eMaterialType::DayLight:
        return "daylights";
    case eMaterialType::NightLight:
        return "nightlights";
    case eMaterialType::AllDayLight:
        return "alldaylights";
    case eMaterialType::SpotLight:
        return "spotlights";
    case eMaterialType::StrobeLight:
        return "strobelights";
    case eMaterialType::EngineOnLed:
    case eMaterialType::EngineBrokenLed:
    case eMaterialType::FogLightLed:
    case eMaterialType::HighBeamLed:
    case eMaterialType::LowBeamLed:
    case eMaterialType::IndicatorLeftLed:
    case eMaterialType::IndicatorRightLed:
    case eMaterialType::SirenLed:
    case eMaterialType::BootOpenLed:
    case eMaterialType::BonnetOpenLed:
    case eMaterialType::DoorOpenLed:
    case eMaterialType::RoofOpenLed:
        return "leds";
    default:
        return nullptr;
    }
}

const char* LightManager::GetLightSpecificKey(eMaterialType type) {
    switch (type) {
    case eMaterialType::HeadLightLeft: return "headlight_l";
    case eMaterialType::HeadLightRight: return "headlight_r";
    case eMaterialType::HighBeamLeft: return "highbeam_l";
    case eMaterialType::HighBeamRight: return "highbeam_r";
    case eMaterialType::TailLightLeft: return "taillight_l";
    case eMaterialType::TailLightRight: return "taillight_r";
    case eMaterialType::STTLightLeft: return "sttlight_l";
    case eMaterialType::STTLightRight: return "sttlight_r";
    case eMaterialType::BrakeLightLeft:
    case eMaterialType::NABrakeLightLeft: return "brakelight_l";
    case eMaterialType::BrakeLightRight:
    case eMaterialType::NABrakeLightRight: return "brakelight_r";
    case eMaterialType::ReverseLightLeft: return "reverselight_l";
    case eMaterialType::ReverseLightRight: return "reverselight_r";
    case eMaterialType::IndicatorLightLeftFront: return "indicator_lf";
    case eMaterialType::IndicatorLightRightFront: return "indicator_rf";
    case eMaterialType::IndicatorLightLeftRear: return "indicator_lr";
    case eMaterialType::IndicatorLightRightRear: return "indicator_rr";
    case eMaterialType::IndicatorLightLeftMiddle: return "indicator_lm";
    case eMaterialType::IndicatorLightRightMiddle: return "indicator_rm";
    case eMaterialType::FogLightLeft: return "foglight_l";
    case eMaterialType::FogLightRight: return "foglight_r";
    case eMaterialType::SideLightLeft: return "sidelight_l";
    case eMaterialType::SideLightRight: return "sidelight_r";
    case eMaterialType::DayLight: return "daylight";
    case eMaterialType::NightLight: return "nightlight";
    case eMaterialType::AllDayLight: return "alldaylight";
    case eMaterialType::SpotLight: return "spotlight";
    case eMaterialType::StrobeLight: return "strobelight";
    case eMaterialType::EngineOnLed: return "engine_on";
    case eMaterialType::EngineBrokenLed: return "engine_broken";
    case eMaterialType::FogLightLed: return "fog_light";
    case eMaterialType::HighBeamLed: return "high_beam";
    case eMaterialType::LowBeamLed: return "low_beam";
    case eMaterialType::IndicatorLeftLed: return "indicator_left";
    case eMaterialType::IndicatorRightLed: return "indicator_right";
    case eMaterialType::SirenLed: return "siren";
    case eMaterialType::BootOpenLed: return "boot_open";
    case eMaterialType::BonnetOpenLed: return "bonnet_open";
    case eMaterialType::DoorOpenLed: return "door_open";
    case eMaterialType::RoofOpenLed: return "roof_open";
    default: return nullptr;
    }
}

float LightManager::GetLightInertia(CVehicle* pVeh, VehLightData& data, eMaterialType type) {
    if (type >= 0 && type < eMaterialType::TotalMaterial && !data.dummies[type].empty()) {
        float dInertia = data.dummies[type][0].GetRef().inertia;
        if (dInertia > 0.0f) return dInertia;
    }

    if (!pVeh) return 0.0f;
    auto& json = DataMgr::Get(pVeh->m_nModelIndex);
    if (!json.contains("lights")) return 0.0f;
    auto& lights = json["lights"];

    const char* specKey = GetLightSpecificKey(type);
    if (specKey && lights.contains(specKey) && lights[specKey].contains("inertia")) {
        return lights[specKey].value("inertia", 0.0f);
    }

    const char* grpKey = GetLightGroupKey(type);
    if (grpKey && lights.contains(grpKey) && lights[grpKey].contains("inertia")) {
        return lights[grpKey].value("inertia", 0.0f);
    }

    if ((type == eMaterialType::HeadLightLeft || type == eMaterialType::HeadLightRight) && lights.contains("headlight") && lights["headlight"].contains("inertia")) {
        return lights["headlight"].value("inertia", 0.0f);
    }
    if ((type == eMaterialType::TailLightLeft || type == eMaterialType::TailLightRight) && lights.contains("taillight") && lights["taillight"].contains("inertia")) {
        return lights["taillight"].value("inertia", 0.0f);
    }
    if (type == eMaterialType::BrakeLightLeft || type == eMaterialType::BrakeLightRight ||
        type == eMaterialType::NABrakeLightLeft || type == eMaterialType::NABrakeLightRight) {
        for (const char* k : {"brakelight", "breaklight", "breakl", "brakel"}) {
            if (lights.contains(k) && lights[k].contains("inertia")) return lights[k].value("inertia", 0.0f);
        }
    }
    if (type == eMaterialType::FogLightLeft || type == eMaterialType::FogLightRight) {
        for (const char* k : {"foglight", "fogl"}) {
            if (lights.contains(k) && lights[k].contains("inertia")) return lights[k].value("inertia", 0.0f);
        }
    }
    if (type == eMaterialType::ReverseLightLeft || type == eMaterialType::ReverseLightRight) {
        for (const char* k : {"reverselight", "reverse", "revl"}) {
            if (lights.contains(k) && lights[k].contains("inertia")) return lights[k].value("inertia", 0.0f);
        }
    }

    return lights.value("inertia", 0.0f);
}
static std::optional<CRGBA> Helper_ParseLightColor(const nlohmann::json& val, const nlohmann::json* pRoot = nullptr) {
    if (val.is_string()) {
        std::string str = val.get<std::string>();
        if (pRoot && pRoot->contains("colors") && (*pRoot)["colors"].contains(str)) {
            return Helper_ParseLightColor((*pRoot)["colors"][str], pRoot);
        }
        std::string hexStr = str;
        if (hexStr.length() >= 6) {
            if (hexStr[0] == '#') hexStr = hexStr.substr(1);
            else if (hexStr.rfind("0x", 0) == 0 || hexStr.rfind("0X", 0) == 0) hexStr = hexStr.substr(2);
            if (hexStr.length() == 6 || hexStr.length() == 8) {
                unsigned int hexVal = 0;
                std::stringstream ss;
                ss << std::hex << hexStr;
                if (ss >> hexVal) {
                    if (hexStr.length() == 6) {
                        return CRGBA((hexVal >> 16) & 0xFF, (hexVal >> 8) & 0xFF, hexVal & 0xFF, 255);
                    } else {
                        return CRGBA((hexVal >> 24) & 0xFF, (hexVal >> 16) & 0xFF, (hexVal >> 8) & 0xFF, hexVal & 0xFF);
                    }
                }
            }
        }
        return std::nullopt;
    }
    if (val.is_object()) {
        uint8_t r = val.value("red", val.value("r", 255));
        uint8_t g = val.value("green", val.value("g", 255));
        uint8_t b = val.value("blue", val.value("b", 255));
        uint8_t a = val.value("alpha", val.value("a", 255));
        return CRGBA(r, g, b, a);
    }
    if (val.is_array() && val.size() >= 3) {
        return CRGBA(val[0].get<uint8_t>(), val[1].get<uint8_t>(), val[2].get<uint8_t>(),
                     val.size() >= 4 ? val[3].get<uint8_t>() : 255);
    }
    return std::nullopt;
}

std::optional<CRGBA> LightManager::ParseColor(const nlohmann::json& val, const nlohmann::json* pRoot) {
    return Helper_ParseLightColor(val, pRoot);
}

std::optional<CRGBA> LightManager::GetBulbColorPreset(std::string_view bulb) {
    if (bulb == "default" || bulb == "hid" || bulb == "xenon") {
        return CRGBA(255, 242, 225, 255);
    }
    if (bulb == "halogen" || bulb == "warm") {
        return CRGBA(255, 205, 135, 255);
    }
    if (bulb == "led" || bulb == "cool") {
        return CRGBA(215, 230, 255, 255);
    }
    return std::nullopt;
}

static std::optional<CRGBA> GetJsonMaterialOnColor(const nlohmann::json& lights, const char* key, const nlohmann::json* pRoot = nullptr, bool isHeadlight = false) {
    if (!key || !lights.contains(key)) return std::nullopt;
    const auto& sec = lights[key];
    const auto* pCol = sec.contains("material") && sec["material"].contains("color") ? &sec["material"]["color"]
                     : nullptr;
    if (pCol) {
        return LightManager::ParseColor(*pCol, pRoot);
    }
    if (isHeadlight) {
        if (sec.contains("bulb") && sec["bulb"].is_string()) {
            return LightManager::GetBulbColorPreset(sec["bulb"].get<std::string>());
        }
        if (sec.contains("preset") && sec["preset"].is_string()) {
            return LightManager::GetBulbColorPreset(sec["preset"].get<std::string>());
        }
    }
    return std::nullopt;
}

static std::optional<CRGBA> GetJsonOffColor(const nlohmann::json& lights, const char* key, const nlohmann::json* pRoot = nullptr) {
    if (!key || !lights.contains(key)) return std::nullopt;
    const auto& sec = lights[key];
    const auto* pSec = sec.contains("material") && sec["material"].contains("color_off") ? &sec["material"]["color_off"]
                     : nullptr;
    if (pSec) {
        return Helper_ParseLightColor(*pSec, pRoot);
    }
    return std::nullopt;
}

MatStateColor LightManager::GetMaterialColor(CVehicle* pVeh, eMaterialType type) {
    if (type < 0 || type >= eMaterialType::TotalMaterial || !pVeh) {
        return MatStateColor{DEFAULT_MAT_COL, DEFAULT_MAT_COL};
    }

    std::optional<CRGBA> onCol;
    std::optional<CRGBA> offCol;

    auto& json = DataMgr::Get(pVeh->m_nModelIndex);
    const char* specKey = GetLightSpecificKey(type);
    const char* grpKey = GetLightGroupKey(type);
    bool isHeadlight = (type == eMaterialType::HeadLightLeft || type == eMaterialType::HeadLightRight ||
                        type == eMaterialType::HighBeamLeft || type == eMaterialType::HighBeamRight);

    auto checkSec = [&](const nlohmann::json& container, const char* k) {
        if (!k || !container.contains(k)) return;
        if (!onCol) onCol = GetJsonMaterialOnColor(container, k, &json, isHeadlight);
        if (!offCol) offCol = GetJsonOffColor(container, k, &json);
    };

    if (json.contains("lights")) {
        const auto& lights = json["lights"];
        if (specKey) checkSec(lights, specKey);
        if (type == eMaterialType::FogLightLeft) { checkSec(lights, "fogl_l"); checkSec(lights, "foglight_l"); }
        if (type == eMaterialType::FogLightRight) { checkSec(lights, "fogl_r"); checkSec(lights, "foglight_r"); }
        if (type == eMaterialType::FogLightLeft || type == eMaterialType::FogLightRight) {
            checkSec(lights, "foglight"); checkSec(lights, "fogl");
        }
        if (type == eMaterialType::ReverseLightLeft) { checkSec(lights, "revl_l"); checkSec(lights, "rev_l"); checkSec(lights, "reverselight_l"); }
        if (type == eMaterialType::ReverseLightRight) { checkSec(lights, "revl_r"); checkSec(lights, "rev_r"); checkSec(lights, "reverselight_r"); }
        if (type == eMaterialType::ReverseLightLeft || type == eMaterialType::ReverseLightRight) {
            checkSec(lights, "reverselight"); checkSec(lights, "reverse"); checkSec(lights, "revl");
        }
        if (type == eMaterialType::BrakeLightLeft || type == eMaterialType::NABrakeLightLeft) {
            checkSec(lights, "breakl_l"); checkSec(lights, "brakel_l");
        }
        if (type == eMaterialType::BrakeLightRight || type == eMaterialType::NABrakeLightRight) {
            checkSec(lights, "breakl_r"); checkSec(lights, "brakel_r");
        }
        if (type == eMaterialType::BrakeLightLeft || type == eMaterialType::BrakeLightRight ||
            type == eMaterialType::NABrakeLightLeft || type == eMaterialType::NABrakeLightRight) {
            for (const char* k : {"brakelight", "breaklight", "breakl", "brakel"}) checkSec(lights, k);
        }
        if (type == eMaterialType::HighBeamLeft || type == eMaterialType::HighBeamRight) {
            checkSec(lights, "highbeam");
        }
        if (type == eMaterialType::HeadLightLeft || type == eMaterialType::HeadLightRight) {
            checkSec(lights, "headlight");
        }
        if (type == eMaterialType::TailLightLeft || type == eMaterialType::TailLightRight) {
            checkSec(lights, "taillight");
        }
        if (type == eMaterialType::SpotLight) { checkSec(lights, "spotlights"); checkSec(lights, "spot_light"); }
        if (type == eMaterialType::StrobeLight) { checkSec(lights, "strobes"); checkSec(lights, "strobe"); checkSec(lights, "strobe_light"); }
        if (grpKey) checkSec(lights, grpKey);
    }

    if (json.contains("leds") && specKey) {
        checkSec(json["leds"], specKey);
        if (grpKey) checkSec(json["leds"], grpKey);
    }

    CRGBA defaultOnCol = DEFAULT_MAT_COL;
    if (isHeadlight || type == eMaterialType::FogLightLeft || type == eMaterialType::FogLightRight) {
        defaultOnCol = CRGBA(255, 242, 225, 255);
    } else if (type == eMaterialType::ReverseLightLeft || type == eMaterialType::ReverseLightRight) {
        defaultOnCol = CRGBA(255, 245, 225, 255);
    }

    if (onCol || offCol) {
        return MatStateColor{onCol.value_or(defaultOnCol), offCol.value_or(DEFAULT_MAT_COL)};
    }

    return MatStateColor{defaultOnCol, DEFAULT_MAT_COL};
}

