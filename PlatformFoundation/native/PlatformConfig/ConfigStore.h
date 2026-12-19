#pragma once

#include "SimpleJson.h"

#include <mutex>
#include <optional>
#include <string>

/** 进程内全局配置存储；文件为权威来源之一。 */
class ConfigStore {
public:
    static ConfigStore& Instance();

    void SetConfigPath(std::string path);
    std::string ConfigPath() const;

    int Load(std::string& err);
    int Save(std::string& err);
    int Reload(std::string& err) { return Load(err); }

    /** 完整 JSON 文档（格式化）。 */
    std::string GetJsonUtf8() const;
    /** 替换整份配置并校验 JSON。 */
    int SetJsonUtf8(const std::string& json, std::string& err);

    std::optional<std::string> GetString(const std::string& dottedPath) const;
    int SetString(const std::string& dottedPath, const std::string& value, std::string& err);

    std::optional<double> GetNumber(const std::string& dottedPath) const;
    int SetNumber(const std::string& dottedPath, double value, std::string& err);

    std::string LastMessage() const { return lastMessage_; }

private:
    ConfigStore() = default;

    mutable std::mutex mu_;
    std::string configPath_;
    cfgjson::Object root_;
    std::string lastMessage_;
};