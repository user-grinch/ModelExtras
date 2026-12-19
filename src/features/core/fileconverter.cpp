#include "pch.h"
#include "defines.h"
#include "fileconverter.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <sstream>

#define DEFAULT_SIREN_SHADOW "round"

int Helper_ImVehFtReadColor(std::string input)
{
    if (input.length() == 3 &&
        std::all_of(input.begin(), input.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
    {
        return std::clamp(std::stoi(input), 0, 255);
    }

    std::istringstream stream(input);
    int color = 0;
    stream >> std::hex >> color;
    return std::clamp(color, 0, 255);
}

bool Helper_MoveToBackup(const std::string &src)
{
    std::string backupDir = MOD_DATA_PATH("data\\backup\\");
    std::filesystem::create_directories(backupDir);

    std::filesystem::path source(src);
    std::filesystem::path destination = backupDir + source.filename().string();
    try
    {
        std::filesystem::rename(source, destination);
    }
    catch (const std::filesystem::filesystem_error &e)
    {
        LOG(ERROR) << std::format("Failed to move {} to backup: {}", src, e.what());
        return false;
    }

    return true;
}

#include <windows.h>

bool Helper_OpenFile(const std::string &path, std::ifstream &infile, const std::string &logPrefix)
{
    auto p = std::filesystem::path(path);
    p.make_preferred();
    infile.open(p);
    if (!infile)
    {
        LOG(WARNING) << std::format("{}: Failed to open {}", logPrefix, p.string());
        return false;
    }
    return true;
}

bool Helper_CreateFile(const std::string &path, std::ofstream &outfile, const std::string &logPrefix)
{
    auto p = std::filesystem::path(path);
    p.make_preferred();
    outfile.open(p);
    if (!outfile)
    {
        LOG(ERROR) << std::format("{}: Failed to create {} (Err: {})", logPrefix, p.string(), GetLastError());
        return false;
    }
    return true;
}

void Helper_LoadPrepJson(const std::string &path, nlohmann::json &jsonData, const std::string &logPrefix, const std::string &clearKey)
{
    auto p = std::filesystem::path(path);
    p.make_preferred();
    if (std::filesystem::exists(p))
    {
        std::ifstream temp(p);
        if (temp)
        {
            try
            {
                jsonData = nlohmann::json::parse(temp, nullptr, true, true);
            }
            catch (const std::exception &e)
            {
                LOG(WARNING) << std::format("{}: Failed to parse existing JSON {}: {}", logPrefix, path, e.what());
                jsonData = nlohmann::json::object();
            }
            temp.close();
        }

        LOG(WARNING) << std::format("{}: Merging with {}", logPrefix, path);
        if (jsonData.contains(clearKey))
        {
            LOG(WARNING) << std::format("{}: {} already contains {}, replacing...", logPrefix, path, clearKey);
            jsonData[clearKey] = {};
        }
    }
}

const char* GetShadowTypeName(int index) {
    static const char* shadowTypeNames[] = {
        "round", "pointlight", "arealight", "bollard", "comet",
        "cylindernarrow", "defined", "defineddiffuse", "defineddiffusespot", "definedspot",
        "narrow", "jellyfish", "mediumscatter", "overhead", "parallelbeam",
        "pear", "round", "scatterlight", "softarrow", "softdisplay",
        "star", "starfocused", "threelobeumbrella", "threelobevee", "tightfocused",
        "toppost", "trapezoid", "umbrella", "vee", "veeup",
        "xarrow", "xarrowdiffuse", "xarrowsoft"
    };

    constexpr int count = sizeof(shadowTypeNames) / sizeof(shadowTypeNames[0]);

    if (index < 0 || index >= count) {
        return DEFAULT_SIREN_SHADOW;
    }

    return shadowTypeNames[index];
}

std::string NormalizeShadowTypeName(std::string_view name)
{
    if (name == "pointlight256") return "pointlight";
    if (name == "taillight256") return "taillight";
    if (name == "headlight256" || name == "headlight_s") return "headlight_short";
    if (name == "headlight_long256" || name == "headlight_l") return "headlight_long";
    return std::string(name);
}

void Helper_UpdateAVSRecursive(nlohmann::json& j) {
    if (j.is_object()) {
        for (auto& [key, value] : j.items()) {
            if (key == "shadow" && value.is_object()) {
                if (value.contains("type")) {
                    if (value["type"].is_number()) {
                        std::string name = GetShadowTypeName(value["type"].get<int>());
                        value["type"] = name;
                        if (name != DEFAULT_SIREN_SHADOW)
                        {
                            if (value.contains("size") && value["size"].is_number())
                            {
                                value["size"] = value["size"].get<float>() * 2.0f / 3.0f;
                            }
                        }
                    } else if (value["type"].is_string()) {
                        value["type"] = NormalizeShadowTypeName(value["type"].get<std::string>());
                    }
                }
            }
            Helper_UpdateAVSRecursive(value);
        }
    } else if (j.is_array()) {
        for (auto& item : j) {
            Helper_UpdateAVSRecursive(item);
        }
    }
}

bool Parse_EmlToMemory(std::istream &infile, nlohmann::json &jsonData, int &outModel)
{
    std::string line;
    int model = -1;

    auto trimLine = [](std::string &s) {
        const size_t first = s.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) {
            s.clear();
            return;
        }
        const size_t last = s.find_last_not_of(" \t\r\n");
        s = s.substr(first, last - first + 1);
    };

    while (std::getline(infile, line))
    {
        trimLine(line);
        if (line.empty() || line[0] == '#' || line[0] == ';')
            continue;
        std::istringstream iss(line);
        if (!(iss >> model))
        {
            return false;
        }
        break;
    }

    if (model <= 0)
        return false;

    outModel = model;

    jsonData["metadata"]["author"] = "Unknown";
    jsonData["metadata"]["desc"] = "Converted from ImVehFt";
    jsonData["metadata"]["minver"] = 20000;
    jsonData["sirens"]["imvehft"] = true;
    auto &extras = jsonData["sirens"]["states"]["1. modelextras"];

    while (std::getline(infile, line))
    {
        trimLine(line);
        if (line.empty() || line[0] == '#' || line[0] == ';')
            continue;

        std::istringstream iss(line);
        int id = 0, parent = 0, type = 0, switches = 0, starting = 0;
        int red = 255, green = 255, blue = 255, alpha = 255;
        float size = 0.5f, flash = 0.0f, shadow = 0.0f;
        std::string tempColor;

        if (!(iss >> id >> parent))
            continue;
        if (!(iss >> tempColor))
            continue;
        red = Helper_ImVehFtReadColor(tempColor);
        if (!(iss >> tempColor))
            continue;
        green = Helper_ImVehFtReadColor(tempColor);
        if (!(iss >> tempColor))
            continue;
        blue = Helper_ImVehFtReadColor(tempColor);
        if (!(iss >> tempColor))
            continue;
        alpha = Helper_ImVehFtReadColor(tempColor);
        if (!(iss >> type >> size >> shadow >> flash))
            continue;
        if (!(iss >> switches))
            continue;
        if (switches == 0)
        {
            starting = 1;
        }
        else if (!(iss >> starting))
        {
            continue;
        }

        std::vector<uint64_t> pattern;
        uint64_t count = 0;
        for (int i = 0; i < switches; i++)
        {
            std::string t;
            if (!(iss >> t))
                continue;
            try
            {
                uint64_t val = std::stoull(t);
                uint64_t ms = (val >= count) ? (val - count) : 0;
                count = val;
                if (ms == 0)
                    continue;
                pattern.push_back(ms);
            }
            catch (...) {}
        }

        if (count == 0 || count > 64553)
        {
            starting = 1;
            pattern.clear();
        }

        // IVF flash is fadeSpeed (higher = sharper flash), opposite of ModelExtras inertia ramp.
        const float inertia = (flash <= 0.0f || flash >= 100.0f) ? 0.0f : std::clamp(10.0f / flash, 0.0f, 1.0f);

        auto &state = extras[std::to_string(id)];
        state["size"] = size;
        state["color"] = {{"red", red}, {"green", green}, {"blue", blue}, {"alpha", alpha}};
        state["state"] = starting;
        state["pattern"] = pattern;
        state["shadow"]["angleoffset"] = 0.0f;
        state["shadow"]["size"] = shadow / 1.5f;
        state["inertia"] = inertia;
        state["shadow"]["type"] = (type == 2 || type == 4) ? "pointlight" : "round";
        state["type"] = type == 0 ? "directional" : (type == 1 ? "inversed-directional" : "non-directional");
    }

    return true;
}

bool Parse_AvsJsonToMemory(std::istream &infile, nlohmann::json &jsonData)
{
    jsonData["metadata"]["author"] = "Unknown";
    jsonData["metadata"]["desc"] = "Converted from AVS";
    jsonData["metadata"]["minver"] = 20000;
    try
    {
        jsonData["sirens"] = nlohmann::json::parse(infile, nullptr, true, true);
        Helper_UpdateAVSRecursive(jsonData);
        return true;
    }
    catch (const std::exception &e)
    {
        LOG(ERROR) << std::format("Failed to parse AVS JSON: {}", e.what());
        return false;
    }
}

static void CleanIvfcLine(std::string &line, bool &isFirstLine)
{
    if (isFirstLine)
    {
        isFirstLine = false;
        if (line.size() >= 3 &&
            static_cast<unsigned char>(line[0]) == 0xEF &&
            static_cast<unsigned char>(line[1]) == 0xBB &&
            static_cast<unsigned char>(line[2]) == 0xBF)
        {
            line.erase(0, 3);
        }
    }

    if (const size_t commentPos = line.find_first_of("#;"); commentPos != std::string::npos)
    {
        line.resize(commentPos);
    }
    std::replace(line.begin(), line.end(), ',', ' ');

    const size_t first = line.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
    {
        line.clear();
        return;
    }
    const size_t last = line.find_last_not_of(" \t\r\n");
    line = line.substr(first, last - first + 1);
}

static bool TryParsePositiveInt(std::string_view sv, int &out)
{
    int value = 0;
    const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), value);
    if (ec == std::errc{} && ptr == sv.data() + sv.size() && value > 0)
    {
        out = value;
        return true;
    }
    return false;
}

static std::string ToLowerAscii(std::string_view sv)
{
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

static bool IsIvfcSectionKeyword(std::string_view lowerTok) noexcept
{
    return lowerTok == "num_colors" || lowerTok == "colors" || lowerTok == "color" ||
           lowerTok == "num_variations" || lowerTok == "variations" || lowerTok == "variation";
}

bool Peek_IvfcModelId(std::istream &infile, int &outModel)
{
    outModel = -1;
    std::string line;
    bool isFirstLine = true;
    while (std::getline(infile, line))
    {
        CleanIvfcLine(line, isFirstLine);
        if (line.empty())
        {
            continue;
        }

        std::istringstream iss(line);
        std::string tok1, tok2;
        iss >> tok1 >> tok2;
        if (tok1.empty() || IsIvfcSectionKeyword(ToLowerAscii(tok1)))
        {
            return false;
        }

        int model = -1;
        if (tok2.empty())
        {
            if (!TryParsePositiveInt(tok1, model) &&
                (!CModelInfo::GetModelInfo(tok1.c_str(), &model) || model <= 0))
            {
                return false;
            }
        }
        else if (!TryParsePositiveInt(tok2, model) &&
                 (!CModelInfo::GetModelInfo(tok2.c_str(), &model) || model <= 0))
        {
            return false;
        }

        CBaseModelInfo *mi = GetSafeModelInfo(model);
        if (!mi || mi->GetModelType() != MODEL_INFO_VEHICLE)
        {
            return false;
        }

        outModel = model;
        return true;
    }
    return false;
}

bool Parse_IvfcToMemory(std::istream &infile, nlohmann::json &jsonData, int &outModel)
{
    int model = -1;
    if (!Peek_IvfcModelId(infile, model))
    {
        return false;
    }
    outModel = model;

    jsonData["metadata"]["author"] = "Unknown";
    jsonData["metadata"]["desc"] = "Converted from IVF";
    jsonData["metadata"]["minver"] = 20000;
    jsonData["carcols"]["colors"] = nlohmann::json::array();
    jsonData["carcols"]["variations"] = nlohmann::json::array();

    enum class IvfcSection { None, Colors, Variations };
    IvfcSection section = IvfcSection::None;

    std::string line;
    bool isFirstLine = false;
    while (std::getline(infile, line))
    {
        CleanIvfcLine(line, isFirstLine);
        if (line.empty())
        {
            continue;
        }

        std::istringstream iss(line);
        std::string firstTok;
        iss >> firstTok;
        if (firstTok.empty())
        {
            continue;
        }

        if (std::isalpha(static_cast<unsigned char>(firstTok[0])))
        {
            const std::string lowerTok = ToLowerAscii(firstTok);
            if (lowerTok.find("var") != std::string::npos)
            {
                section = IvfcSection::Variations;
            }
            else if (lowerTok.find("col") != std::string::npos)
            {
                section = IvfcSection::Colors;
            }
            else if (section == IvfcSection::None || section == IvfcSection::Colors)
            {
                int count = 0;
                if (iss >> count)
                {
                    section = (section == IvfcSection::None) ? IvfcSection::Colors : IvfcSection::Variations;
                }
            }
            continue;
        }

        iss.clear();
        iss.str(line);
        if (section == IvfcSection::Colors)
        {
            int r = 0, g = 0, b = 0;
            if (iss >> r >> g >> b)
            {
                jsonData["carcols"]["colors"].push_back({
                    {"red", std::clamp(r, 0, 255)},
                    {"green", std::clamp(g, 0, 255)},
                    {"blue", std::clamp(b, 0, 255)}
                });
            }
        }
        else if (section == IvfcSection::Variations)
        {
            int a = 0, b = 0, c = 0, d = 0;
            if (iss >> a >> b)
            {
                if (!(iss >> c)) c = 0;
                if (!(iss >> d)) d = 0;
                jsonData["carcols"]["variations"].push_back({
                    {"primary", a},
                    {"secondary", b},
                    {"tertiary", c},
                    {"quaternary", d}
                });
            }
        }
    }
    return !jsonData["carcols"]["variations"].empty();
}

int Convert_EmlToJsonc(const std::string &emlPath)
{
    std::ifstream infile;
    if (!Helper_OpenFile(emlPath, infile, "EML2JSONC"))
        return -1;

    nlohmann::json jsonData;
    int model = -1;
    if (!Parse_EmlToMemory(infile, jsonData, model) || model <= 0)
    {
        LOG(WARNING) << std::format("EML2JSONC: Failed to parse model ID from {}", emlPath);
        infile.close();
        return -1;
    }
    infile.close();

    std::string jsonPath = MOD_DATA_PATH("data\\") + std::to_string(model) + ".jsonc";
    nlohmann::json baseJson;
    Helper_LoadPrepJson(jsonPath, baseJson, "EML2JSONC", "sirens");
    baseJson["metadata"] = jsonData["metadata"];
    baseJson["sirens"] = jsonData["sirens"];

    std::ofstream outfile;
    if (!Helper_CreateFile(jsonPath, outfile, "EML2JSONC"))
        return -1;

    outfile << baseJson.dump(4);
    outfile.close();

    if (!Helper_MoveToBackup(emlPath))
        return -1;
    LOG(INFO) << std::format("Successfully converted {} to {}", emlPath, jsonPath);
    return model;
}

void Convert_JsonToJsonc(const std::string &inPath)
{
    std::string outPath = inPath + "c";
    std::ifstream infile;
    if (!Helper_OpenFile(inPath, infile, "JSON2JSONC"))
        return;

    nlohmann::json parsedSirens;
    if (!Parse_AvsJsonToMemory(infile, parsedSirens))
    {
        infile.close();
        return;
    }
    infile.close();

    nlohmann::json baseJson;
    Helper_LoadPrepJson(outPath, baseJson, "JSON2JSONC", "sirens");
    baseJson["metadata"] = parsedSirens["metadata"];
    baseJson["sirens"] = parsedSirens["sirens"];

    std::ofstream outfile;
    if (!Helper_CreateFile(outPath, outfile, "JSON2JSONC"))
        return;

    outfile << baseJson.dump(4);
    outfile.close();

    if (!Helper_MoveToBackup(inPath))
        return;
    LOG(INFO) << std::format("Successfully converted {} to {}", inPath, outPath);
}

int Convert_IvfcToJsonc(const std::string &inPath)
{
    std::ifstream infile;
    if (!Helper_OpenFile(inPath, infile, "IVFC2JSONC"))
        return -1;

    nlohmann::json parsedCarcols;
    int model = -1;
    if (!Parse_IvfcToMemory(infile, parsedCarcols, model) || model <= 0)
    {
        LOG(WARNING) << std::format("IVFC2JSONC: Failed to parse {}", inPath);
        infile.close();
        return -1;
    }
    infile.close();

    std::string outPath = MOD_DATA_PATH("data\\") + std::to_string(model) + ".jsonc";
    nlohmann::json baseJson;
    Helper_LoadPrepJson(outPath, baseJson, "IVFC2JSONC", "carcols");
    baseJson["metadata"] = parsedCarcols["metadata"];
    baseJson["carcols"] = parsedCarcols["carcols"];

    std::ofstream outfile;
    if (!Helper_CreateFile(outPath, outfile, "IVFC2JSONC"))
        return -1;

    outfile << baseJson.dump(4);
    outfile.close();

    if (!Helper_MoveToBackup(inPath))
        return -1;
    LOG(INFO) << std::format("Successfully converted {} to {}", inPath, outPath);
    return model;
}
