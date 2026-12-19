#include "pch.h"
#include "dummy.h"
#include "defines.h"
#include "features/lights/manager.h"
#include "utils/datamgr.h"
#include "enums/dummypos.h"
#include <cstdint>
#include <cmath>
#include <CWorld.h>
#include <CBike.h>
#include <CAutomobile.h>
#include <CModelInfo.h>
#include "utils/modelinfomgr.h"

extern float gfGlobalCoronaSize;
extern int gGlobalCoronaIntensity;
extern int gGlobalShadowIntensity;

static int ReadHexNibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

int ReadHex(char a, char b)
{
    int hi = ReadHexNibble(a);
    int lo = ReadHexNibble(b);
    return (hi >= 0 && lo >= 0) ? ((hi << 4) + lo) : 0;
}

// Compute dummy yaw (deg, 0=+Y front, 90=-X left, 180=-Y rear, 270=+X right) from frame up vector.
static float ComputeFrameYawDeg(const CMatrix &ltm, const CMatrix &basis, bool mirroredX)
{
    float localX = CVector::Dot(ltm.up, basis.right);
    float localY = CVector::Dot(ltm.up, basis.up);
    if (mirroredX)
    {
        localX = -localX;
    }
    if (localX * localX + localY * localY < 1e-6f)
    {
        return 0.0f;
    }
    return Util::NormalizeAngle(static_cast<float>(Util::RadToDeg(std::atan2(-localX, localY))));
}

VehicleDummy::VehicleDummy(const DummyConfig& config)
{
    defaults = config;
    data = config;

    // Seed angle from modelling.up (live parent transforms are applied every frame in Update()).
    float initX = data.frame->modelling.up.x;
    float initY = data.frame->modelling.up.y;
    if (data.mirroredX)
    {
        initX = -initX;
    }
    data.rotation.angle = (initX * initX + initY * initY >= 1e-6f)
        ? Util::NormalizeAngle(static_cast<float>(Util::RadToDeg(std::atan2(-initX, initY))))
        : 0.0f;

    auto &jsonData = DataMgr::Get(data.pVeh->m_nModelIndex);
    std::string_view name = GetSafeFrameNodeName(data.frame);

    std::string_view parentName = GetSafeFrameNodeName(RwFrameGetParent(data.frame));
    if (parentName.ends_with("_dummy")) {
        data.isParentDummy = true;
    }

    // Pre-resolve damage component and bike lean inheritance in a single hierarchy walk
    for (RwFrame *pParent = RwFrameGetParent(data.frame); pParent; pParent = RwFrameGetParent(pParent)) {
        std::string_view pName = GetSafeFrameNodeName(pParent);
        if (pName.ends_with("_dummy")) {
            data.leanAffected = true;
        }
        if (data.damagePanel == -1 && data.damageDoor == -1) {
            if (pName.starts_with("bump_front") || pName.starts_with("bump_f")) {
                data.damagePanel = static_cast<int8_t>(ePanels::BUMP_FRONT);
            } else if (pName.starts_with("bump_rear") || pName.starts_with("bump_r")) {
                data.damagePanel = static_cast<int8_t>(ePanels::BUMP_REAR);
            } else if (pName.starts_with("wing_lf")) {
                data.damagePanel = static_cast<int8_t>(ePanels::WING_FRONT_LEFT);
            } else if (pName.starts_with("wing_rf")) {
                data.damagePanel = static_cast<int8_t>(ePanels::WING_FRONT_RIGHT);
            } else if (pName.starts_with("wing_lr")) {
                data.damagePanel = static_cast<int8_t>(ePanels::WING_REAR_LEFT);
            } else if (pName.starts_with("wing_rr")) {
                data.damagePanel = static_cast<int8_t>(ePanels::WING_REAR_RIGHT);
            } else if (pName.starts_with("bonnet")) {
                data.damageDoor = static_cast<int8_t>(eDoors::BONNET);
            } else if (pName.starts_with("boot")) {
                data.damageDoor = static_cast<int8_t>(eDoors::BOOT);
            } else if (pName.starts_with("windscreen")) {
                data.damagePanel = static_cast<int8_t>(ePanels::WINDSCREEN);
            } else if (pName.starts_with("door_lf")) {
                data.damageDoor = static_cast<int8_t>(eDoors::DOOR_FRONT_LEFT);
            } else if (pName.starts_with("door_rf")) {
                data.damageDoor = static_cast<int8_t>(eDoors::DOOR_FRONT_RIGHT);
            } else if (pName.starts_with("door_lr")) {
                data.damageDoor = static_cast<int8_t>(eDoors::DOOR_REAR_LEFT);
            } else if (pName.starts_with("door_rr")) {
                data.damageDoor = static_cast<int8_t>(eDoors::DOOR_REAR_RIGHT);
            }
        }
    }

    // Parse IVF _prm suffix first so hybrid models with a partial JSON "lights" block preserve _prm defaults.
    if (size_t prmPos = name.find("_prm"); prmPos != std::string::npos)
    {
        if (prmPos + 9 < name.size())
        {
            data.shadow.color.r = data.corona.color.r = ReadHex(name[prmPos + 4], name[prmPos + 5]);
            data.shadow.color.g = data.corona.color.g = ReadHex(name[prmPos + 6], name[prmPos + 7]);
            data.shadow.color.b = data.corona.color.b = ReadHex(name[prmPos + 8], name[prmPos + 9]);
        }
        else
        {
            LOG_VERBOSE("Model {} has issue with node `{}`: invalid color format", data.pVeh->m_nModelIndex, name);
        }

        int viewType = (prmPos + 10 < name.size()) ? ReadHexNibble(name[prmPos + 10]) : -1;
        if (viewType >= 0)
        {
            if (viewType == 2)
                data.corona.lightingType = eLightingMode::NonDirectional;
            else if (viewType == 1)
                data.corona.lightingType = eLightingMode::Inversed;
            else
                data.corona.lightingType = eLightingMode::Directional;
        }
        else
        {
            data.corona.lightingType = eLightingMode::NonDirectional;
            LOG_VERBOSE("Model {} has issue with node `{}`: invalid light type", data.pVeh->m_nModelIndex, name);
        }

        int coronaVal = (prmPos + 11 < name.size()) ? ReadHexNibble(name[prmPos + 11]) : -1;
        if (coronaVal >= 0)
        {
            data.corona.size = static_cast<float>(coronaVal) / 10.0f;
        }
        else
        {
            data.corona.size = 0.0f;
            LOG_VERBOSE("Model {} has issue with node `{}`: invalid corona size", data.pVeh->m_nModelIndex, name);
        }

        int shadowVal = (prmPos + 12 < name.size()) ? ReadHexNibble(name[prmPos + 12]) : -1;
        if (shadowVal >= 0)
        {
            data.shadow.size = static_cast<float>(shadowVal) / 7.5f;
            data.shadow.render = (data.shadow.size > 0.0f);
        }
        else
        {
            data.shadow.size = 0.0f;
            data.shadow.render = false;
            LOG_VERBOSE("Model {} has issue with node `{}`: invalid shadow size", data.pVeh->m_nModelIndex, name);
        }
        if (!data.shadow.render)
        {
            data.pointlight.enabled = false;
        }
    }

    if (jsonData.contains("lights"))
    {
        std::string newName(name.substr(0, name.find("_prm")));
        const char* specKey = LightManager::GetLightSpecificKey(data.lightType);
        const char* fallbackKey = LightManager::GetLightGroupKey(data.lightType);
        const nlohmann::json* pLightsSec = nullptr;

        if (jsonData["lights"].contains(newName))
        {
            pLightsSec = &jsonData["lights"][newName];
        }
        else if (specKey && jsonData["lights"].contains(specKey))
        {
            pLightsSec = &jsonData["lights"][specKey];
        }
        else if (fallbackKey && jsonData["lights"].contains(fallbackKey))
        {
            pLightsSec = &jsonData["lights"][fallbackKey];
        }
        else if (data.lightType == eMaterialType::FogLightLeft || data.lightType == eMaterialType::FogLightRight)
        {
            if (data.lightType == eMaterialType::FogLightLeft && jsonData["lights"].contains("fogl_l")) pLightsSec = &jsonData["lights"]["fogl_l"];
            else if (data.lightType == eMaterialType::FogLightRight && jsonData["lights"].contains("fogl_r")) pLightsSec = &jsonData["lights"]["fogl_r"];
            else if (jsonData["lights"].contains("foglight")) pLightsSec = &jsonData["lights"]["foglight"];
            else if (jsonData["lights"].contains("fogl")) pLightsSec = &jsonData["lights"]["fogl"];
        }

        if (pLightsSec)
        {
            auto &lights = *pLightsSec;

            bool isHeadlightType = (data.lightType == eMaterialType::HeadLightLeft || data.lightType == eMaterialType::HeadLightRight ||
                                    data.lightType == eMaterialType::HighBeamLeft || data.lightType == eMaterialType::HighBeamRight);
            if (isHeadlightType)
            {
                std::string bStr;
                if (lights.contains("bulb") && lights["bulb"].is_string())
                {
                    bStr = lights["bulb"].get<std::string>();
                }
                else if (lights.contains("preset") && lights["preset"].is_string())
                {
                    bStr = lights["preset"].get<std::string>();
                }
                if (!bStr.empty())
                {
                    if (auto bCol = LightManager::GetBulbColorPreset(bStr))
                    {
                        data.hasCustomColor = true;
                        data.corona.color.r = bCol->r;
                        data.corona.color.g = bCol->g;
                        data.corona.color.b = bCol->b;
                        data.shadow.color.r = bCol->r;
                        data.shadow.color.g = bCol->g;
                        data.shadow.color.b = bCol->b;
                    }
                }
            }

            if (lights.contains("corona"))
            {
                auto &coronaSec = lights["corona"];
                if (coronaSec.contains("color"))
                {
                    if (auto parsed = LightManager::ParseColor(coronaSec["color"], &jsonData))
                    {
                        data.hasCustomColor = true;
                        data.corona.color.r = parsed->r;
                        data.corona.color.g = parsed->g;
                        data.corona.color.b = parsed->b;
                        const auto &cVal = coronaSec["color"];
                        if (cVal.is_object() && (cVal.contains("alpha") || cVal.contains("a")))
                        {
                            data.corona.color.a = parsed->a;
                        }
                        else if (cVal.is_array() && cVal.size() >= 4)
                        {
                            data.corona.color.a = parsed->a;
                        }
                    }
                }
                if (coronaSec.contains("size") && coronaSec["size"].is_number())
                {
                    data.corona.size = coronaSec["size"].get<float>();
                }
                if (coronaSec.contains("type") && coronaSec["type"].is_string())
                {
                    data.corona.lightingType = GetLightingMode(coronaSec["type"].get<std::string>());
                }
                if (coronaSec.contains("texture") && coronaSec["texture"].is_string())
                {
                    data.corona.textureType = RenderUtil::ParseCoronaType(coronaSec["texture"].get<std::string>());
                }
            }

            if (lights.contains("shadow"))
            {
                auto &shadow = lights["shadow"];
                if (shadow.contains("color"))
                {
                    if (auto parsed = LightManager::ParseColor(shadow["color"], &jsonData))
                    {
                        data.shadow.color.r = parsed->r;
                        data.shadow.color.g = parsed->g;
                        data.shadow.color.b = parsed->b;
                        const auto &cVal = shadow["color"];
                        if (cVal.is_object() && (cVal.contains("alpha") || cVal.contains("a")))
                        {
                            data.shadow.color.a = parsed->a;
                        }
                        else if (cVal.is_array() && cVal.size() >= 4)
                        {
                            data.shadow.color.a = parsed->a;
                        }
                    }
                }
                if (shadow.contains("size") && shadow["size"].is_number())
                {
                    data.shadow.size = shadow["size"].get<float>();
                }
                if (shadow.contains("texture") && shadow["texture"].is_string())
                {
                    data.shadow.texture = shadow["texture"].get<std::string>();
                }
                if (shadow.contains("rotationchecks") && shadow["rotationchecks"].is_boolean())
                {
                    data.shadow.rotationChecks = shadow["rotationchecks"].get<bool>();
                }

                if (shadow.contains("offset"))
                {
                    const auto &off = shadow["offset"];
                    if (off.is_number())
                    {
                        data.shadow.offset.y = off.get<float>();
                    }
                    else if (off.is_object())
                    {
                        data.shadow.offset.x = off.value("x", data.shadow.offset.x);
                        data.shadow.offset.y = off.value("y", data.shadow.offset.y);
                    }
                    else if (off.is_array() && off.size() >= 1)
                    {
                        data.shadow.offset.x = off[0].get<float>();
                        if (off.size() >= 2)
                        {
                            data.shadow.offset.y = off[1].get<float>();
                        }
                    }
                }

                // shadows will be force enabled if there is JSON data for it.
                data.shadow.render = true;
            }

            if (lights.contains("inertia"))
            {
                data.inertia = lights.value("inertia", data.inertia);
            }

            // Inherit corona color to shadow if no explicit shadow color was set
            if (data.hasCustomColor && !(lights.contains("shadow") && lights["shadow"].contains("color")))
            {
                data.shadow.color.r = data.corona.color.r;
                data.shadow.color.g = data.corona.color.g;
                data.shadow.color.b = data.corona.color.b;
            }

            // Only for StrobeLights
            if (lights.contains("strobedelay"))
            {
                data.strobe.delay = lights.value("strobedelay", data.strobe.delay);
            }

            if (lights.contains("pointlight"))
            {
                auto &pl = lights["pointlight"];
                if (pl.is_boolean())
                {
                    data.pointlight.enabled = pl.get<bool>();
                }
                else if (pl.is_object())
                {
                    data.pointlight.enabled = pl.value("enabled", data.pointlight.enabled);
                    data.pointlight.intensity = pl.value("intensity", data.pointlight.intensity);
                    data.pointlight.size = pl.value("size", data.pointlight.size);
                    data.pointlight.distance = pl.value("distance", data.pointlight.distance);
                }
            }
        }
    }
}

void VehicleDummy::RefreshConfig()
{
    if (!data.frame || !data.pVeh) return;
    // Reapply parameters without clearing the vectors, fades or animation state.
    auto base = defaults;
    const auto &lights = LightsConfig::Get();
    const auto type = base.lightType;
    bool front = type == eMaterialType::HeadLightLeft || type == eMaterialType::HeadLightRight
        || type == eMaterialType::HighBeamLeft || type == eMaterialType::HighBeamRight;
    bool rear = type == eMaterialType::TailLightLeft || type == eMaterialType::TailLightRight
        || type == eMaterialType::BrakeLightLeft || type == eMaterialType::BrakeLightRight
        || type == eMaterialType::STTLightLeft || type == eMaterialType::STTLightRight
        || type == eMaterialType::NABrakeLightLeft || type == eMaterialType::NABrakeLightRight;
    base.corona.size = front ? lights.gfHeadLightCoronaSize : rear ? lights.gfTailLightCoronaSize : lights.gfGlobalCoronaSize;
    base.corona.color.a = static_cast<unsigned char>(front ? lights.gHeadLightCoronaIntensity : rear ? lights.gTailLightCoronaIntensity : lights.gGlobalCoronaIntensity);
    base.shadow.color.a = static_cast<unsigned char>(front ? lights.gHeadLightShadowIntensity : rear ? lights.gTailLightShadowIntensity : lights.gGlobalShadowIntensity);
    if (front || rear) base.shadow.size = front ? lights.gfHeadLightShadowSizeMul : lights.gfTailLightShadowSizeMul;
    VehicleDummy refreshed(base);
    refreshed.data.id = data.id;
    refreshed.data.rotation = data.rotation;
    refreshed.data.strobe.timer = data.strobe.timer;
    refreshed.data.strobe.enabled = data.strobe.enabled;
    data = std::move(refreshed.data);
}

void VehicleDummy::Update() {
    if (!data.frame || !data.pVeh || !data.pVeh->m_pRwClump) return;
    if (!ModelInfoMgr::IsReady(data.pVeh)) return;
    if (data.frame->root && data.pVeh->m_pRwClump->object.parent && data.frame->root != data.pVeh->m_pRwClump->object.parent) return;
    RwFrameGetLTM(data.frame);

    // The corona is expanded again through the entity matrix, so the offset has to be
    // taken apart with the matrix that placed the frame. On a bike the lights sit under
    // chassis_dummy, which is rolled by m_mLeanMatrix, so using the entity matrix here
    // leaves the lean in the offset and the corona tilts with it. The lean matrix is
    // only valid for the frame that calculated it, so refresh it when the flag is down
    // and put the flag back so the game still recalculates it when it needs to.
    const CMatrix *pBasis = &data.pVeh->GetMatrix();
    CMatrix leanBasis;
    if (data.pVeh->m_nVehicleSubClass == VEHICLE_BIKE && data.leanAffected)
    {
        CBike *pBike = static_cast<CBike *>(data.pVeh);
        bool wasCalculated = pBike->m_bLeanMatrixCalculated;
        if (!wasCalculated)
        {
            pBike->CalculateLeanMatrix();
        }

        leanBasis = pBike->m_mLeanMatrix;
        pBasis = &leanBasis;
        pBike->m_bLeanMatrixCalculated = wasCalculated;
    }
    const CMatrix &basis = *pBasis;

    // Recompute yaw from live ltm so rotated/animated parents apply, skipping active rotators
    // whose frame->modelling temporarily holds the sweep angle until the next render pass.
    if (data.rotation.currentAngle == 0.0f)
    {
        const CMatrix &ltmMat = *reinterpret_cast<const CMatrix *>(&data.frame->ltm);
        data.rotation.angle = ComputeFrameYawDeg(ltmMat, basis, data.mirroredX);
    }

    CVector offset = data.frame->ltm.pos - basis.pos;

    // Transform to local space using  transpose of the rotation matrix
    data.position.x = basis.right.x * offset.x + basis.right.y * offset.y + basis.right.z * offset.z;
    data.position.y = basis.up.x * offset.x + basis.up.y * offset.y + basis.up.z * offset.z;
    data.position.z = basis.at.x * offset.x + basis.at.y * offset.y + basis.at.z * offset.z;

    if (data.mirroredX)
    {
        // Simple X negation fails on swinging chassis (or animated parent) hierarchies because
        // mirror(R * v) != R * mirror(v): rotated displacements flip across the wrong axis.
        // Transforming the mirrored static offset through the parent's world matrix applies
        // the swing rotation to the correct local origin.
        RwFrame *parent = RwFrameGetParent(data.frame);
        if (parent)
        {
            CVector mirroredStatic = data.frame->modelling.pos;
            mirroredStatic.x = -mirroredStatic.x;
            CVector worldPos = *(CMatrix *)&parent->ltm * mirroredStatic;
            CVector off = worldPos - basis.pos;
            data.position.x = basis.right.x * off.x + basis.right.y * off.y + basis.right.z * off.z;
            data.position.y = basis.up.x * off.x + basis.up.y * off.y + basis.up.z * off.z;
            data.position.z = basis.at.x * off.x + basis.at.y * off.y + basis.at.z * off.z;
        }
        else
        {
            data.position.x *= -1;
        }
    }
}
