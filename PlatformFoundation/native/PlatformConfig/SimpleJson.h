#pragma once

#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

/** 轻量 JSON 对象树（字符串/数字/嵌套对象），供配置读写；非通用 JSON 库。 */
namespace cfgjson {

struct Object;

using Value = std::variant<std::string, double, std::shared_ptr<Object>>;

struct Object {
    std::unordered_map<std::string, Value> fields;
};

std::optional<Object> ParseObject(const std::string& json, std::string& err);
std::string Serialize(const Object& obj, int indent = 0);

/** 点分路径，如 motion.endpoint */
std::optional<std::string> GetString(const Object& root, const std::string& path);
bool SetString(Object& root, const std::string& path, const std::string& value);

std::optional<double> GetNumber(const Object& root, const std::string& path);
bool SetNumber(Object& root, const std::string& path, double value);

} // namespace cfgjson