#include "pch.h"
#include "gauge.h"
#include "utils/datamgr.h"
#include <CBike.h>
#include "utils/modelinfomgr.h"

using namespace plugin;

static inline float ClampRotation(float value, float maxRot)
{
    float limit = std::abs(maxRot);
    return Clamp(value, -limit, limit);
}

static int ParseGearIndex(std::string_view name)
{
    if (name.empty()) return -1;

    if (name == "r" || name == "R" || name == "n" || name == "N" ||
        name.ends_with("_r") || name.ends_with("_R") ||
        name.ends_with("_n") || name.ends_with("_N")) {
        return 0;
    }

    size_t last = name.find_last_of("0123456789");
    if (last != std::string_view::npos) {
        size_t first = last;
        while (first > 0 && name[first - 1] >= '0' && name[first - 1] <= '9') {
            first--;
        }
        if (last - first > 2) return -1;
        int val = 0;
        for (size_t i = first; i <= last; ++i) {
            val = val * 10 + (name[i] - '0');
        }
        return val;
    }

    return -1;
}

void GearIndicator::Init()
{
    ModelInfoMgr::RegisterDummy([](CVehicle *pVeh, RwFrame *pFrame, const std::string_view nodeName)
    {
        if (nodeName.starts_with("x_gearmeter") || nodeName.starts_with("fc_gm")) {
            VehGearData &data = m_VehData.Get(pVeh);

            GearIndicatorData indData;
            CaptureState(pVeh, pFrame, false, 1);
            indData.pRoot = pFrame;

            for (RwFrame *child = pFrame->child; child; child = child->next) {
                std::string_view name = GetSafeFrameNodeName(child);
                int gear = ParseGearIndex(name);
                if (gear >= 0 && gear <= 32) {
                    if (static_cast<size_t>(gear) >= indData.vecFrameList.size()) {
                        indData.vecFrameList.resize(gear + 1, nullptr);
                    }
                    bool isReverse = (name == "r" || name == "R" || name.ends_with("_r") || name.ends_with("_R"));
                    if (!indData.vecFrameList[gear] || (gear == 0 && isReverse)) {
                        indData.vecFrameList[gear] = child;
                    }
                }
            }

            if (indData.vecFrameList.empty()) {
                FrameUtil::StoreChilds(pFrame, indData.vecFrameList);
            }

            FrameUtil::HideAllChilds(pFrame);
            data.vecIndicatorData.push_back(std::move(indData));
        }
    });

    ModelInfoMgr::RegisterRender([](CVehicle *pVeh)
    {
        if (!CBaseFeature::IsEnabled(eFeatureMatrix::AnimatedGearMeter)) return;
        if (!pVeh || !pVeh->GetIsOnScreen() || pVeh->m_fHealth <= 0.0f) return;

        VehGearData &data = m_VehData.Get(pVeh);

        for (auto&e : data.vecIndicatorData) {
            if (!e.vecFrameList.empty() &&  pVeh->m_nCurrentGear != e.iCurrent) {
                FrameUtil::HideAllChilds(e.pRoot);
                if (static_cast<size_t>(pVeh->m_nCurrentGear) < e.vecFrameList.size() && e.vecFrameList[pVeh->m_nCurrentGear])
                {
                    FrameUtil::ShowAllAtomics(e.vecFrameList[pVeh->m_nCurrentGear]);
                }
                e.iCurrent = pVeh->m_nCurrentGear;
            }
        }
    });
}

void MileageIndicator::Init()
{
    ModelInfoMgr::RegisterDummy([](CVehicle *pVeh, RwFrame *pFrame, const std::string_view nodeName) {
        if (nodeName.starts_with("x_odometer") || nodeName.starts_with("fc_om")) {
            VehMileageData &data = m_VehData.Get(pVeh);
            std::string name(nodeName);
            auto& indicator = data.vecIndicatorData[name];

            FrameUtil::StoreChilds(pFrame, indicator.vecFrameList);
            for (size_t i = 0; i < std::min<size_t>(6, indicator.vecFrameList.size()); ++i)
                CaptureState(pVeh, indicator.vecFrameList[i]);

            indicator.dCurrentDistance = static_cast<double>(rand() % 999999);
            indicator.pFrame = pFrame;

            auto &jsonData = DataMgr::Get(pVeh->m_nModelIndex);
            if (jsonData.contains("gauges") && jsonData["gauges"].contains(name)) {
                indicator.fMul = jsonData["gauges"][name].value("kph", true) ? 160.9f : 1.0f;
            }
            data.bInitialized = true;
        }
    });

    ModelInfoMgr::RegisterRender([](CVehicle *pVeh) {
    if (!CBaseFeature::IsEnabled(eFeatureMatrix::AnimatedOdoMeter)) return;
    if (!pVeh || !pVeh->GetIsOnScreen() || pVeh->m_fHealth <= 0.0f) return;

    VehMileageData &data = m_VehData.Get(pVeh);
    if (!data.bInitialized) return;

    for (auto& [name, indicator] : data.vecIndicatorData) {
        if (indicator.vecFrameList.size() < 6) continue;

        float curWheelRot = (pVeh->m_nVehicleSubClass == VEHICLE_BIKE)
            ? static_cast<CBike *>(pVeh)->m_aWheelPitchAngles[1]
            : static_cast<CAutomobile *>(pVeh)->m_fWheelRotation[3];

        float diff = curWheelRot - indicator.fLastWheelRot;
        if (abs(diff) > 5.0f) diff = 0.0f;

        CVehicleModelInfo *pModelInfo = static_cast<CVehicleModelInfo *>(GetSafeModelInfo(pVeh->m_nModelIndex));
        float wheelRadius = (pModelInfo && pModelInfo->m_fWheelSizeRear > 0.0f) ? pModelInfo->m_fWheelSizeRear : 0.35f;
        float wheelDivisor = (wheelRadius * 8.17f) * indicator.fMul;
        indicator.dCurrentDistance += (abs(diff) / (wheelDivisor > 0.0f ? wheelDivisor : 2.86f));
        indicator.fLastWheelRot = curWheelRot;

        int displayVal = static_cast<int>(indicator.dCurrentDistance) % 1000000;

        int divisor = 100000;
        for (int i = 0; i < 6; i++) {
            int currentDigit = (displayVal / divisor) % 10;
            divisor /= 10;

            if (indicator.vecFrameList[i] && indicator.lastDigits[i] != currentDigit) {
                if (indicator.lastDigits[i] != -1) {
                    int steps = currentDigit - indicator.lastDigits[i];
                    if (steps < 0) steps += 10;

                    float angleToRotate = static_cast<float>(steps) * 36.0f;
                    FrameUtil::SetRotationX(indicator.vecFrameList[i], angleToRotate);
                } else {
                    FrameUtil::SetRotationX(indicator.vecFrameList[i], currentDigit * 36.0f);
                }

                indicator.lastDigits[i] = currentDigit;
            }
        }
    }
});
}

void RPMGauge::Init()
{
    ModelInfoMgr::RegisterDummy([](CVehicle *pVeh, RwFrame *pFrame, const std::string_view nodeName)
    {
        if (nodeName.starts_with("x_rpm") || nodeName.starts_with("fc_rpm") || nodeName.starts_with("tahook")) {
            VehRPMData &data = m_VehData.Get(pVeh);
            std::string name(nodeName);
            auto &jsonData = DataMgr::Get(pVeh->m_nModelIndex);
            if (jsonData.contains("gauges") && jsonData["gauges"].contains(name))
            {
                if (jsonData["gauges"][name].contains("maxrpm"))
                {
                    data.vecGaugeData[name].iMaxRPM = jsonData["gauges"][name].value("maxrpm", data.vecGaugeData[name].iMaxRPM);
                }
                if (jsonData["gauges"][name].contains("maxrotation"))
                {
                    data.vecGaugeData[name].fMaxRotation = jsonData["gauges"][name].value("maxrotation", data.vecGaugeData[name].fMaxRotation);
                }
            }
            CaptureState(pVeh, pFrame);
            data.vecGaugeData[name].pFrame = pFrame;
            data.bInitialized = true;
        }
    });

    ModelInfoMgr::RegisterRender([](CVehicle *pVeh)
    {
        if (!CBaseFeature::IsEnabled(eFeatureMatrix::AnimatedRpmMeter)) return;
        if (!pVeh || !pVeh->GetIsOnScreen() || pVeh->m_fHealth <= 0.0f) return;

        VehRPMData &data = m_VehData.Get(pVeh);
        if (data.bInitialized) {
            float delta = CTimer::ms_fTimeStep;
            float speed = Util::GetVehicleSpeedRealistic(pVeh);

            for (auto& e : data.vecGaugeData) {
                float rpm = 0.0f;

                if (pVeh->m_nCurrentGear != 0) {
                    if (pVeh->m_pHandlingData && pVeh->m_nCurrentGear > 0 && pVeh->m_nCurrentGear <= pVeh->m_pHandlingData->m_transmissionData.m_nNumberOfGears) {
                        float maxGearVel = pVeh->m_pHandlingData->m_transmissionData.m_aGears[pVeh->m_nCurrentGear].m_fMaxVelocity;
                        if (maxGearVel > 0.0f) {
                            rpm = std::clamp((speed / (maxGearVel * 160.9f)), 0.1f, 1.0f) * e.second.iMaxRPM;
                        } else {
                            rpm = (speed / abs((float)pVeh->m_nCurrentGear)) * 100.0f;
                        }
                    } else {
                        rpm = (speed / abs((float)pVeh->m_nCurrentGear)) * 100.0f;
                    }
                }

                if (pVeh->bEngineOn) {
                  rpm = std::max(rpm, 0.1f * e.second.iMaxRPM);
                }

                float targetRotation = (rpm / (float)e.second.iMaxRPM) * e.second.fMaxRotation;
                targetRotation = ClampRotation(targetRotation, e.second.fMaxRotation);

                float change = (targetRotation - e.second.fCurRotation) * 0.25f * delta;
                FrameUtil::SetRotationY(e.second.pFrame, change);
                e.second.fCurRotation += change;
            }
        }
    });
}

void SpeedGauge::Init()
{
    ModelInfoMgr::RegisterDummy([](CVehicle *pVeh, RwFrame *pFrame, const std::string_view nodeName)
    {
        if (nodeName.starts_with("x_sm") || nodeName.starts_with("fc_sm") || nodeName.starts_with("speedook")) {
            VehSpeedData &data = m_VehData.Get(pVeh);
            std::string name(nodeName);
            auto &jsonData = DataMgr::Get(pVeh->m_nModelIndex);
            if (jsonData.contains("gauges") && jsonData["gauges"].contains(name))
            {
                if (jsonData["gauges"][name].contains("kph"))
                {
                    data.vecGaugeData[name].fMul = jsonData["gauges"][name]["kph"].get<bool>() ? 1.0f : (1.0f / 1.609f);
                }
                if (jsonData["gauges"][name].contains("maxspeed"))
                {
                    data.vecGaugeData[name].iMaxSpeed = jsonData["gauges"][name].value("maxspeed", data.vecGaugeData[name].iMaxSpeed);
                }
                if (jsonData["gauges"][name].contains("maxrotation"))
                {
                    data.vecGaugeData[name].fMaxRotation = jsonData["gauges"][name].value("maxrotation", data.vecGaugeData[name].fMaxRotation);
                }
            }
            CaptureState(pVeh, pFrame);
            data.vecGaugeData[name].pFrame = pFrame;
            data.bInitialized = true;
        }
    });

    ModelInfoMgr::RegisterRender([](CVehicle *pVeh)
    {
        if (!CBaseFeature::IsEnabled(eFeatureMatrix::AnimatedSpeedMeter)) return;
        if (!pVeh || !pVeh->GetIsOnScreen() || pVeh->m_fHealth <= 0.0f) return;

        VehSpeedData &data = m_VehData.Get(pVeh);
        if (data.bInitialized) {
            float speed = Util::GetVehicleSpeedRealistic(pVeh);
            float delta = CTimer::ms_fTimeStep;

            for (auto& e : data.vecGaugeData) {
                float targetRotation = (speed * e.second.fMul / (float)e.second.iMaxSpeed) * e.second.fMaxRotation;
                // Stop reverse gear from moving to opposite direction
                if (pVeh->m_nCurrentGear == 0) {
                    targetRotation = -targetRotation;
                }
                targetRotation = ClampRotation(targetRotation, e.second.fMaxRotation);
                float change = (targetRotation - e.second.fCurRotation) * 0.5f * delta;
                FrameUtil::SetRotationY(e.second.pFrame, change);
                e.second.fCurRotation += change;
            }
        }
    });
}

void TurboGauge::Init()
{
    ModelInfoMgr::RegisterDummy([](CVehicle *pVeh, RwFrame *pFrame, const std::string_view nodeName)
    {
        if (nodeName.starts_with("x_tm")) {
            VehTurboData &data = m_VehData.Get(pVeh);
            std::string name(nodeName);
            auto &jsonData = DataMgr::Get(pVeh->m_nModelIndex);
            if (jsonData.contains("gauges") && jsonData["gauges"].contains(name))
            {
                if (jsonData["gauges"][name].contains("maxturbo"))
                {
                    data.vecGaugeData[name].iMaxTurbo = jsonData["gauges"][name].value("maxturbo", data.vecGaugeData[name].iMaxTurbo);
                }
                if (jsonData["gauges"][name].contains("maxrotation"))
                {
                    data.vecGaugeData[name].fMaxRotation = jsonData["gauges"][name].value("maxrotation", data.vecGaugeData[name].fMaxRotation);
                }
            }
            CaptureState(pVeh, pFrame);
            float speed = Util::GetVehicleSpeedRealistic(pVeh);
            data.vecGaugeData[name].pFrame = pFrame;
            data.vecGaugeData[name].fPrevTurbo = (pVeh->m_nCurrentGear == 0) ? -speed : speed;
            data.bInitialized = true;
        }
    });

    ModelInfoMgr::RegisterRender([](CVehicle *pVeh)
    {
        if (!CBaseFeature::IsEnabled(eFeatureMatrix::AnimatedTurboMeter)) return;
        if (!pVeh || !pVeh->GetIsOnScreen() || pVeh->m_fHealth <= 0.0f) return;

        VehTurboData &data = m_VehData.Get(pVeh);
        if (data.bInitialized) {
            float delta = CTimer::ms_fTimeStep;
            if (delta <= 1e-4f) return;

            float speed = Util::GetVehicleSpeedRealistic(pVeh);
            float forwardSpeed = (pVeh->m_nCurrentGear == 0) ? -speed : speed;
            float gas = std::max(0.0f, pVeh->m_fGasPedal);

            for (auto& e : data.vecGaugeData) {
                if (e.second.iMaxTurbo <= 0.0f) continue;

                float targetRotation = 0.0f;
                if (pVeh->bEngineOn) {
                    // Convert per-frame speed delta into frame-rate-independent acceleration (km/h per second;
                    // CTimer::ms_fTimeStep == 1.0 corresponds to 1/50 s).
                    float accel = (forwardSpeed - e.second.fPrevTurbo) * (50.0f / delta);
                    // Deadband suppresses wheel-speed floating-point jitter while stationary or cruising steadily.
                    if (std::abs(accel) < 1.5f) accel = 0.0f;

                    // Combine acceleration (works for AI & SA-MP remote vehicles) with throttle load so
                    // wide-open throttle sustains positive boost even near top speed.
                    float boost = accel * 4.0f + (gas > 0.05f ? gas * 60.0f : 0.0f);
                    targetRotation = (e.second.fMaxRotation / e.second.iMaxTurbo) * boost;
                    targetRotation = ClampRotation(targetRotation, e.second.fMaxRotation);
                }

                float factor = std::min(0.18f * delta, 1.0f);
                float change = (targetRotation - e.second.fCurRotation) * factor;
                FrameUtil::SetRotationY(e.second.pFrame, change);
                e.second.fCurRotation += change;
                e.second.fPrevTurbo = forwardSpeed;
            }
        }
    });
}

void FixedGauge::Init()
{
    ModelInfoMgr::RegisterDummy([](CVehicle *pVeh, RwFrame *pFrame, const std::string_view nodeName)
    {
        if (!pVeh || !pFrame) return;
        if (nodeName.starts_with("x_gauge_fixed") || nodeName == "x_gasmeter" || nodeName == "x_gm" || nodeName == "petrolok") {
            auto &jsonData = DataMgr::Get(pVeh->m_nModelIndex);

            float minAngle = 30.0f;
            float maxAngle = 120.0f;
            std::string name(nodeName);
            if (jsonData.contains("gauges") && jsonData["gauges"].contains(name)) {
                minAngle = jsonData["gauges"][name].value("minangle", minAngle);
                maxAngle = jsonData["gauges"][name].value("maxangle", maxAngle);
            }
            auto &gauges = m_VehData.Get(pVeh).gauges;
            for (auto &entry : gauges) if (entry.frame == pFrame) {
                float angle = CBaseFeature::IsEnabled(eFeatureMatrix::AnimatedGasMeter) ? minAngle + entry.fraction * (maxAngle - minAngle) : 0.0f;
                FrameUtil::SetRotationY(pFrame, angle - entry.angle);
                entry.angle = angle;
                return;
            }
            CaptureState(pVeh, pFrame);
            float angle = RandomNumberInRange(minAngle, maxAngle);
            float fraction = maxAngle != minAngle ? (angle - minAngle) / (maxAngle - minAngle) : 0.0f;
            if (!CBaseFeature::IsEnabled(eFeatureMatrix::AnimatedGasMeter)) angle = 0.0f;
            FrameUtil::SetRotationY(pFrame, angle);
            gauges.push_back({pFrame, fraction, angle});
        }
    });
}

void GearIndicator::OnToggle(CVehicle *vehicle, bool enabled) {
    if (enabled) return;
    for (auto &e : m_VehData.Get(vehicle).vecIndicatorData) {
        e.iCurrent = UINT_MAX;
        FrameUtil::HideAllChilds(e.pRoot);
    }
}

void MileageIndicator::OnToggle(CVehicle *vehicle, bool enabled) {
    for (auto &[name, e] : m_VehData.Get(vehicle).vecIndicatorData) {
        std::fill(std::begin(e.lastDigits), std::end(e.lastDigits), -1);
        if (vehicle->m_nVehicleSubClass == VEHICLE_BIKE) e.fLastWheelRot = static_cast<CBike *>(vehicle)->m_aWheelPitchAngles[1];
        else if (vehicle->m_nVehicleSubClass == VEHICLE_AUTOMOBILE) e.fLastWheelRot = static_cast<CAutomobile *>(vehicle)->m_fWheelRotation[3];
    }
}

void RPMGauge::OnToggle(CVehicle *vehicle, bool enabled) {
    if (enabled) return;
    for (auto &[name, e] : m_VehData.Get(vehicle).vecGaugeData) e.fCurRotation = 0.0f;
}

void SpeedGauge::OnToggle(CVehicle *vehicle, bool enabled) {
    if (enabled) return;
    for (auto &[name, e] : m_VehData.Get(vehicle).vecGaugeData) e.fCurRotation = 0.0f;
}

void TurboGauge::OnToggle(CVehicle *vehicle, bool enabled) {
    float speed = Util::GetVehicleSpeedRealistic(vehicle);
    float forwardSpeed = (vehicle->m_nCurrentGear == 0) ? -speed : speed;
    for (auto &[name, e] : m_VehData.Get(vehicle).vecGaugeData) { e.fCurRotation = 0.0f; e.fPrevTurbo = forwardSpeed; }
}

void FixedGauge::OnToggle(CVehicle *vehicle, bool enabled) {
    for (auto &e : m_VehData.Get(vehicle).gauges) {
        e.angle = 0.0f;
        if (!enabled || !m_VehData.Get(vehicle).frameState.IsCurrent(vehicle, e.frame)) continue;
        const auto &data = DataMgr::Get(vehicle->m_nModelIndex);
        float min = 30.0f, max = 120.0f;
        if (data.contains("gauges") && data["gauges"].contains(GetSafeFrameNodeName(e.frame))) {
            const auto &json = data["gauges"][GetSafeFrameNodeName(e.frame)];
            min = json.value("minangle", min); max = json.value("maxangle", max);
        }
        e.angle = min + e.fraction * (max - min);
        FrameUtil::SetRotationY(e.frame, e.angle);
    }
}
