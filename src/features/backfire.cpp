#include "pch.h"
#include "defines.h"
#include "backfire.h"
#include "utils/audiomgr.h"
#include "enums/vehdummy.h"
#include "ModelExtrasAPI.h"
#include <FxManager_c.h>
#include <CGeneral.h>
#include <CAutomobile.h>
#include <CBike.h>
#include <vector>
#include <algorithm>

namespace
{
std::vector<int> s_ValidModels;
bool s_bOnlySelected = true;

inline float GetThrottle(CVehicle *pVeh)
{
    if (pVeh->m_nVehicleSubClass == VEHICLE_AUTOMOBILE)
    {
        return static_cast<CAutomobile *>(pVeh)->m_fGasPedalAudioRevs;
    }
    if (pVeh->m_nVehicleSubClass == VEHICLE_BIKE)
    {
        return static_cast<CBike *>(pVeh)->m_fGasPedalAudioRevs;
    }
    return std::abs(pVeh->m_fGasPedal);
}

inline CVector WorldDirToLocal(const RwMatrix &mat, const CVector &vec)
{
    return CVector(
        vec.x * mat.right.x + vec.y * mat.right.y + vec.z * mat.right.z,
        vec.x * mat.up.x    + vec.y * mat.up.y    + vec.z * mat.up.z,
        vec.x * mat.at.x    + vec.y * mat.at.y    + vec.z * mat.at.z
    );
}

inline RwMatrix BuildExhaustMatrix(const CVector &localPos, CVector localDir, CVector refAt)
{
    RwMatrix mat{};
    RwMatrixSetIdentity(&mat);

    if (localDir.MagnitudeSqr() < 1e-6f)
    {
        localDir = CVector(0.0f, -1.0f, 0.0f);
    }
    else
    {
        localDir.Normalize();
    }

    // Build right = normalize(up x refAt) using a fallback reference when nearly collinear
    CVector rightVec = CVector::Cross(localDir, refAt);
    if (rightVec.MagnitudeSqr() < 1e-6f)
    {
        CVector fallbackRef = (std::abs(localDir.z) < 0.9f) ? CVector(0.0f, 0.0f, 1.0f) : CVector(1.0f, 0.0f, 0.0f);
        rightVec = CVector::Cross(localDir, fallbackRef);
    }
    rightVec.Normalize();
    CVector atVec = CVector::Cross(rightVec, localDir);

    mat.right = { rightVec.x, rightVec.y, rightVec.z };
    mat.up    = { localDir.x, localDir.y, localDir.z };
    mat.at    = { atVec.x,    atVec.y,    atVec.z };
    mat.pos   = { localPos.x, localPos.y, localPos.z };
    RwMatrixUpdate(&mat);
    return mat;
}
}

void BackFireEffect::BackFireSingle(CVehicle *pVeh, bool bPlaySound, bool bHighIntensity)
{
    if (!pVeh || !pVeh->m_pRwClump || !CBaseFeature::IsEnabled(eFeatureMatrix::BackfireEffect)) return;

    RwFrame *pRootFrame = RpClumpGetFrame(pVeh->m_pRwClump);
    RwMatrix *pVehMat = pRootFrame ? RwFrameGetLTM(pRootFrame) : nullptr;
    if (!pVehMat) return;

    std::vector<RwMatrix> exhaustMatrices;
    CVector soundPos(0.0f, -2.0f, 0.0f);

    size_t customCount = ME_GetExhaustCount(pVeh);
    if (customCount > 0)
    {
        CVector soundAccum(0.0f, 0.0f, 0.0f);
        size_t validCount = 0;
        for (size_t i = 0; i < customCount; i++)
        {
            const ME_ExhaustInfo &info = ME_GetExhaustData(pVeh, static_cast<int>(i));
            if (info.pFrame)
            {
                RwMatrix *pDummyLtm = RwFrameGetLTM(info.pFrame);
                if (!pDummyLtm) continue;

                CVector diff(pDummyLtm->pos.x - pVehMat->pos.x, pDummyLtm->pos.y - pVehMat->pos.y, pDummyLtm->pos.z - pVehMat->pos.z);
                CVector localPos = WorldDirToLocal(*pVehMat, diff);
                // x_exhaust dummy +up already points outward along the exhaust exit direction (gunflash emits along +Y)
                CVector localDir = WorldDirToLocal(*pVehMat, CVector(pDummyLtm->up.x, pDummyLtm->up.y, pDummyLtm->up.z));
                CVector localAt  = WorldDirToLocal(*pVehMat, CVector(pDummyLtm->at.x, pDummyLtm->at.y, pDummyLtm->at.z));

                exhaustMatrices.push_back(BuildExhaustMatrix(localPos, localDir, localAt));
                soundAccum += localPos;
                validCount++;
            }
        }
        if (validCount > 0)
        {
            soundPos = soundAccum / static_cast<float>(validCount);
        }
    }
    else
    {
        CVehicleModelInfo *pInfo = static_cast<CVehicleModelInfo *>(GetSafeModelInfo(pVeh->m_nModelIndex));
        if (pInfo && pInfo->m_pVehicleStruct)
        {
            const CVector defaultDir(0.0f, -1.0f, 0.0f);
            const CVector defaultAt(0.0f, 0.0f, 1.0f);
            CVector dummyPos = pInfo->m_pVehicleStruct->m_avDummyPos[eVehicleDummies::EXHAUST];
            bool isDouble = false;
            int extra0 = pVeh->m_anExtras[0];

            // Motorcycle dual-exhaust extra variations
            if (pVeh->m_nModelIndex == MODEL_FCR900 && extra0 == 1)
            {
                isDouble = true;
            }
            else if (pVeh->m_nModelIndex == MODEL_BF400 && extra0 == 2)
            {
                isDouble = true;
            }
            else if (pVeh->m_pHandlingData)
            {
                isDouble = pVeh->m_pHandlingData->m_bDoubleExhaust;
            }

            // NRG-500 asymmetric dual exhaust using dummy 6 (EXHAUST) + dummy 11 (EXHAUST_SECONDARY)
            if (pVeh->m_nModelIndex == MODEL_NRG500 && (extra0 == 0 || extra0 == 1))
            {
                CVector secDummyPos = pInfo->m_pVehicleStruct->m_avDummyPos[eVehicleDummies::EXHAUST_SECONDARY];
                exhaustMatrices.push_back(BuildExhaustMatrix(dummyPos, defaultDir, defaultAt));
                exhaustMatrices.push_back(BuildExhaustMatrix(secDummyPos, defaultDir, defaultAt));
                soundPos = (dummyPos + secDummyPos) * 0.5f;
            }
            else
            {
                exhaustMatrices.push_back(BuildExhaustMatrix(dummyPos, defaultDir, defaultAt));
                if (isDouble)
                {
                    exhaustMatrices.push_back(BuildExhaustMatrix(CVector(-dummyPos.x, dummyPos.y, dummyPos.z), defaultDir, defaultAt));
                    soundPos = CVector(0.0f, dummyPos.y, dummyPos.z);
                }
                else
                {
                    soundPos = dummyPos;
                }
            }
        }
    }

    if (exhaustMatrices.empty()) return;

    // Use pRootFrame->modelling (synced by CWorld::Process before g_fx.Update) instead of
    // ltm which stays 1 frame behind, and avoid SetLocalParticles(true) because GTA SA does
    // not transform particle velocity in local mode for velocity-aligned gunflash sprites.
    RwMatrix *pParentMat = (pVeh->m_nVehicleSubClass == VEHICLE_BOAT) ? pVehMat : &pRootFrame->modelling;

    for (RwMatrix &localMat : exhaustMatrices)
    {
        FxSystem_c *pFx = g_fxMan.CreateFxSystem(const_cast<char *>("gunflash"), &localMat, pParentMat, true);
        if (pFx)
        {
            pFx->SetRateMult(bHighIntensity
                ? CGeneral::GetRandomNumberInRange(0.70f, 0.90f)
                : CGeneral::GetRandomNumberInRange(0.20f, 0.35f));
            pFx->PlayAndKill();
        }
    }

    if (bPlaySound)
    {
        static const std::string s_AudioPath = MOD_DATA_PATH("audio/backfire.wav");
        float volume = bHighIntensity ? 1.6f : 1.1f;
        float maxDist = bHighIntensity ? 80.0f : 60.0f;
        AudioMgr::Play3DSound(s_AudioPath, pVeh->TransformFromObjectSpace(soundPos), volume, maxDist);
    }
}

void BackFireEffect::BackFireMulti(CVehicle *pVeh, bool bPlaySound, bool bHighIntensity)
{
    if (!pVeh || !pVeh->m_pRwClump || !CBaseFeature::IsEnabled(eFeatureMatrix::BackfireEffect)) return;

    BackFireSingle(pVeh, bPlaySound, bHighIntensity);

    // Staggered secondary multi-bursts: 0 to 3 extra bursts with 20..300ms delays
    BackfireVehData &data = m_VehData.Get(pVeh);
    data.m_nleftFires = CGeneral::GetRandomNumberInRange(0, 4);
    data.prevTimer = CTimer::m_snTimeInMilliseconds + static_cast<uint32_t>(CGeneral::GetRandomNumberInRange(20, 300));
}

void BackFireEffect::ReloadConfig()
{
    CVehFeature::ReloadConfig();
    s_bOnlySelected = gConfig.ReadBoolean("FEATURES", "BackfireEffect_OnlySelected", true);
    std::string line = gConfig.ReadString("TABLE", "BackFireEffect_VehicleModels", "");
    s_ValidModels.clear();
    Util::GetModelsFromIni(line, s_ValidModels);

    if (CPools::ms_pVehiclePool)
    {
        for (auto *pVeh : CPools::ms_pVehiclePool)
        {
            if (pVeh)
            {
                auto &data = m_VehData.Get(pVeh);
                data.wasFullThrottled = false;
                data.prevGchanging = 1;
                data.m_nleftFires = 0;
                data.prevTimer = 0;
            }
        }
    }
}

void BackFireEffect::Init()
{
    ReloadConfig();

    Events::initGameEvent += [this]()
    {
        ReloadConfig();
    };

    Events::vehicleRenderEvent.before += [](CVehicle *vehicle)
    {
        BackFireEffect::Process(vehicle);
    };
}

// Dynamic vehicle backfire simulation processing
void BackFireEffect::Process(CVehicle *pVeh)
{
    if (!pVeh || !pVeh->m_pRwClump || !CBaseFeature::IsEnabled(eFeatureMatrix::BackfireEffect)) return;

    if (!pVeh->GetIsOnScreen() || pVeh->bEngineBroken || !pVeh->bEngineOn || pVeh->bIsRCVehicle || !pVeh->m_pDriver)
    {
        return;
    }

    if (pVeh->m_nVehicleSubClass != VEHICLE_AUTOMOBILE && pVeh->m_nVehicleSubClass != VEHICLE_BIKE)
    {
        return;
    }

    if (s_bOnlySelected && std::find(s_ValidModels.begin(), s_ValidModels.end(), pVeh->m_nModelIndex) == s_ValidModels.end())
    {
        return;
    }

    // Skip backfire during active nitro boost
    if (*reinterpret_cast<uint8_t *>(reinterpret_cast<uintptr_t>(pVeh) + 0x37C) != 0)
    {
        return;
    }

    BackfireVehData &data = m_VehData.Get(pVeh);
    uint32_t curTime = CTimer::m_snTimeInMilliseconds;

    // Process queued multi-burst pops
    if (data.m_nleftFires > 0 && curTime >= data.prevTimer)
    {
        BackFireSingle(pVeh, true, false);
        data.m_nleftFires--;
        data.prevTimer = curTime + static_cast<uint32_t>(CGeneral::GetRandomNumberInRange(20, 300));
    }

    float throttle = GetThrottle(pVeh);
    float speed = Util::GetVehicleSpeed(pVeh);

    // Trigger 1: Handbrake launch limiter
    if (pVeh->bIsHandbrakeOn && throttle >= 0.99f)
    {
        if (data.m_nleftFires == 0 && curTime >= data.prevTimer)
        {
            BackFireMulti(pVeh, true, true);
        }
    }

    // Trigger 2: Throttle lift-off / overrun
    if (data.wasFullThrottled)
    {
        if (throttle < 0.78f)
        {
            if (speed > 5.0f)
            {
                BackFireMulti(pVeh, true, false);
            }
            data.wasFullThrottled = false;
        }
    }
    else if (speed > 5.0f && throttle >= 0.99f)
    {
        data.wasFullThrottled = true;
    }

    // Trigger 3: Gear shift up
    uint8_t gchanging = *reinterpret_cast<uint8_t *>(reinterpret_cast<uintptr_t>(pVeh) + 0x284);
    uint16_t rpm = *reinterpret_cast<uint16_t *>(reinterpret_cast<uintptr_t>(pVeh) + 0x280);

    if (data.prevGchanging != 0 && gchanging == 0 && rpm != 0xFFFF && rpm > 100 && speed > 5.0f)
    {
        BackFireSingle(pVeh, true, true);
    }
    data.prevGchanging = gchanging;
}
