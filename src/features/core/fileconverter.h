#pragma once
#include <string>
#include <string_view>
#include <istream>
#include <nlohmann/json.hpp>

const char* GetShadowTypeName(int index);
std::string NormalizeShadowTypeName(std::string_view name);

int Convert_EmlToJsonc(const std::string &emlPath);
void Convert_JsonToJsonc(const std::string &inPath);
int Convert_IvfcToJsonc(const std::string &inPath);

bool Parse_EmlToMemory(std::istream &infile, nlohmann::json &jsonData, int &outModel);
bool Parse_AvsJsonToMemory(std::istream &infile, nlohmann::json &jsonData);
bool Peek_IvfcModelId(std::istream &infile, int &outModel);
bool Parse_IvfcToMemory(std::istream &infile, nlohmann::json &jsonData, int &outModel);
