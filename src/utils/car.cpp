#include "pch.h"
#include "car.h"
#include "mathutil.h"
#include "frame.h"
#include "enums/lightoverride.h"
#include "features/core/dummyconfig.h"
#include "features/lights/data.h"
#include "util.h"
#include <CModelInfo.h>
#include <CVehicleModelInfo.h>
#include <CClumpModelInfo.h>
#include <CColModel.h>
#include <CBike.h>
#include <CAutomobile.h>
#include <CVisibilityPlugins.h>
#include <array>
#include <span>
#include <cmath>
#include <algorithm>

static constexpr bool HasAutomobileDamage(const CVehicle *pVeh) noexcept {
    if (!pVeh) return false;
    switch (pVeh->m_nVehicleSubClass) {
        case VEHICLE_AUTOMOBILE:
        case VEHICLE_MTRUCK:
        case VEHICLE_QUAD:
        case VEHICLE_HELI:
        case VEHICLE_PLANE:
        case VEHICLE_TRAILER:
            return true;
        default:
            return false;
    }
}

static constexpr int GetCarNodeIndexForDoor(eDoors doorID) noexcept {
    switch (doorID) {
        case eDoors::BONNET:           return eCarNodes::CAR_BONNET;
        case eDoors::BOOT:             return eCarNodes::CAR_BOOT;
        case eDoors::DOOR_FRONT_LEFT:  return eCarNodes::CAR_DOOR_LF;
        case eDoors::DOOR_FRONT_RIGHT: return eCarNodes::CAR_DOOR_RF;
        case eDoors::DOOR_REAR_LEFT:   return eCarNodes::CAR_DOOR_LR;
        case eDoors::DOOR_REAR_RIGHT:  return eCarNodes::CAR_DOOR_RR;
        default:                       return -1;
    }
}

static void ScanDoorDamageFlags(RwFrame *pFrame, DoorDamageState &state) {
    if (!pFrame) return;
    RwFrameForAllObjects(pFrame, [](RwObject *obj, void *data) -> RwObject * {
        if (RwObjectGetType(obj) == rpATOMIC) {
            auto flags = static_cast<uint16_t>(CVisibilityPlugins::GetUserValue(reinterpret_cast<RpAtomic *>(obj)));
            auto *s = static_cast<DoorDamageState *>(data);
            if (flags & 0x1) s->hasOk = true;  // ATOMIC_OK
            if (flags & 0x2) s->hasDam = true; // ATOMIC_DAMAGED
        }
        return obj;
    }, &state);
    for (RwFrame *child = pFrame->child; child; child = child->next) {
        ScanDoorDamageFlags(child, state);
    }
}

bool CarUtil::IsLightsForcedOn(CVehicle *pVeh)
{
    return pVeh->m_nOverrideLights == eLightOverride::ForceLightsOn;
}

bool CarUtil::IsLightsForcedOff(CVehicle *pVeh)
{
    return CVehicle::ms_forceVehicleLightsOff || pVeh->m_nOverrideLights == eLightOverride::ForceLightsOff;
}

bool CarUtil::AreLightsOn(CVehicle *pVeh)
{
    if (!pVeh) return false;
    if (IsLightsForcedOff(pVeh)) return false;
    if (LightsConfig::Get().bLightsRequireEngine && IsEngineOff(pVeh)) {
        return false;
    }
    return pVeh->bLightsOn || IsLightsForcedOn(pVeh) || (Util::IsNightTime() && !IsEngineOff(pVeh));
}

bool CarUtil::IsEngineOff(CVehicle *pVeh) {
    return !pVeh->bEngineOn || pVeh->bEngineBroken;
}

float CarUtil::GetVehicleSpeed(CVehicle *pVeh)
{
    return pVeh->m_vecMoveSpeed.Magnitude2D() * 50.0f;
}

float CarUtil::GetVehicleSpeedRealistic(CVehicle *vehicle)
{
    float wheelSpeed = 0.0;
    CVehicleModelInfo *vehicleModelInfo = (CVehicleModelInfo *)GetSafeModelInfo(vehicle->m_nModelIndex);
    if (!vehicleModelInfo) return vehicle->m_vecMoveSpeed.Magnitude() * 50.0f;
    if (vehicle->m_nVehicleSubClass == VEHICLE_BIKE || vehicle->m_nVehicleSubClass == VEHICLE_BMX)
    {
        CBike *bike = (CBike *)vehicle;
        wheelSpeed = ((bike->m_aWheelAngularVelocity[0] * vehicleModelInfo->m_fWheelSizeFront) +
                      (bike->m_aWheelAngularVelocity[1] * vehicleModelInfo->m_fWheelSizeRear)) /
                     2.0f;
    }
    else if (vehicle->m_nVehicleSubClass == VEHICLE_AUTOMOBILE || vehicle->m_nVehicleSubClass == VEHICLE_MTRUCK || vehicle->m_nVehicleSubClass == VEHICLE_QUAD)
    {
        CAutomobile *automobile = (CAutomobile *)vehicle;
        wheelSpeed = ((automobile->m_fWheelSpeed[0] + automobile->m_fWheelSpeed[1] * vehicleModelInfo->m_fWheelSizeFront) +
                      (automobile->m_fWheelSpeed[2] + automobile->m_fWheelSpeed[3] * vehicleModelInfo->m_fWheelSizeRear)) /
                     4.0f;
    }
    else
    {
        return (CarUtil::GetVehicleSpeed(vehicle)) * 3.6f;
    }
    wheelSpeed /= 2.45f;
    wheelSpeed *= -186.0f;

    return wheelSpeed;
}

bool CarUtil::IsLightDamaged(CVehicle *pVeh, eLights light) {
    if (!pVeh || pVeh->m_nVehicleSubClass != VEHICLE_AUTOMOBILE) {
        return false;
    }
    CAutomobile *pAutoMobile = static_cast<CAutomobile*>(pVeh);
    if (!pAutoMobile) {
        return false;
    }

    return pAutoMobile->m_damageManager.GetLightStatus(light);
}

bool CarUtil::IsDoorDamaged(CVehicle *pVeh, eDoors door) {
    if (!pVeh || pVeh->m_nVehicleSubClass != VEHICLE_AUTOMOBILE) {
        return false;
    }
    CAutomobile *pAutoMobile = static_cast<CAutomobile*>(pVeh);
    if (!pAutoMobile) {
        return false;
    }

    return pAutoMobile->m_damageManager.GetDoorStatus(door);
}

static constexpr uint32_t GetDoorComponentFlags(eDoors doorID) noexcept {
    switch (doorID) {
        case eDoors::DOOR_FRONT_RIGHT: return 0x0000D052u;
        case eDoors::DOOR_REAR_RIGHT:  return 0x0000B152u;
        case eDoors::DOOR_FRONT_LEFT:  return 0x0000D032u;
        case eDoors::DOOR_REAR_LEFT:   return 0x0000B132u;
        case eDoors::BONNET:           return 0x00000002u;
        case eDoors::BOOT:             return 0x00008102u;
        default:                       return 0u;
    }
}

static void ApplyDoorComponentFlags(CVehicleModelInfo *pInfo, RwFrame *pFrame, uint32_t flags) {
    if (!pInfo || !pFrame || flags == 0) return;

    pInfo->SetVehicleComponentFlags(pFrame, flags);
    for (RwFrame *child = pFrame->child; child; child = child->next) {
        ApplyDoorComponentFlags(pInfo, child, flags);
    }
}

static constexpr std::array<std::string_view, 4> kFrontRightDoorPrefixes = { "x_rd_rf", "x_sd_rf", "dvan_r", "dmbus_r" };
static constexpr std::array<std::string_view, 2> kRearRightDoorPrefixes  = { "x_rd_rr", "x_sd_rr" };
static constexpr std::array<std::string_view, 4> kFrontLeftDoorPrefixes  = { "x_rd_lf", "x_sd_lf", "dvan_l", "dmbus_l" };
static constexpr std::array<std::string_view, 2> kRearLeftDoorPrefixes   = { "x_rd_lr", "x_sd_lr" };

static constexpr std::span<const std::string_view> GetAnimatedDoorPrefixes(unsigned char componentId) noexcept {
    switch (componentId) {
        case eCarNodes::CAR_DOOR_RF: return kFrontRightDoorPrefixes;
        case eCarNodes::CAR_DOOR_RR: return kRearRightDoorPrefixes;
        case eCarNodes::CAR_DOOR_LF: return kFrontLeftDoorPrefixes;
        case eCarNodes::CAR_DOOR_LR: return kRearLeftDoorPrefixes;
        default:                     return {};
    }
}

static constexpr uintptr_t ATOMIC_DONT_RENDER_ALPHA_FLAG = 0x1000u;

static void ApplyWindowFlagRecursive(RwFrame *pFrame, RwObject *(*cb)(RwObject *, void *)) {
    if (!pFrame) return;

    RwFrameForAllObjects(pFrame, cb, reinterpret_cast<void *>(ATOMIC_DONT_RENDER_ALPHA_FLAG));
    for (RwFrame *child = pFrame->child; child; child = child->next) {
        ApplyWindowFlagRecursive(child, cb);
    }
}

static void SyncAnimatedDoorWindows(RwFrame *pFrame, std::span<const std::string_view> prefixes, RwObject *(*cb)(RwObject *, void *)) {
    if (!pFrame) return;

    const std::string_view name = GetSafeFrameNodeName(pFrame);
    for (const std::string_view prefix : prefixes) {
        if (name.starts_with(prefix)) {
            ApplyWindowFlagRecursive(pFrame, cb);
            return;
        }
    }

    for (RwFrame *child = pFrame->child; child; child = child->next) {
        SyncAnimatedDoorWindows(child, prefixes, cb);
    }
}

static void UpdateDoorWindowFlag(CVehicle *pVeh, unsigned char componentId, RwObject *(*cb)(RwObject *, void *)) {
    if (!pVeh || !pVeh->m_pRwClump) return;

    if (RwFrame *nativeFrame = CClumpModelInfo::GetFrameFromId(pVeh->m_pRwClump, componentId)) {
        RwFrameForAllObjects(nativeFrame, cb, reinterpret_cast<void *>(ATOMIC_DONT_RENDER_ALPHA_FLAG));
    }

    if (const auto prefixes = GetAnimatedDoorPrefixes(componentId); !prefixes.empty()) {
        SyncAnimatedDoorWindows(RpClumpGetFrame(pVeh->m_pRwClump), prefixes, cb);
    }
}

static void __fastcall hkSetWindowOpenFlag(CVehicle *pVeh, void *, unsigned char componentId) {
    UpdateDoorWindowFlag(pVeh, componentId, CVehicleModelInfo::SetAtomicFlagCB);
}

static void __fastcall hkClearWindowOpenFlag(CVehicle *pVeh, void *, unsigned char componentId) {
    UpdateDoorWindowFlag(pVeh, componentId, CVehicleModelInfo::ClearAtomicFlagCB);
}

void CarUtil::InitDoorWindowHooks() {
    static bool s_initialized = false;
    if (s_initialized) return;
    s_initialized = true;

    Events::initGameEvent += []() {
        // Native CVehicle::SetWindowOpenFlag / ClearWindowOpenFlag only toggle ATOMIC_DONT_RENDER_ALPHA
        // on CClumpModelInfo::GetFrameFromId (empty vanilla door dummies on x_rd_*/x_sd_* models).
        injector::MakeJMP(0x6D3080, hkSetWindowOpenFlag, true);
        injector::MakeJMP(0x6D30B0, hkClearWindowOpenFlag, true);
    };
}

void CarUtil::InitDoorDamageState(CVehicle *pVeh, RwFrame *pFrame, eDoors doorID, DoorDamageState &state) {
    state = {};
    if (!pVeh || !pFrame) return;

    ScanDoorDamageFlags(pFrame, state);

    if (pVeh->m_nVehicleSubClass != VEHICLE_AUTOMOBILE &&
        pVeh->m_nVehicleSubClass != VEHICLE_MTRUCK &&
        pVeh->m_nVehicleSubClass != VEHICLE_QUAD &&
        pVeh->m_nVehicleSubClass != VEHICLE_TRAILER) {
        return;
    }

    int nodeIdx = GetCarNodeIndexForDoor(doorID);
    if (nodeIdx < 0) return;

    if (auto *pInfo = static_cast<CVehicleModelInfo *>(GetSafeModelInfo(pVeh->m_nModelIndex))) {
        // Native PreprocessHierarchy only tags components inside vanilla door_*_dummy nodes,
        // leaving animated x_rd_*/x_sd_* doors without alpha-sorting flags (causing Z-order loss behind windows).
        ApplyDoorComponentFlags(pInfo, pFrame, GetDoorComponentFlags(doorID));

        // Moving _ok/_dam out of native door dummies prevents PreprocessHierarchy from marking the door damageable.
        if (state.hasOk && state.hasDam && pInfo->m_pVehicleStruct) {
            pInfo->m_pVehicleStruct->m_nMaskComponentsDamagable |= (1u << nodeIdx);
        }
    }
}

void CarUtil::SyncDoorDamageVisibility(CVehicle *pVeh, RwFrame *pFrame, eDoors doorID, DoorDamageState &state) {
    if (!pVeh || !pFrame || (!state.hasOk && !state.hasDam) || !HasAutomobileDamage(pVeh)) return;

    uint8_t status = static_cast<uint8_t>(static_cast<CAutomobile *>(pVeh)->m_damageManager.GetDoorStatus(doorID));
    if (status == state.prevStatus) return;
    state.prevStatus = status;

    uint32_t targetVisibility = 0; // ATOMIC_NONE
    if (status == eDamageState::DAMSTATE_OK || status == eDamageState::DAMSTATE_OPENED) {
        targetVisibility = state.hasOk ? 1u : 0u; // ATOMIC_OK
    } else if (status == eDamageState::DAMSTATE_DAMAGED || status == eDamageState::DAMSTATE_OPENED_DAMAGED) {
        // Keep intact mesh visible on vehicles that move _ok without a _dam counterpart.
        targetVisibility = state.hasDam ? 2u : (state.hasOk ? 1u : 0u);
    }

    pVeh->SetComponentVisibility(pFrame, targetVisibility);
}

bool CarUtil::IsPanelDamaged(CVehicle *pVeh, ePanels panel) {
    if (!pVeh || pVeh->m_nVehicleSubClass != VEHICLE_AUTOMOBILE) {
        return false;
    }
    CAutomobile *pAutoMobile = static_cast<CAutomobile*>(pVeh);
    if (!pAutoMobile) {
        return false;
    }

    return pAutoMobile->m_damageManager.GetPanelStatus(panel);
}

bool CarUtil::IsFrameDamaged(CVehicle *pVeh, RwFrame *frame) {
    if (!pVeh || !frame || pVeh->m_nVehicleSubClass != VEHICLE_AUTOMOBILE) {
        return false;
    }

    RwFrame *current = frame;
    while (current) {
        const char *name = GetFrameNodeName(current);
        if (name) {
            std::string_view sName(name);
            if (sName.starts_with("bump_front") || sName.starts_with("bump_f")) {
                return CarUtil::IsPanelDamaged(pVeh, ePanels::BUMP_FRONT);
            }
            if (sName.starts_with("bump_rear") || sName.starts_with("bump_r")) {
                return CarUtil::IsPanelDamaged(pVeh, ePanels::BUMP_REAR);
            }
            if (sName.starts_with("wing_lf")) {
                return CarUtil::IsPanelDamaged(pVeh, ePanels::WING_FRONT_LEFT);
            }
            if (sName.starts_with("wing_rf")) {
                return CarUtil::IsPanelDamaged(pVeh, ePanels::WING_FRONT_RIGHT);
            }
            if (sName.starts_with("wing_lr")) {
                return CarUtil::IsPanelDamaged(pVeh, ePanels::WING_REAR_LEFT);
            }
            if (sName.starts_with("wing_rr")) {
                return CarUtil::IsPanelDamaged(pVeh, ePanels::WING_REAR_RIGHT);
            }
            if (sName.starts_with("bonnet")) {
                return CarUtil::IsDoorDamaged(pVeh, eDoors::BONNET);
            }
            if (sName.starts_with("boot")) {
                return CarUtil::IsDoorDamaged(pVeh, eDoors::BOOT);
            }
            if (sName.starts_with("windscreen")) {
                return CarUtil::IsPanelDamaged(pVeh, ePanels::WINDSCREEN);
            }
            if (sName.starts_with("door_lf")) {
                return CarUtil::IsDoorDamaged(pVeh, eDoors::DOOR_FRONT_LEFT);
            }
            if (sName.starts_with("door_rf")) {
                return CarUtil::IsDoorDamaged(pVeh, eDoors::DOOR_FRONT_RIGHT);
            }
            if (sName.starts_with("door_lr")) {
                return CarUtil::IsDoorDamaged(pVeh, eDoors::DOOR_REAR_LEFT);
            }
            if (sName.starts_with("door_rr")) {
                return CarUtil::IsDoorDamaged(pVeh, eDoors::DOOR_REAR_RIGHT);
            }
            if (sName.starts_with("chassis") || sName == "Root") {
                break;
            }
        }
        current = RwFrameGetParent(current);
    }
    return false;
}

bool CarUtil::IsDummyDamaged(CVehicle *pVeh, const DummyConfig &c) {
    if (!pVeh || pVeh->m_nVehicleSubClass != VEHICLE_AUTOMOBILE) {
        return false;
    }
    if (c.damagePanel != -1) {
        return IsPanelDamaged(pVeh, static_cast<ePanels>(c.damagePanel));
    }
    if (c.damageDoor != -1) {
        return IsDoorDamaged(pVeh, static_cast<eDoors>(c.damageDoor));
    }
    return false;
}

float CarUtil::GetVehiclePitch(CVehicle *pVeh) {
    if (!pVeh || !pVeh->m_matrix) {
        return 0.0f;
    }

    CVector forward = pVeh->m_matrix->at;
    forward.Normalize();

    float pitchRad = asinf(forward.y);
    return pitchRad * 57.2957795f;
}

bool CarUtil::IsVehicleDoingWheelie(CVehicle *pVeh) {
    return pVeh && pVeh->m_nVehicleSubClass == VEHICLE_BIKE && CarUtil::GetVehiclePitch(pVeh) > 45.0f;
}

static float mx1, my1, mz1;
static float mx2, my2, mz2;

CVector CarUtil::UpdateRelativeToBoundingBox(CVehicle *pVeh, eDummyPos dummyPos, CVector shdwPos, CVector up, CVector right) {
    CVehicleModelInfo* pInfo = (CVehicleModelInfo*)GetSafeModelInfo(pVeh->m_nModelIndex);
    if (!pInfo || !pInfo->m_pColModel) return shdwPos;
    CVector min = pInfo->m_pColModel->m_boundBox.m_vecMin + CVector(mx1, my1, mz1);
    CVector max = pInfo->m_pColModel->m_boundBox.m_vecMax + CVector(mx2, my2, mz2);

    shdwPos += (min + max) * 0.5f;
    CVector corner1 = shdwPos + up + right;
    CVector corner2 = shdwPos + up - right;
    CVector corner3 = shdwPos - up + right;
    CVector corner4 = shdwPos - up - right;

    CVector minVec;
    minVec.x = std::min({ corner1.x, corner2.x, corner3.x, corner4.x });
    minVec.y = std::min({ corner1.y, corner2.y, corner3.y, corner4.y });
    minVec.z = std::min({ corner1.z, corner2.z, corner3.z, corner4.z });

    CVector maxVec;
    maxVec.x = std::max({ corner1.x, corner2.x, corner3.x, corner4.x });
    maxVec.y = std::max({ corner1.y, corner2.y, corner3.y, corner4.y });
    maxVec.z = std::max({ corner1.z, corner2.z, corner3.z, corner4.z });

    if (dummyPos == eDummyPos::Front) {
        minVec.y = std::max(minVec.y, max.y);
    }
    else if (dummyPos == eDummyPos::Rear) {
        maxVec.y = std::min(maxVec.y, min.y);
    } 

    shdwPos = (maxVec + minVec) * 0.5f;
    shdwPos -= (min + max) * 0.5f;
    return shdwPos;
}
