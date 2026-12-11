#include "control/protocol.hpp"

#include <memory>
#include <stdexcept>

namespace ascii_engine::ipc {

Json::Value object(std::initializer_list<std::pair<const char*, Json::Value>> members)
{
    Json::Value value(Json::objectValue);
    for (const auto& [key, member] : members)
        value[key] = member;
    return value;
}

namespace {
bool validUtf8(std::string_view text)
{
    for (size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i++]);
        if (lead < 0x80)
            continue;
        if (lead < 0xc2 || lead > 0xf4)
            return false;
        const size_t tail = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
        if (tail > text.size() - i)
            return false;
        const auto first = static_cast<unsigned char>(text[i]);
        // Exclude overlong encodings, UTF-16 surrogates and values beyond U+10FFFF.
        if ((lead == 0xe0 && first < 0xa0) || (lead == 0xed && first >= 0xa0) ||
            (lead == 0xf0 && first < 0x90) || (lead == 0xf4 && first >= 0x90))
            return false;
        for (size_t j = 0; j < tail; ++j)
            if ((static_cast<unsigned char>(text[i++]) & 0xc0) != 0x80)
                return false;
    }
    return true;
}
} // namespace

Json::Value parse(std::string_view text)
{
    if (!validUtf8(text))
        throw std::runtime_error("Invalid UTF-8");
    Json::CharReaderBuilder builder;
    Json::CharReaderBuilder::strictMode(&builder.settings_);
    builder["stackLimit"] = 32;
    Json::Value value;
    std::string error;
    std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    if (!reader->parse(text.data(), text.data() + text.size(), &value, &error))
        throw std::runtime_error("Invalid JSON");
    return value;
}

std::string encode(const Json::Value& value)
{
    Json::StreamWriterBuilder writer;
    writer["indentation"] = "";
    return Json::writeString(writer, value) + '\n';
}

Json::Value failure(const Json::Value& id, const char* code, std::string message)
{
    return object({{"version", version},
                   {"id", id},
                   {"ok", false},
                   {"error", object({{"code", code}, {"message", std::move(message)}})}});
}

Json::Value success(const Json::Value& id, Json::Value result)
{
    return object({{"version", version}, {"id", id}, {"ok", true}, {"result", std::move(result)}});
}

bool validRequest(const Json::Value& request)
{
    return request.isObject() && request.size() == 4 && request["version"].type() == Json::intValue &&
           request["id"].isString() && !request["id"].asString().empty() &&
           request["id"].asString().size() <= 64 && request["command"].isString() &&
           request["command"].asString().size() <= 48 && request["args"].isObject();
}
} // namespace ascii_engine::ipc
