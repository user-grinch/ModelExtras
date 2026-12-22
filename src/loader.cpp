#include "pch.h"
#include "utils/inputmgr.h"
#include "lights/lights.h"
#include <plugin.h>
#include <CHud.h>
#include <CMessages.h>
#include <shared/extensions/ScriptCommands.h>

#include "defines.h"
#include "loader.h"
#include "features/chain.h"
#include "features/gauge.h"
#include "features/spotlights.h"
#include "features/wheelhub.h"
#include "features/remap.h"
#include "features/sirens.h"
#include "features/plate.h"
#include "features/carcols.h"
#include "utils/datamgr.h"
#include "utils/audiomgr.h"
#include "utils/modelinfomgr.h"
#include "features/soundeffects.h"
#include "features/spoiler.h"
#include "features/dirtfx.h"
#include "features/backfire.h"
#include "features/slidedoor.h"
#include "features/rotatedoor.h"
#include "features/pedcols.h"
#include "features/clock.h"
#include "features/exhausts.h"
#include "features/roof.h"
#include "features/leds.h"
#include "features/wheel.h"
#include "features/neon.h"
#include "features/rollbackbed.h"
#include "utils/frameextension.h"
#include "utils/meevents.h"
#include "utils/samp.h"
#include "gui/studio.h"
#include "gui/studio_live.h"

constexpr uint32_t TEST_CHEAT = 0x0ADC;

bool gbProperShadersDetected = false;
static bool liveReload = true, modelVersionCheck = true;
void ModelExtras::ReloadConfig() {
    liveReload = gConfig.ReadBoolean("CONFIG", "EnableLiveReload", true);
    modelVersionCheck = gConfig.ReadBoolean("CONFIG", "ModelVersionCheck", true);
    gVerboseLogging = gConfig.ReadBoolean("CONFIG", "VerboseLogging", false);
}

void ModelExtras::Init()
{
    ReloadConfig();
    AudioMgr::Init();
    ModelInfoMgr::Init();
    RwFrameExtension::Init();

    Events::initGameEvent.after += []()
    {
        Carcols::ClearConfigs();
    DataMgr::Init();
        gbProperShadersDetected = GetModuleHandleA("ProperShaders.asi") != nullptr;
        if (gbProperShadersDetected)
        {
            LOG(INFO) << "[Lights] Proper Shaders detected, enabling compatibility mode for ModelExtras lights.";
            Lights::UpdateProperShadersState();
        }

        if (SAMP::IsPresent())
        {
            LOG(INFO) << "[Carcols] SAMP detected, disabling Carcols feature.";
        }

        if (GetModuleHandleA("SilentPatchSA.asi") == nullptr)
        {
            static std::string text = "ModelExtras requires SilentPatchSA installed!";
            LOG(WARNING) << "[Core] " << text;
        }
    };

    {
        Events::processScriptsEvent += []()
        {
            if (liveReload && plugin::Command<TEST_CHEAT>("MERELOAD"))
            {
                Reload();
            }
        };
    };


    {
        Events::vehicleSetModelEvent.after += [](CVehicle *pVeh, int model)
        {
            if (!modelVersionCheck || !pVeh) return;
            auto &jsonData = DataMgr::Get(model);
            const nlohmann::json *pMeta = nullptr;
            if (jsonData.contains("metadata")) pMeta = &jsonData["metadata"];
            else if (jsonData.contains("Metadata")) pMeta = &jsonData["Metadata"];

            if (pMeta)
            {
                int ver = pMeta->value("minver", pMeta->value("MinVer", MOD_VERSION_NUMBER));
                if (ver > MOD_VERSION_NUMBER)
                {
                    static std::string text;
                    text = std::format("Model {} requires ModelExtras v{} but v{} is installed.", model, ver, MOD_VERSION_NUMBER);
                    CMessages::AddMessageWithString(std::remove_const_t<char*>(text.c_str()), 5000, false, nullptr, true);
                    LOG(WARNING) << "[Core] " << text;
                }
            }
        };
    }
    RegisterFeature<Remap>();
    RegisterFeature<PedColors>();
    RegisterFeature<ChainFeature>();
    RegisterFeature<SlideDoor>();
    RegisterFeature<RotateDoor>();
    RegisterFeature<FixedGauge>();
    RegisterFeature<GearIndicator>();
    RegisterFeature<MileageIndicator>();
    RegisterFeature<RPMGauge>();
    RegisterFeature<SpeedGauge>();
    RegisterFeature<Spoiler>();
    RegisterFeature<TurboGauge>();
    RegisterFeature<BackFireEffect>();
    RegisterFeature<ConvertibleRoof>();
    RegisterFeature<DashboardLEDs>();
    RegisterFeature<DigitalClockFeature>();
    RegisterFeature<DirtFx>();
    RegisterFeature<ExhaustFx>();
    RegisterFeature<ExtraWheel>();
    RegisterFeature<LicensePlate>();
    if (!SAMP::IsPresent()) {
        RegisterFeature<Carcols>();
    }
    RegisterFeature<RollbackBed>();
    RegisterFeature<Neon>();
    RegisterFeature<WheelHub>();
    RegisterFeature<Lights>();
    RegisterFeature<Sirens>();
    RegisterFeature<SoundEffects>();
    RegisterFeature<SpotLights>();
    static std::vector<CBaseFeature *> s_ActiveTickFeatures;
    static std::vector<CBaseFeature *> s_ActiveVehicleFeatures;

    for (const auto &pFeature : m_Features)
    {
        if (pFeature)
        {
            pFeature->Init();
            if (pFeature->HasProcessTick())
                s_ActiveTickFeatures.push_back(pFeature.get());
            if (pFeature->HasProcessVehicle())
                s_ActiveVehicleFeatures.push_back(pFeature.get());
        }
    }

    Events::processScriptsEvent += []()
    {
        Studio::Tick();
        InputMgr::Update();

        for (auto *pFeature : s_ActiveTickFeatures)
        {
            if (pFeature->IsActiveCached())
            {
                pFeature->ProcessTick();
            }
        }

        for (CVehicle *pVeh : CPools::ms_pVehiclePool)
        {
            if (!pVeh || pVeh->m_fHealth <= 0.0f) continue;

            for (auto *pFeature : s_ActiveVehicleFeatures)
            {
                if (pFeature->IsActiveCached())
                {
                    pFeature->ProcessVehicle(pVeh);
                }
            }
        }
    };
    Studio::Init();
}

void ModelExtras::Reload()
{
    gConfig.data.clear();
    gConfig.SetIniPath();
    Studio::PreserveRestartSettings();
    ReloadConfig();
    AudioMgr::ReloadConfig();
    RenderUtil::ReloadConfig();
    LightsConfig::Get().InitConfig();
    ModelInfoMgr::ReloadConfig();
    ReloadModels();
    static std::string msg = "~g~ModelExtras:~w~ Config reloaded";
    CMessages::AddMessageWithString(const_cast<char*>(msg.c_str()), 3000, false, nullptr, true);
    LOG(INFO) << "[Core] Configuration reloaded successfully.";
    Studio::FilesReloaded();
}

void ModelExtras::ReloadModels() {
    std::unordered_map<int, nlohmann::json> previous;
    if (CPools::ms_pVehiclePool) for (auto *vehicle : CPools::ms_pVehiclePool)
        if (vehicle && !previous.contains(vehicle->m_nModelIndex))
            previous.emplace(vehicle->m_nModelIndex, DataMgr::Get(vehicle->m_nModelIndex));
    Carcols::ClearConfigs();
    DataMgr::Init();
    for (const auto &feature : m_Features) if (feature) feature->ReloadConfig();
    StudioLive::ApplyIni("LIGHTS", "LightCoronaSize");
    // Reuse discovered nodes. Re-running FindDummies duplicates animations and randomizes gauges.
    for (const auto &[model, before] : previous)
        StudioLive::ApplyModel(model, before, DataMgr::Get(model));
}
