#pragma once
#include <json/json.h>
#include <string_view>
#include <utility>
#include <initializer_list>

namespace ascii_engine::ipc {
constexpr unsigned version = 1;
constexpr size_t maxRequest = 8192;
constexpr size_t maxResponse = 256 * 1024;

Json::Value object(std::initializer_list<std::pair<const char*, Json::Value>> members);
Json::Value parse(std::string_view text);
std::string encode(const Json::Value& value);
Json::Value failure(const Json::Value& id, const char* code, std::string message);
Json::Value success(const Json::Value& id, Json::Value result);
bool validRequest(const Json::Value& request);
int runClient(int argc, char** argv);
} // namespace ascii_engine::ipc
