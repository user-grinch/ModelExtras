#include "pch.h"
#include "sirens.h"
#include <common.h>
#include <CShadows.h>
#include <rwcore.h>
#include <rpworld.h>
#include <CPointLights.h>
#include "defines.h"
#include "core/fileconverter.h"
#include "lights/lights.h"
#include "utils/audiomgr.h"
#include "utils/util.h"
#include "utils/datamgr.h"
#include "enums/materialtype.h"
#include "utils/meevents.h"
#include <CPools.h>
#include <CAEVehicleAudioEntity.h>

static bool g_bSirensRequireEngine = false;

bool VehicleSiren::GetSirenState()
{
	if (!CBaseFeature::IsEnabled(eFeatureMatrix::SirenLights)) return false;
	if (g_bSirensRequireEngine && vehicle && Util::IsEngineOff(vehicle))
	{
		return false;
	}
	return (Mute == false) ? (vehicle ? vehicle->bSirenOrAlarm : false) : (true);
}

bool IsValidSirenVehicle(RwFrame *pFrame)
{
	if (!pFrame) return false;
	std::string_view name = GetSafeFrameNodeName(pFrame);
	if (name.starts_with("siren") || name.starts_with("light_em"))
	{
		return true;
	}

	if (RwFrame *newFrame = pFrame->child)
	{
		if (IsValidSirenVehicle(newFrame)) return true;
	}
	if (RwFrame *newFrame = pFrame->next)
	{
		if (IsValidSirenVehicle(newFrame)) return true;
	}
	return false;
}

bool Sirens::hkUsesSiren(std::function<hkUsesSirenFunc> originalCall, CVehicle* ptr)
{
	if (!ptr) return false;
	if (!m_bEnabled) return originalCall(ptr);
	auto &data = m_VehData.Get(ptr);
	if (!data.bUsesSirenChecked && ptr->m_pRwClump)
	{
		data.vehicle = ptr;
		data.bUsesSiren = IsValidSirenVehicle(reinterpret_cast<RwFrame *>(ptr->m_pRwClump->object.parent));
		data.bUsesSirenChecked = true;
	}

	if (modelData.contains(ptr->m_nModelIndex) && data.bUsesSiren)
	{
		ptr->m_vehicleAudio.m_bModelWithSiren = true;
		return true;
	}
	
	return originalCall(ptr);
}

static uint32_t g_nSirenKey = VK_L;

void Sirens::ReloadConfig()
{
	CBaseFeature::ReloadConfig();
	m_bEnabled = m_bActive;
	g_nSirenKey = gConfig.ReadInteger("KEYS", "SirenLightKey", VK_L);
	g_bSirensRequireEngine = gConfig.ReadBoolean("LIGHTS", "SirensRequireEngine", false);
}

void Sirens::Reload(CVehicle *pVeh)
{
	ReloadConfig();
	if (!pVeh) {
		return;
	}
	int model = pVeh->m_nModelIndex;
	auto itModel = modelData.find(model);
	if (itModel != modelData.end()) {
		delete itModel->second;
		modelData.erase(itModel);
	}
	auto &data = m_VehData.Get(pVeh);
	data = VehicleSiren(pVeh);
	EventCtor(pVeh);
	DataMgr::Reload(model);
}

void __cdecl Sirens::hkAddPointLights(unsigned char lightType, CVector point, CVector direction, float radius, float red, float green, float blue, unsigned char fogType, bool generateExtraShadows, CEntity *entityAffected)
{
    // Both CAutomobile::PreRender (0x6AB80F) and CBike::PreRender (0x6BD641) keep CVehicle* this in esi.
    CVehicle *vehicle = nullptr;
    __asm mov vehicle, esi

    if (m_bEnabled && vehicle && modelData.contains(vehicle->m_nModelIndex))
    {
        return;
    }

    // SkyGfx renders the vanilla siren point light bright enough that it tints the
    // vehicle and whatever is beside it. Adapted models already skip it above.
    static bool bSkyGfx = GetModuleHandle("skygfx.asi") != nullptr;
    if (bSkyGfx)
    {
        return;
    }

    CPointLights::AddLight(lightType, point, direction, radius, red, green, blue, fogType, generateExtraShadows, entityAffected);
}

static std::optional<CRGBA> ParseSirenColorHelper(nlohmann::json val)
{
	if (val.is_string())
	{
		std::string str = val.get<std::string>();
		if (VehicleSirenData::ReferenceColors.contains(str))
		{
			val = VehicleSirenData::ReferenceColors[str];
		}
		else
		{
			std::string hexStr = str;
			if (hexStr.length() >= 6)
			{
				if (hexStr[0] == '#') hexStr = hexStr.substr(1);
				else if (hexStr.rfind("0x", 0) == 0 || hexStr.rfind("0X", 0) == 0) hexStr = hexStr.substr(2);
				if (hexStr.length() == 6 || hexStr.length() == 8)
				{
					unsigned int hexVal = 0;
					std::stringstream ss;
					ss << std::hex << hexStr;
					if (ss >> hexVal)
					{
						if (hexStr.length() == 6)
							return CRGBA((hexVal >> 16) & 0xFF, (hexVal >> 8) & 0xFF, hexVal & 0xFF, 255);
						else
							return CRGBA((hexVal >> 24) & 0xFF, (hexVal >> 16) & 0xFF, (hexVal >> 8) & 0xFF, hexVal & 0xFF);
					}
				}
			}
			return std::nullopt;
		}
	}
	if (val.is_object())
	{
		uint8_t r = val.value("red", val.value("r", 255));
		uint8_t g = val.value("green", val.value("g", 255));
		uint8_t b = val.value("blue", val.value("b", 255));
		uint8_t a = val.value("alpha", val.value("a", 255));
		return CRGBA(r, g, b, a);
	}
	if (val.is_array() && val.size() >= 3)
	{
		return CRGBA(val[0].get<uint8_t>(), val[1].get<uint8_t>(), val[2].get<uint8_t>(),
		             val.size() >= 4 ? val[3].get<uint8_t>() : 255);
	}
	return std::nullopt;
}

VehicleSirenMaterial::VehicleSirenMaterial(std::string_view state, int material, const nlohmann::json &jsonRaw)
{
	nlohmann::json json = jsonRaw;
	if (json.size() == 0)
	{
		LOG_VERBOSE("[Sirens] Model {} siren configuration exception!", Sirens::CurrentModel);
		return;
	}

	if (json.contains("reference"))
	{
		std::vector<std::string> references;

		if (json["reference"].is_string())
			references.push_back(json["reference"]);
		else if (json["reference"].is_array())
		{
			for (nlohmann::json::iterator reference = json["reference"].begin(); reference != json["reference"].end(); ++reference)
			{
				if (reference.value().is_string())
					references.push_back(reference.value());
				else
					LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, reference array property is not an string!", Sirens::CurrentModel, state, material);
			}
		}
		else
			LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, reference property is not an array or string!", Sirens::CurrentModel, state, material);

		if (references.size() != 0)
		{
			for (std::vector<std::string>::iterator ref = references.begin(); ref != references.end(); ++ref)
			{
				if (VehicleSirenData::References.contains((*ref)))
				{
					for (nlohmann::json::iterator reference = VehicleSirenData::References[(*ref)].begin(); reference != VehicleSirenData::References[(*ref)].end(); ++reference)
					{
						if (json.contains(reference.key()))
						{
							if (json[reference.key()].is_object())
							{
								nlohmann::json object = reference.value();

								for (nlohmann::json::iterator objectReference = object.begin(); objectReference != object.end(); ++objectReference)
								{
									if (json[reference.key()].contains(objectReference.key()))
										continue;

									json[reference.key()][objectReference.key()] = objectReference.value();
								}
							}

							continue;
						}

						json[reference.key()] = reference.value();
					}
				}
				else
					LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, reference array property '{}' is not an recognized reference!", Sirens::CurrentModel, state, material, (*ref));
			}
		}
	}

	if (json.contains("size"))
	{
		if (json["size"].is_number())
			Size = json["size"];
		else
			LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, size property is not an acceptable number!", Sirens::CurrentModel, state, material);
	}

	if (json.contains("diffuse"))
	{
		if (json["diffuse"].is_boolean())
			Diffuse.Color = json["diffuse"];
		else if (json["diffuse"].is_object())
		{
			if (json["diffuse"].contains("color"))
			{
				if (json["diffuse"]["color"].is_boolean())
					Diffuse.Color = json["diffuse"]["color"];
				else
					LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, diffuse property color is not an boolean!", Sirens::CurrentModel, state, material);
			}

			if (json["diffuse"].contains("transparent"))
			{
				if (json["diffuse"]["transparent"].is_boolean())
					Diffuse.Transparent = json["diffuse"]["transparent"];
				else
					LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, diffuse property transparent is not an boolean!", Sirens::CurrentModel, state, material);
			}
		}
		else
			LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, diffuse property is not an boolean or object!", Sirens::CurrentModel, state, material);
	}

	if (json.contains("radius"))
	{
		if (json["radius"].is_number())
			Radius = json["radius"];
		else
			LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, radius property is not an acceptable number!", Sirens::CurrentModel, state, material);
	}

	if (json.contains("color"))
	{
		auto parsedCol = ParseSirenColorHelper(json["color"]);
		if (parsedCol)
		{
			Color = *parsedCol;
			DefaultColor = Color;
		}
		else
			LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, color property is not an object!", Sirens::CurrentModel, state, material);
	}

	if (json.contains("color_off"))
	{
		auto parsedOff = ParseSirenColorHelper(json["color_off"]);
		if (parsedOff)
		{
			ColorOff = *parsedOff;
		}
	}

	if (json.contains("state"))
	{
		if (json["state"].is_boolean() || json["state"].is_number())
		{
			bool state = (json["state"].is_boolean()) ? ((bool)json["state"]) : (((json["state"] == 0) ? (false) : (true)));

			State = state;

			StateDefault = state;
		}
		else
			LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, state property is not an boolean or number!", Sirens::CurrentModel, state, material);
	}

	if (json.contains("colors"))
	{
		if (json["colors"].is_array())
		{
			for (nlohmann::json::iterator pattern = json["colors"].begin(); pattern != json["colors"].end(); ++pattern)
			{
				nlohmann::json value = pattern.value();

				if (!value.is_array())
				{
					LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, colors array property is not an array!", Sirens::CurrentModel, state, material);

					continue;
				}

				if (value.size() != 2)
				{
					LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, colors array property is not an array with a pair value of delay and color!", Sirens::CurrentModel, state, material);

					continue;
				}

				if (!value[0].is_number())
				{
					LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, colors delay is not a number!", Sirens::CurrentModel, state, material);
					continue;
				}

				uint64_t time = value[0];

				if (auto parsedColor = ParseSirenColorHelper(value[1]))
				{
					RwRGBA color{ parsedColor->r, parsedColor->g, parsedColor->b, parsedColor->a };
					Colors.push_back(std::make_pair(time, color));
					ColorTotal += time;
				}
				else
					LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, colors array property does not contain a valid color!", Sirens::CurrentModel, state, material);
			}
		}
		else
			LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, colors property is not an array!", Sirens::CurrentModel, state, material);
	}

	if (json.contains("pattern"))
	{
		if (json["pattern"].is_array())
		{
			for (nlohmann::json::iterator pattern = json["pattern"].begin(); pattern != json["pattern"].end(); ++pattern)
			{
				nlohmann::json value = pattern.value();

				if (value.is_array())
				{
					if (value.size() < 2)
					{
						LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, pattern array property is an array but does not contain an iteration and pattern setting!", Sirens::CurrentModel, state, material);

						continue;
					}

					for (int count = 0; count < value[0]; count++)
					{
						for (nlohmann::json::iterator vector = ++value.begin(); vector != value.end(); ++vector)
						{
							int time = vector.value();

							Pattern.push_back(time);

							PatternTotal += time;
						}
					}

					continue;
				}
				else if (value.is_number())
				{
					int time = pattern.value();

					Pattern.push_back(time);

					PatternTotal += time;
				}
				else
					LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, pattern array property is not an array or number!", Sirens::CurrentModel, state, material);
			}
		}
		else
			LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, pattern property is not an array!", Sirens::CurrentModel, state, material);
	}

	if (json.contains("texture") && json["texture"].is_string())
	{
		CoronaType = RenderUtil::ParseCoronaType(json["texture"].get<std::string>());
	}
	else if (json.contains("corona") && json["corona"].is_object() && json["corona"].contains("texture") && json["corona"]["texture"].is_string())
	{
		CoronaType = RenderUtil::ParseCoronaType(json["corona"]["texture"].get<std::string>());
	}

	if (json.contains("type"))
	{
		if (json["type"].is_string())
		{
			Type = GetLightingMode(json["type"]);
			if (Type == eLightingMode::Rotator && json.contains("rotator"))
			{
				if (json["rotator"].is_object())
					Rotator = new VehicleSirenRotator(json["rotator"]);
				else
					LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, rotator property is not an object!", Sirens::CurrentModel, state, material);
			}
		}
		else
			LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, type property is not a string!", Sirens::CurrentModel, state, material);
	}

	if (json.contains("pointlight"))
	{
		if (json["pointlight"].is_boolean())
		{
			PointLight.Enabled = json["pointlight"].get<bool>();
		}
		else if (json["pointlight"].is_object())
		{
			if (json["pointlight"].contains("enabled") && json["pointlight"]["enabled"].is_boolean())
			{
				PointLight.Enabled = json["pointlight"]["enabled"].get<bool>();
			}
			if (json["pointlight"].contains("intensity") && json["pointlight"]["intensity"].is_number())
			{
				PointLight.Intensity = json["pointlight"]["intensity"].get<float>();
			}
			if (json["pointlight"].contains("size") && json["pointlight"]["size"].is_number())
			{
				PointLight.Size = json["pointlight"]["size"].get<float>();
			}
			if (json["pointlight"].contains("distance") && json["pointlight"]["distance"].is_number())
			{
				PointLight.Distance = json["pointlight"]["distance"].get<float>();
			}
		}
	}

	if (json.contains("shadow"))
	{
		if (json["shadow"].is_object())
		{
			if (json["shadow"].contains("angleoffset"))
			{
				if (json["shadow"]["angleoffset"].is_number())
				{
					Shadow.AngleOffset = json["shadow"]["angleoffset"];
				}
				else
				{
					LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, shadow object property type is not an acceptable number or string!", Sirens::CurrentModel, state, material);
				}
			}

			if (json["shadow"].contains("type"))
			{
				if (json["shadow"]["type"].is_string())
				{
					Shadow.Type = NormalizeShadowTypeName(json["shadow"]["type"].get<std::string>());
				}
				else if (json["shadow"]["type"].is_number())
				{
					Shadow.Type = GetShadowTypeName(json["shadow"]["type"].get<int>());
				}
				else
				{
					LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, shadow object property type is not an acceptable number or string!", Sirens::CurrentModel, state, material);
				}
			}

			if (json["shadow"].contains("size"))
			{
				if (json["shadow"]["size"].is_number())
				{
					Shadow.Size = json["shadow"]["size"];
				}
				else
				{
					LOG_VERBOSE("[Sirens] Model {} has wrong shadow size. Using default value!", Sirens::CurrentModel);
				}
			}

			if (json["shadow"].contains("offset"))
			{
				if (json["shadow"]["offset"].is_number())
					Shadow.Offset = json["shadow"]["offset"];
				else
					LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, shadow object property offset is not an acceptable number!", Sirens::CurrentModel, state, material);
			}
		}
		else
		{
			LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, shadow property is not an object!", Sirens::CurrentModel, state, material);
		}
	}

	if (json.contains("delay"))
	{
		if (json["delay"].is_number())
			Delay = json["delay"];
		else
			LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, delay property is not an acceptable number!", Sirens::CurrentModel, state, material);
	}

	if (json.contains("inertia"))
	{
		if (json["inertia"].is_number())
			Inertia = json["inertia"];
		else
			LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, inertia property is not an acceptable number!", Sirens::CurrentModel, state, material);
	}

	for (const char *ivfKey : {"imvehft", "ImVehFt"})
	{
		if (json.contains(ivfKey))
		{
			if (json[ivfKey].is_boolean())
				ImVehFt = json[ivfKey].get<bool>();
			else if (json[ivfKey].is_number())
				ImVehFt = (json[ivfKey].get<int>() != 0);
			else
				LOG_VERBOSE("[Sirens] Model {} siren configuration exception! State '{}' material {}, ImVehFt property is not a boolean or number!", Sirens::CurrentModel, state, material);
			break;
		}
	}

	Validate = Type != eLightingMode::Rotator || Rotator != nullptr;
};

VehicleSirenState::VehicleSirenState(std::string_view state, const nlohmann::json &json)
{
	Name = std::string(state);

	Paintjob = -1;

	if (json.size() == 0)
	{
		LOG_VERBOSE("[Sirens] Failed to set up state {}, could not find any keys in the manifest!", state);

		return;
	}

	for (nlohmann::json::const_iterator material = json.begin(); material != json.end(); ++material)
	{
		if (material.key() == "paintjob")
		{
			Paintjob = material.value();

			continue;
		}

		if (material.key() == "audio" || material.key() == "sound")
		{
			if (material.value().is_string())
			{
				Sound = material.value().get<std::string>();
			}
			continue;
		}

		if (material.key().empty() || !std::isdigit(material.key()[0]))
		{
			continue;
		}

		int materialIndex = std::stoi(material.key());

		Materials[materialIndex] = new VehicleSirenMaterial(state, materialIndex, material.value());

		if (!Materials[materialIndex]->Validate)
		{
			delete Materials[materialIndex];
			Materials.erase(materialIndex);

			LOG_VERBOSE("[Sirens] Failed to set up state {}'s material {}, could not configure object from manifest!", state, material.key());

			continue;
		}
	}

	Validate = !Materials.empty() || !Sound.empty();
};

VehicleSirenData::VehicleSirenData(const nlohmann::json &json)
{
	if (json.size() == 0)
	{
		LOG_VERBOSE("[Sirens] Failed to set up states, could not find any keys in the manifest!");
		return;
	}

	VehicleSirenData::References.clear();
	VehicleSirenData::ReferenceColors.clear();

	const nlohmann::json &states = json.contains("states") ? json["states"] : json;

	if (json.contains("references"))
	{
		const nlohmann::json &references = json["references"];

		for (nlohmann::json::const_iterator reference = references.begin(); reference != references.end(); ++reference)
		{
			std::string key = reference.key();

			const nlohmann::json &value = reference.value();

			if (key == "colors")
			{
				for (nlohmann::json::const_iterator color = value.begin(); color != value.end(); ++color)
				{
					VehicleSirenData::ReferenceColors[color.key()] = color.value();
				}

				continue;
			}

			VehicleSirenData::References[key] = value;
		}
	}

	if (states.is_object())
	{
		for (nlohmann::json::const_iterator stateObject = states.begin(); stateObject != states.end(); ++stateObject)
		{
			if (stateObject.key() == "references" || stateObject.key() == "imvehft" || !stateObject.value().is_object())
			{
				continue;
			}

			VehicleSirenState *state = new VehicleSirenState(stateObject.key(), stateObject.value());

			if (!state->Validate)
			{
				LOG_VERBOSE("[Sirens] Failed to set up state {}, could not configure object from manifest!", stateObject.key());
				delete state;
				continue;
			}

			States.push_back(state);
		}
	}
	else if (states.is_array())
	{
		int idx = 0;
		for (nlohmann::json::const_iterator stateObject = states.begin(); stateObject != states.end(); ++stateObject, ++idx)
		{
			VehicleSirenState *state = new VehicleSirenState(std::to_string(idx), stateObject.value());

			if (!state->Validate)
			{
				LOG_VERBOSE("[Sirens] Failed to set up state {}, could not configure object from manifest!", idx);
				delete state;
				continue;
			}

			States.push_back(state);
		}
	}

	Validate = !States.empty();
};

void Sirens::Parse(const nlohmann::json &data, int model)
{
	if (!data.contains("sirens")) {
		auto it = modelData.find(model);
		if (it != modelData.end()) {
			delete it->second;
			modelData.erase(it);
		}
		return;
	}
	if (data.contains("sirens"))
	{
		CurrentModel = model;
		auto it = modelData.find(CurrentModel);
		if (it != modelData.end()) {
			delete it->second;
			modelData.erase(it);
		}

		const auto &sirensJson = data["sirens"];
		auto *pNewData = new VehicleSirenData(sirensJson);

		bool rootImVehFt = false;
		for (const char *ivfKey : {"imvehft", "ImVehFt"})
		{
			if (sirensJson.contains(ivfKey))
			{
				if (sirensJson[ivfKey].is_boolean())
					rootImVehFt = sirensJson[ivfKey].get<bool>();
				else if (sirensJson[ivfKey].is_number())
					rootImVehFt = (sirensJson[ivfKey].get<int>() != 0);
				break;
			}
		}

		bool anyMatImVehFt = false;
		for (auto *st : pNewData->States)
		{
			for (const auto &[k, mat] : st->Materials)
			{
				if (mat && mat->ImVehFt)
				{
					anyMatImVehFt = true;
					break;
				}
			}
			if (anyMatImVehFt) break;
		}

		pNewData->isImVehFtSiren = rootImVehFt || anyMatImVehFt;
		if (!rootImVehFt && anyMatImVehFt)
		{
			// AVS configs with per-material ImVehFt use IVF RGB-slot indices (240..255); map to 1..16 so light_em<id> and red-channel encoding match.
			for (auto *st : pNewData->States)
			{
				bool hasHighKey = false;
				bool hasLowKey = false;
				for (const auto &[k, mat] : st->Materials)
				{
					if (k >= 240 && k <= 255) hasHighKey = true;
					if (k >= 1 && k <= 16) hasLowKey = true;
				}
				if (hasHighKey && !hasLowKey)
				{
					std::map<int, VehicleSirenMaterial *> remapped;
					for (auto &[k, mat] : st->Materials)
					{
						int newKey = (k >= 240 && k <= 255) ? (256 - k) : k;
						if (!remapped.contains(newKey))
							remapped[newKey] = mat;
						else
							delete mat;
					}
					st->Materials = std::move(remapped);
				}
			}
		}

		if (!pNewData->Validate)
		{
			LOG_VERBOSE("[Sirens] Failed to read siren configuration, cannot configure JSON manifest!");
			delete pNewData;
		}
		else
		{
			modelData[CurrentModel] = pNewData;
		}
	}
}

void Sirens::RegisterDummy(CVehicle *vehicle, RwFrame *frame, const std::string_view nodeName)
{
    if (!vehicle || !frame || !modelData.contains(vehicle->m_nModelIndex)) return;
    auto &data = m_VehData.Get(vehicle);
    data.vehicle = vehicle;
    int id = Util::GetDigitsAfter(nodeName, "siren_").value_or(-1);
    id = Util::GetDigitsAfter(nodeName, "siren").value_or(id);
    id = Util::GetDigitsAfter(nodeName, "light_em").value_or(id);
    if (id != -1) {
        DummyConfig config;
        config.pVeh = vehicle;
        config.frame = frame;
        config.lightType = eMaterialType::SirenLight;
        data.Dummies[id].push_back(new VehicleDummy(config));
    }
}

void Sirens::EnsureDummies(CVehicle *vehicle)
{
    if (!vehicle || !vehicle->m_pRwClump || !modelData.contains(vehicle->m_nModelIndex)) return;
    auto &data = m_VehData.Get(vehicle);
    if (!data.Dummies.empty()) return;
    const auto visit = [&](auto &&self, RwFrame *frame) -> void {
        for (; frame; frame = frame->next) {
            RegisterDummy(vehicle, frame, GetSafeFrameNodeName(frame));
            self(self, frame->child);
        }
    };
    visit(visit, RpClumpGetFrame(vehicle->m_pRwClump));
}

void Sirens::EventCtor(CVehicle *pVeh)
{
	if (Sirens::modelData.contains(pVeh->m_nModelIndex))
	{
		auto &data = m_VehData.Get(pVeh);
		data.vehicle = pVeh;
	}
}

int GetSirenIndex(CVehicle *pVeh, RpMaterial *pMat)
{
	int model = pVeh->m_nModelIndex;
	if (Sirens::modelData.contains(model))
	{
		if (Sirens::modelData[model]->isImVehFtSiren)
		{
			return 256 - pMat->color.red; // 256 is correct, not 255
		}
		else
		{
			return pMat->color.red;
		}
	}
	return -1;
}

void __fastcall Sirens::hkUsesSirenAudio(CAEVehicleAudioEntity* pThis, void* edx, bool* pbSiren, bool* pbAlarm, class cVehicleParams* pParams)
{
	reinterpret_cast<void(__thiscall*)(CAEVehicleAudioEntity*, bool*, bool*, cVehicleParams*)>(0x4F62A0)(pThis, pbSiren, pbAlarm, pParams);
	if (pThis && pbSiren)
	{
		CVehicle* pVeh = (CVehicle*)pThis->m_pEntity;
		if (pVeh && pVeh->m_nType == ENTITY_TYPE_VEHICLE && Sirens::IsPlayingCustomSiren(pVeh))
		{
			*pbSiren = false;
			if (pThis->m_pSirenSound)
			{
				reinterpret_cast<void(__thiscall*)(CAESound*)>(0x4EF850)(pThis->m_pSirenSound);
				pThis->m_pSirenSound = nullptr;
			}
			if (pThis->m_pPoliceSirenSound)
			{
				reinterpret_cast<void(__thiscall*)(CAESound*)>(0x4EF850)(pThis->m_pPoliceSirenSound);
				pThis->m_pPoliceSirenSound = nullptr;
			}
			pThis->m_bSirenOrAlarmPlaying = false;
		}
	}
}

void __fastcall Sirens::hkServiceHornOrSiren(CAEVehicleAudioEntity* pThis, void* edx, bool bHorn, bool bSiren, bool bAlarm, class cVehicleParams* pParams)
{
	if (pThis)
	{
		CVehicle* pVeh = (CVehicle*)pThis->m_pEntity;
		if (pVeh && pVeh->m_nType == ENTITY_TYPE_VEHICLE && Sirens::IsPlayingCustomSiren(pVeh))
		{
			if (pThis->m_pSirenSound)
			{
				reinterpret_cast<void(__thiscall*)(CAESound*)>(0x4EF850)(pThis->m_pSirenSound);
				pThis->m_pSirenSound = nullptr;
			}
			if (pThis->m_pPoliceSirenSound)
			{
				reinterpret_cast<void(__thiscall*)(CAESound*)>(0x4EF850)(pThis->m_pPoliceSirenSound);
				pThis->m_pPoliceSirenSound = nullptr;
			}
			bSiren = false;
			pThis->m_bSirenOrAlarmPlaying = false;
		}
	}
	reinterpret_cast<void(__thiscall*)(CAEVehicleAudioEntity*, bool, bool, bool, cVehicleParams*)>(0x4F99D0)(pThis, bHorn, bSiren, bAlarm, pParams);
}

bool Sirens::IsSirenMaterialTransparent(CVehicle *pVeh, int matIdx)
{
	if (!m_bEnabled || !pVeh || matIdx < 0)
	{
		return false;
	}
	auto it = modelData.find(pVeh->m_nModelIndex);
	if (it == modelData.end() || !it->second)
	{
		return false;
	}
	auto &data = m_VehData.Get(pVeh);
	int curState = data.GetCurrentState();
	if (curState < 0 || static_cast<size_t>(curState) >= it->second->States.size())
	{
		return false;
	}
	const auto *state = it->second->States[curState];
	if (!state)
	{
		return false;
	}
	auto mIt = state->Materials.find(matIdx);
	return (mIt != state->Materials.end() && mIt->second && mIt->second->Diffuse.Transparent);
}

static float CalculateRotatorAngle(const VehicleSirenMaterial *material, uint64_t time);

void Sirens::Init()
{
    if (!m_bActive) return;
	DataMgr::RegisterListener("sirens", [](int model, const nlohmann::json &data) {
		Sirens::Parse(data, model);
	});

	ReloadConfig();

	ModelInfoMgr::RegisterMaterial([](CVehicle *pVeh, RpMaterial *pMat)
								   {
		if (!m_bEnabled) {
			return eMaterialType::UnknownMaterial;
		}
		CRGBA col = *reinterpret_cast<CRGBA *>(RpMaterialGetColor(pMat));

		if (pMat && modelData.contains(pVeh->m_nModelIndex)) {
			bool isIVFSiren = modelData[pVeh->m_nModelIndex]->isImVehFtSiren;

			if (isIVFSiren) {
				if (col.r >= 240 && col.g == 0 && col.b == 0) {
					return eMaterialType::SirenLight;
				}
			} else {
				// The red channel carries the siren index, so a plain white material
				// (255, 255, 255) reads as index 255 and every ordinary material on the
				// model gets claimed as a siren light. Besides being shaded like an unlit
				// light, each one takes a slot in the game's fixed material restore list,
				// and a model carrying a few hundred materials runs that list past its end
				// into the texture pointers kept right after it, which the renderer then
				// faults on. Configurations number sirens upwards from 1, so only honour
				// 255 when one actually asks for it.
				if (col.r > 0 && col.g == 255 && col.b == 255) {
					if (col.r != 255) {
						return eMaterialType::SirenLight;
					}

					for (auto* state : modelData[pVeh->m_nModelIndex]->States) {
						if (state->Materials.contains(255)) {
							return eMaterialType::SirenLight;
						}
					}
				}
			}
		}
		return eMaterialType::UnknownMaterial; });

	ModelInfoMgr::RegisterMaterialColProvider([](CVehicle *pVeh, RpMaterial *pMat, eMaterialType type)
	{
		if (type == eMaterialType::SirenLight) {
			int matIdx = GetSirenIndex(pVeh, pMat);

			if (matIdx != - 1) {
				auto &data = m_VehData.Get(pVeh);
				data.vehicle = pVeh;
				int curState = data.GetCurrentState();

				if (curState >= 0 && static_cast<size_t>(curState) < modelData[pVeh->m_nModelIndex]->States.size()) {
					auto& state = modelData[pVeh->m_nModelIndex]->States[curState];
					if (state->Materials.contains(matIdx)) {
						const auto *matCfg = state->Materials[matIdx];
						if (modelData[pVeh->m_nModelIndex]->isImVehFtSiren) {
							CRGBA onCol = matCfg->Color;
							CRGBA offCol = matCfg->ColorOff.value_or(matCfg->Color);
							return MatStateColor{onCol, offCol};
						}
						CRGBA onCol = matCfg->Diffuse.Color ? matCfg->Color : DEFAULT_MAT_COL;
						CRGBA offCol = matCfg->ColorOff.value_or(DEFAULT_MAT_COL);
						return MatStateColor{onCol, offCol};
					}
				}
			}
		}
		return MatStateColor{DEFAULT_MAT_COL, DEFAULT_MAT_COL};
	});

	ModelInfoMgr::RegisterDummy(RegisterDummy);

	ModelInfoMgr::RegisterReset([](CVehicle *pVeh) {
		m_VehData.Get(pVeh).ClearDummies();
	});

	Events::vehicleCtorEvent += [](CVehicle *pVeh)
	{
		EventCtor(pVeh);
	};

	Events::processScriptsEvent += []()
	{
		if (!m_bEnabled) return;
		CVehicle *vehicle = FindPlayerVehicle(-1, false);
		if (vehicle)
		{
			static size_t prev = 0;
			size_t now = CTimer::m_snTimeInMilliseconds;

			if (now - prev > 300.0f)
			{
				bool triggered = false;
				if (Util::IsKeyPressed(g_nSirenKey))
				{
					triggered = true;
					int model = vehicle->m_nModelIndex;

					if (modelData.contains(model))
					{
						auto &data = m_VehData.Get(vehicle);
						data.vehicle = vehicle;
						data.Mute = !data.Mute;

						if (data.Mute)
							vehicle->bSirenOrAlarm = false;

						AudioMgr::PlaySwitchSound();
					}
				}

				if (Util::IsKeyPressed(VK_R))
				{
					triggered = true;
					int model = vehicle->m_nModelIndex;

					if (modelData.contains(model))
					{
						auto &data = m_VehData.Get(vehicle);
						data.vehicle = vehicle;

						if (data.GetSirenState() && modelData[model]->States.size() > 0)
						{
							int addition = (Util::IsKeyPressed(0x10)) ? (-1) : (1);

							data.State += addition;

							if (data.State == (int)modelData[model]->States.size())
								data.State = 0;

							if (data.State == -1)
								data.State = (int)modelData[model]->States.size() - 1;

							while (modelData[model]->States[data.State]->Paintjob != -1 && modelData[model]->States[data.State]->Paintjob != vehicle->GetRemapIndex())
							{
								data.State += (Util::IsKeyPressed(0x10)) ? (-1) : (1);

								if (data.State == (int)modelData[model]->States.size())
								{
									data.State = 0;
									break;
								}
								else if (data.State == -1)
								{
									data.State = (int)modelData[model]->States.size() - 1;
									break;
								}
							}
							AudioMgr::PlaySwitchSound();
						}
					}
				}
				if (triggered)
				{
					prev = now;
				}
			}
			bool bCtrl = Util::IsKeyPressed(VK_CONTROL) || Util::IsKeyPressed(VK_LCONTROL) || Util::IsKeyPressed(VK_RCONTROL);

			for (int number = 0; number < 9; number++)
			{
				if (Util::IsKeyPressed(VK_1 + number))
				{ // 1 -> 9
					int model = vehicle->m_nModelIndex;

					if (modelData.contains(model))
					{
						auto &data = m_VehData.Get(vehicle);
						data.vehicle = vehicle;

						if (data.GetSirenState())
						{
							if (bCtrl)
							{
								int newSound = number;
								if (data.SoundMode != newSound)
								{
									data.SoundMode = newSound;
									AudioMgr::PlaySwitchSound();
								}
							}
							else if (modelData[model]->States.size() > 0)
							{
								int newState = number;

								if ((int)modelData[model]->States.size() > newState && data.State != newState)
								{
									if (modelData[model]->States[newState]->Paintjob == -1 || modelData[model]->States[newState]->Paintjob == vehicle->GetRemapIndex())
									{
										data.State = newState;
										AudioMgr::PlaySwitchSound();
									}
								}
							}
						}
					}
				}
			}
		}

		for (auto pVeh : CPools::ms_pVehiclePool)
		{
			if (!pVeh) continue;
			int model = pVeh->m_nModelIndex;
			if (!modelData.contains(model)) continue;

			auto &data = m_VehData.Get(pVeh);
			data.vehicle = pVeh;

			if (pVeh->m_fHealth <= 0.0f || pVeh->bEngineBroken)
			{
				data.Mute = false;
			}
			else if (pVeh->bSirenOrAlarm)
			{
				data.Mute = false;
			}

			bool bSirenActive = data.GetSirenState() && pVeh->m_fHealth > 0.0f && !pVeh->bEngineBroken && !data.Mute;

			if (!bSirenActive)
			{
				if (data.m_nSirenStream)
				{
					AudioMgr::StopLoopStream(data.m_nSirenStream);
					data.m_nSirenStream = 0;
					data.m_nActiveSirenSoundState = -1;
					data.m_ActiveSirenSoundPath.clear();
					data.m_bPlayingCustomSiren = false;
				}
				continue;
			}

			int curSoundMode = data.SoundMode;
			std::string soundPath;
			if (curSoundMode > 0)
			{
				soundPath = AudioMgr::GetSirenAudioPath(curSoundMode + 1);
			}
			else
			{
				int curState = data.GetCurrentState();
				if (curState >= 0 && static_cast<size_t>(curState) < modelData[model]->States.size())
				{
					auto *state = modelData[model]->States[curState];
					if (!state->Sound.empty())
					{
						std::string rel = "ModelExtras/audio/" + state->Sound;
						soundPath = PLUGIN_PATH((char *)rel.c_str());
					}
				}
				if (soundPath.empty())
				{
					soundPath = AudioMgr::GetSirenAudioPath(1);
				}
			}

			if (!soundPath.empty())
			{
				if (data.m_nActiveSirenSoundState != curSoundMode || data.m_ActiveSirenSoundPath != soundPath || !data.m_nSirenStream)
				{
					if (data.m_nSirenStream)
					{
						AudioMgr::StopLoopStream(data.m_nSirenStream);
					}
					data.m_nSirenStream = AudioMgr::PlayLoopStream(soundPath, pVeh->GetPosition(), 1.0f, 120.0f);
					data.m_nActiveSirenSoundState = curSoundMode;
					data.m_ActiveSirenSoundPath = soundPath;
					data.m_bPlayingCustomSiren = (data.m_nSirenStream != 0);
				}
				else if (data.m_nSirenStream)
				{
					AudioMgr::UpdateLoopStream(data.m_nSirenStream, pVeh->GetPosition(), 1.0f, 120.0f);
				}
			}
			else
			{
				if (data.m_nSirenStream)
				{
					AudioMgr::StopLoopStream(data.m_nSirenStream);
					data.m_nSirenStream = 0;
					data.m_nActiveSirenSoundState = -1;
					data.m_ActiveSirenSoundPath.clear();
					data.m_bPlayingCustomSiren = false;
				}
			}
		}
	};

	ModelInfoMgr::RegisterRender([](CVehicle *vehicle)
	{
		if (!m_bEnabled || !vehicle) {
			return;
		}

		int model = vehicle->m_nModelIndex;

		if (!modelData.contains(model)) {
			return;
		}

		auto &data = m_VehData.Get(vehicle);
		data.vehicle = vehicle;

		for (auto *dummy : data.ActiveRotators) {
			if (dummy) {
				dummy->ResetAngle();
			}
		}
		data.ActiveRotators.clear();

		if (vehicle->m_fHealth <= 0.0f) {
			return;
		}

		bool sirenState = data.GetSirenState();
		uint64_t time = static_cast<uint64_t>(CTimer::m_snTimeInMilliseconds);
		int curState = data.GetCurrentState();
		if (curState < 0 || static_cast<size_t>(curState) >= modelData[model]->States.size()) {
			return;
		}
		VehicleSirenState* state = modelData[model]->States[curState];
		if (data.SirenState == false && sirenState == true) {
			data.SirenState = true;

			if (data.Delay != 0) {
				data.Delay = 0;
			}

			for (auto& mat : state->Materials) {
				mat.second->ColorTime = time;
				mat.second->PatternTime = time;
				mat.second->InertiaMultiplier = 1.0f;
				if (mat.second->Rotator) {
					mat.second->Rotator->TimeElapse = time;
				}
			}
		}
		else if (data.SirenState == true && sirenState == false) {
			data.SirenState = false;
			for (auto& mat : state->Materials) {
				mat.second->InertiaMultiplier = 1.0f;
			}
		}

		if (!data.GetSirenState() && !data.Trailer) {
			return;
		}

		if (data.Delay == 0) {
			data.Delay = time;
		}

		for (auto& mat : state->Materials) {
			if (mat.second->Type == eLightingMode::Rotator && mat.second->Rotator && mat.second->Rotator->TimeElapse == 0) {
				mat.second->Rotator->TimeElapse = time;
			}

			if (mat.second->Delay != 0) {
				if (time - data.Delay < mat.second->Delay) {
					if (mat.second->Type == eLightingMode::Rotator && mat.second->Rotator) {
						if ((time - mat.second->Rotator->TimeElapse) > mat.second->Rotator->Time) {
							mat.second->Rotator->TimeElapse = time;

							mat.second->ResetColor(time);

							if (mat.second->Rotator->Direction == 2) {
								mat.second->Rotator->Direction = 3;
							}
							else if (mat.second->Rotator->Direction == 3) {
								mat.second->Rotator->Direction = 2;
							}
						}
					}
					continue;
				}
			}

			if (mat.second->ColorTotal != 0) {
				if ((time - mat.second->ColorTime) >= mat.second->Colors[mat.second->ColorCount].first) {
					mat.second->ColorTime = time;
					RwRGBA color = mat.second->Colors[mat.second->ColorCount].second;
					mat.second->Color = { color.red, color.green, color.blue, color.alpha };
					mat.second->ColorCount++;

					if ((size_t)mat.second->ColorCount >= mat.second->Colors.size()) {
						mat.second->ColorCount = 0;
					}
				}
			}

			if (mat.second->UpdateMaterial(time)) {
				if (mat.second->PatternCount >= (int)mat.second->Pattern.size()) {
					for (std::map<int, VehicleSirenMaterial*>::iterator materialReset = state->Materials.begin(); materialReset != state->Materials.end(); ++materialReset) {
						if (mat.second->PatternTotal == materialReset->second->PatternTotal) {
							materialReset->second->ResetMaterial(time);
						}
					}
				}
			}

			if (mat.second->Type == eLightingMode::Rotator && mat.second->Rotator) {
				uint64_t elapsed = time - mat.second->Rotator->TimeElapse;
				if (elapsed > mat.second->Rotator->Time) {
					mat.second->Rotator->TimeElapse = time;
					mat.second->ResetColor(time);

					if (mat.second->Rotator->Direction == 2) {
						mat.second->Rotator->Direction = 3;
					}
					else if (mat.second->Rotator->Direction == 3) {
						mat.second->Rotator->Direction = 2;
					}
				}
			}
		}

		eCoronaFlareType type = (MathUtil::DistanceSquared(vehicle->GetPosition(), TheCamera.GetPosition()) > (30.0f * 30.0f)) ? FLARETYPE_HEADLIGHTS : FLARETYPE_NONE;

		for (auto& mat : state->Materials) {
			if (!mat.second->State) {
				continue;
			}

			if (mat.second->Delay != 0 && time - data.Delay < mat.second->Delay) {
				continue;
			}

			if (mat.second->PatternTotal != 0 && mat.second->Inertia > 0.0001f) {
				float currentTime = static_cast<float>(time - mat.second->PatternTime);
				float patternTotalTime = static_cast<float>(mat.second->Pattern[mat.second->PatternCount]);
				float inertiaFactor = std::clamp(mat.second->Inertia, 0.0f, 1.0f);

				float changeTime = (patternTotalTime / 2.0f) * inertiaFactor;
				mat.second->InertiaMultiplier = 1.0f;

				if (changeTime > 0.0f) {
					if (currentTime < changeTime) {
						mat.second->InertiaMultiplier = std::clamp(currentTime / changeTime, 0.0f, 1.0f);
					}
					else if (currentTime > (patternTotalTime - changeTime)) {
						float fadeOutTime = patternTotalTime - currentTime;
						mat.second->InertiaMultiplier = std::clamp(fadeOutTime / changeTime, 0.0f, 1.0f);
					}
				}
			} else {
				mat.second->InertiaMultiplier = 1.0f;
			}

			int id = 0;
			for (auto& e : data.Dummies[mat.first]) {
				id++;
				EnableDummy((mat.first * 16) + id, e, vehicle, mat.second, type, time);
			}

			float sirenMatFactor = mat.second->InertiaMultiplier;
			if (mat.second->Type == eLightingMode::Rotator && mat.second->Rotator) {
				float rotAngle = CalculateRotatorAngle(mat.second, time);
				float maxAngleMul = 0.0f;
				const CMatrix &basis = RenderUtil::GetVehicleBasisMatrix(vehicle);

				auto calcAngleMul = [&](float baseAngle, const CVector &localPos) {
					float dummyAngle = Util::NormalizeAngle(baseAngle + mat.second->Shadow.AngleOffset + rotAngle);
					maxAngleMul = std::max(maxAngleMul, RenderUtil::CalcDirectionalFactor(basis, localPos, dummyAngle, mat.second->Radius));
				};

				if (!data.Dummies[mat.first].empty()) {
					for (auto& dummy : data.Dummies[mat.first]) {
						if (dummy) calcAngleMul(dummy->Get().rotation.angle, dummy->Get().position);
					}
				} else {
					calcAngleMul(0.0f, CVector(0.0f, 0.0f, 0.0f));
				}
				sirenMatFactor *= maxAngleMul;
			}

			if (sirenMatFactor > 0.001f) {
				ModelInfoMgr::EnableSirenMaterial(vehicle, mat.first, sirenMatFactor);
			}
		}
	});

	using hkUsesSirenHook = injector::function_hooker_thiscall<injector::scoped_call, 0x6D8492, hkUsesSirenFunc>;
	injector::make_static_hook<hkUsesSirenHook>(hkUsesSiren);

	Events::initGameEvent += []
	{
		injector::MakeCALL((void *)0x5002E7, hkUsesSirenAudio, true);
		injector::MakeCALL((void *)0x500366, hkServiceHornOrSiren, true);
		injector::MakeCALL((void *)0x6ABA60, hkRegisterCorona, true);
		injector::MakeCALL((void *)0x6ABB35, hkRegisterCorona, true);
		injector::MakeCALL((void *)0x6ABC69, hkRegisterCorona, true);
		injector::MakeCALL((void *)0x6BD4DD, hkRegisterCorona, true);
		injector::MakeCALL((void *)0x6BD531, hkRegisterCorona, true);
		injector::MakeCALL((void *)0x6AB80F, hkAddPointLights, true);
		injector::MakeCALL((void *)0x6BD641, hkAddPointLights, true);
	};


	MEEvents::vehPreRenderEvent.before += [](CVehicle *pVeh)
	{
		ProcessPointLights(pVeh);
	};


};

void Sirens::hkRegisterCorona(unsigned int id, CEntity *attachTo, unsigned char red, unsigned char green, unsigned char blue, unsigned char alpha, CVector const &posn, float radius, float farClip, eCoronaType coronaType, eCoronaFlareType flaretype, bool enableReflection, bool checkObstacles, int _param_not_used, float angle, bool longDistance, float nearClip, unsigned char fadeState, float fadeSpeed, bool onlyFromBelow, bool reflectionDelay)
{
	CVehicle *vehicle = NULL;

	_asm {
		pushad
		mov vehicle, esi
		popad
	}

	if (m_bEnabled && vehicle && modelData.contains(vehicle->m_nModelIndex))
	{
		return;
	}

	CCoronas::RegisterCorona(id, attachTo, red, green, blue, alpha, posn, radius, farClip, coronaType, flaretype, enableReflection, checkObstacles, _param_not_used, angle, longDistance, nearClip, fadeState, fadeSpeed, onlyFromBelow, reflectionDelay);
}

static float CalculateRotatorAngle(const VehicleSirenMaterial *material, uint64_t time)
{
	if (!material || !material->Rotator)
	{
		return 0.0f;
	}

	uint64_t elapsed = time - material->Rotator->TimeElapse;
	float progress = 0.0f;
	if (material->Rotator->Time > 0)
	{
		if (material->Rotator->Type == 1) // ease
		{
			float normTime = std::clamp(static_cast<float>(elapsed) / static_cast<float>(material->Rotator->Time), 0.0f, 1.0f);
			progress = (1.0f - std::cos(normTime * 3.14159265358979323846f)) * 0.5f;
		}
		else // linear
		{
			progress = static_cast<float>(elapsed) / static_cast<float>(material->Rotator->Time);
		}
	}

	float rotAngle = progress * material->Rotator->Radius;
	float angle = rotAngle;

	if (material->Rotator->Direction == 0) // clockwise
	{
		angle = 360.0f - (rotAngle + material->Rotator->Offset);
	}
	else if (material->Rotator->Direction == 1) // counter-clockwise
	{
		angle = rotAngle + material->Rotator->Offset;
	}
	else if (material->Rotator->Direction == 2) // switch (forward sweep)
	{
		angle += material->Rotator->Offset;
		angle = 360.0f - angle;
	}
	else if (material->Rotator->Direction == 3) // switch (reverse sweep)
	{
		angle += material->Rotator->Offset;
	}

	return Util::NormalizeAngle(angle);
}

void Sirens::EnableDummy(int id, VehicleDummy *dummy, CVehicle *vehicle, VehicleSirenMaterial *material, eCoronaFlareType type, uint64_t time)
{
	auto &data = m_VehData.Get(vehicle);
	data.nLastTickFrame = CTimer::m_FrameCounter;
	dummy->Update();
	CVehicleModelInfo *pModelInfo = static_cast<CVehicleModelInfo *>(GetSafeModelInfo(vehicle->m_nModelIndex));
	if (!pModelInfo || !pModelInfo->m_pVehicleStruct) return;
	CVector position = pModelInfo->m_pVehicleStruct->m_avDummyPos[0];
	CRGBA activeColor = material->Color;

	if (material->Inertia > 0.0001f)
	{
		activeColor.a = static_cast<unsigned char>(std::clamp(static_cast<float>(activeColor.a) * material->InertiaMultiplier, 0.0f, 255.0f));
	}

	DummyConfig *pDummyConfig = &dummy->Get();
	pDummyConfig->shadow.color = pDummyConfig->corona.color = activeColor;
	pDummyConfig->corona.size = material->Size;
	pDummyConfig->corona.textureType = material->CoronaType;
	float dummyAngle = Util::NormalizeAngle(pDummyConfig->rotation.angle + material->Shadow.AngleOffset);

	if (material->Type != eLightingMode::NonDirectional)
	{
		if (material->Type == eLightingMode::Rotator && material->Rotator)
		{
			float angle = CalculateRotatorAngle(material, time);
			dummyAngle = Util::NormalizeAngle(dummyAngle + angle);

			dummy->SetAngle(angle);
			data.ActiveRotators.push_back(dummy);
		}
		if (LightsConfig::Get().bSirenCoronas)
		{
			RenderUtil::RegisterCoronaDirectional(pDummyConfig, dummyAngle, material->Radius, 1.0f, material->Type == eLightingMode::Inversed, LightsConfig::Get().fSirenCoronaDistanceMul);
		}
	}
	else
	{
		if (LightsConfig::Get().bSirenCoronas)
		{
			RenderUtil::RegisterCorona(vehicle, (reinterpret_cast<unsigned int>(vehicle) * 255) + 255 + id, pDummyConfig->position, activeColor, pDummyConfig->corona.size, LightsConfig::Get().fSirenCoronaDistanceMul, material->CoronaType);
		}
	}

	if (LightsConfig::Get().bSirenShadows)
	{
		if (material->Type == eLightingMode::Directional)
		{
			RenderUtil::RegisterShadowDirectional(pDummyConfig, material->Shadow.Type, material->Shadow.Size, material->InertiaMultiplier);
		}
		else
		{
			float shadowAngle = (material->Type == eLightingMode::Inversed) ? Util::NormalizeAngle(dummyAngle + 180.0f) : dummyAngle;
			RenderUtil::RegisterShadow(vehicle, pDummyConfig->position, activeColor, shadowAngle, material->Shadow.Type, {material->Shadow.Size, material->Shadow.Size}, {0.0f, material->Shadow.Offset}, nullptr);
		}
	}
};

void Sirens::ProcessPointLights(CVehicle *pVeh)
{
	extern bool gbLightPointLights;
	extern bool gbSirenPointLights;
	if (!m_bEnabled || !gbLightPointLights || !gbSirenPointLights || !ModelInfoMgr::IsReady(pVeh) || pVeh->m_fHealth <= 0.0f)
	{
		return;
	}

	const float maxDist = gbProperShadersDetected ? 350.0f : 75.0f;
	if (MathUtil::DistanceSquared(pVeh->GetPosition(), TheCamera.GetPosition()) > (maxDist * maxDist))
	{
		return;
	}

	CarUtil::SyncRwFrame(pVeh);

	if (modelData.contains(pVeh->m_nModelIndex))
	{
		auto &data = m_VehData.Get(pVeh);
		data.vehicle = pVeh;
		if (!data.GetSirenState() && !data.Trailer)
		{
			return;
		}

		int model = pVeh->m_nModelIndex;
		int curState = data.GetCurrentState();
		if (curState < 0 || static_cast<size_t>(curState) >= modelData[model]->States.size())
		{
			return;
		}
		VehicleSirenState *state = modelData[model]->States[curState];
		if (!state)
		{
			return;
		}

		uint64_t time = static_cast<uint64_t>(CTimer::m_snTimeInMilliseconds);

		for (auto &mat : state->Materials)
		{
			if (!mat.second || !mat.second->State) continue;

			if (mat.second->Delay != 0 && time - data.Delay < mat.second->Delay)
			{
				continue;
			}

			CRGBA activeColor = mat.second->Color;
			if (mat.second->Inertia > 0.0001f)
			{
				activeColor.a = static_cast<unsigned char>(std::clamp(static_cast<float>(activeColor.a) * mat.second->InertiaMultiplier, 0.0f, 255.0f));
			}

			if (activeColor.a < 10)
			{
				continue;
			}

			if (!mat.second->PointLight.Enabled)
			{
				continue;
			}

			float sirenRadius = 8.5f;
			if (mat.second->Shadow.Size > 0.0f) {
				sirenRadius = mat.second->Shadow.Size * 2.5f;
			} else if (mat.second->Size > 0.0f) {
				sirenRadius = mat.second->Size * 3.0f;
			}
			sirenRadius = std::clamp(sirenRadius, 5.0f, 15.0f) * LightsConfig::Get().fSirenPointLightSizeMul * mat.second->PointLight.Size;

			float intensity = mat.second->PointLight.Intensity * LightsConfig::Get().fPointLightIntensity;
			float r = std::clamp((activeColor.r / 255.0f) * intensity, 0.0f, 1.0f);
			float g = std::clamp((activeColor.g / 255.0f) * intensity, 0.0f, 1.0f);
			float b = std::clamp((activeColor.b / 255.0f) * intensity, 0.0f, 1.0f);

			for (auto &e : data.Dummies[mat.first])
			{
				if (!e) continue;
				e->Update();

				DummyConfig &cfg = e->Get();
				RwFrame *parent = cfg.frame ? RwFrameGetParent(cfg.frame) : nullptr;
				bool isBike = pVeh->m_nVehicleSubClass == VEHICLE_BIKE;
				if (!isBike && (Util::IsFrameDamaged(pVeh, parent) || !FrameUtil::IsOkAtomicVisible(parent)))
				{
					continue;
				}

				const CMatrix &vehMat = RenderUtil::GetVehicleBasisMatrix(pVeh);
				if (mat.second->Type == eLightingMode::NonDirectional)
				{
					CVector plightPos = vehMat * cfg.position;
					CPointLights::AddLight(PLTYPE_POINTLIGHT, plightPos, CVector(0.0f, 0.0f, 0.0f), sirenRadius, r, g, b, 0, false, nullptr);
					continue;
				}

				float dummyAngle = Util::NormalizeAngle(cfg.rotation.angle + mat.second->Shadow.AngleOffset);
				CVector localDir;

				if (mat.second->Type == eLightingMode::Rotator && mat.second->Rotator)
				{
					float angle = CalculateRotatorAngle(mat.second, time);
					dummyAngle = Util::NormalizeAngle(dummyAngle + angle);
					float rad = static_cast<float>(Util::DegToRad(dummyAngle));
					localDir = CVector(-sin(rad), cos(rad), -0.25f);
				}
				else
				{
					if (mat.second->Type == eLightingMode::Inversed)
					{
						dummyAngle += 180.0f;
					}
					float rad = static_cast<float>(Util::DegToRad(dummyAngle));
					localDir = CVector(-sin(rad), cos(rad), -0.25f);
				}
				localDir.Normalize();

				CVector worldDir = vehMat.right * localDir.x + vehMat.up * localDir.y + vehMat.at * localDir.z;
				worldDir.Normalize();

				float pushDist = ((gbProperShadersDetected ? 0.05f : 0.45f) * LightsConfig::Get().fSirenPointLightOffsetMul) + mat.second->PointLight.Distance;
				CVector plightPos = vehMat * (cfg.position + localDir * pushDist);
				CPointLights::AddLight(PLTYPE_SPOTLIGHT, plightPos, worldDir, sirenRadius, r, g, b, 0, false, nullptr);
			}
		}
	}
	else if (pVeh->m_nVehicleSubClass == VEHICLE_BIKE && pVeh->bSirenOrAlarm)
	{
		static bool bSkyGfx = GetModuleHandle("skygfx.asi") != nullptr;
		if (!bSkyGfx)
		{
			uint32_t step = (CTimer::m_snTimeInMilliseconds / 120) % 4;
			const CMatrix &vehMat = pVeh->GetMatrix();
			float intensity = LightsConfig::Get().fPointLightIntensity;
			float bikeSirenRadius = 8.5f * LightsConfig::Get().fSirenPointLightSizeMul;
			float bikeDist = (gbProperShadersDetected ? 0.05f : 0.45f) * LightsConfig::Get().fSirenPointLightOffsetMul;
			if (step == 0 || step == 1)
			{
				CVector localLeft(-0.35f, 0.70f + (bikeDist - 0.45f), 0.45f);
				CVector plightPos = pVeh->TransformFromObjectSpace(localLeft);
				CVector worldDir = vehMat.up - vehMat.at * 0.25f;
				worldDir.Normalize();
				CPointLights::AddLight(PLTYPE_SPOTLIGHT, plightPos, worldDir, bikeSirenRadius, 1.0f * intensity, 0.1f * intensity, 0.1f * intensity, 0, false, nullptr);
			}
			else if (step == 2 || step == 3)
			{
				CVector localRight(0.35f, 0.70f + (bikeDist - 0.45f), 0.45f);
				CVector plightPos = pVeh->TransformFromObjectSpace(localRight);
				CVector worldDir = vehMat.up - vehMat.at * 0.25f;
				worldDir.Normalize();
				CPointLights::AddLight(PLTYPE_SPOTLIGHT, plightPos, worldDir, bikeSirenRadius, 0.1f * intensity, 0.1f * intensity, 1.0f * intensity, 0, false, nullptr);
			}
		}
	}
};

VehicleSiren::VehicleSiren(CVehicle *_vehicle)
{
	vehicle = _vehicle;
	if (!vehicle) return;

	int model = vehicle->m_nModelIndex;
	CVehicleModelInfo *modelInfo = static_cast<CVehicleModelInfo *>(GetSafeModelInfo(model));
	if (modelInfo)
	{
		if (modelInfo->m_nVehicleType == eVehicleType::VEHICLE_HELI || modelInfo->m_nVehicleType == eVehicleType::VEHICLE_PLANE)
			this->Mute = true;

		if (modelInfo->m_nVehicleType == eVehicleType::VEHICLE_TRAILER)
			Trailer = true;
	}

	SirenState = _vehicle->bSirenOrAlarm;
};
