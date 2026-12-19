#include "ConfigStore.h"

#include <fstream>
#include <sstream>

namespace {

std::string ReadFileUtf8(const std::string& path, std::string& err)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        err = "cannot open file: " + path;
        return {};
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF
        && static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
        text.erase(0, 3);
    return text;
}

bool WriteFileUtf8(const std::string& path, const std::string& content, std::string& err)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        err = "cannot write file: " + path;
        return false;
    }
    out << content;
    return true;
}

} // namespace

ConfigStore& ConfigStore::Instance()
{
    static ConfigStore inst;
    return inst;
}

void ConfigStore::SetConfigPath(std::string path)
{
    std::lock_guard lock(mu_);
    configPath_ = std::move(path);
}

std::string ConfigStore::ConfigPath() const
{
    std::lock_guard lock(mu_);
    return configPath_;
}

int ConfigStore::Load(std::string& err)
{
    std::lock_guard lock(mu_);
    if (configPath_.empty()) {
        err = "config path not set";
        return 1;
    }
    const std::string text = ReadFileUtf8(configPath_, err);
    if (text.empty() && !err.empty())
        return 2;
    auto parsed = cfgjson::ParseObject(text, err);
    if (!parsed) {
        lastMessage_ = err;
        return 3;
    }
    root_ = std::move(*parsed);
    lastMessage_ = "loaded " + configPath_;
    return 0;
}

int ConfigStore::Save(std::string& err)
{
    std::lock_guard lock(mu_);
    if (configPath_.empty()) {
        err = "config path not set";
        return 1;
    }
    const std::string text = cfgjson::Serialize(root_, 0);
    if (!WriteFileUtf8(configPath_, text, err)) {
        lastMessage_ = err;
        return 2;
    }
    lastMessage_ = "saved " + configPath_;
    return 0;
}

std::string ConfigStore::GetJsonUtf8() const
{
    std::lock_guard lock(mu_);
    return cfgjson::Serialize(root_, 0);
}

int ConfigStore::SetJsonUtf8(const std::string& json, std::string& err)
{
    std::lock_guard lock(mu_);
    auto parsed = cfgjson::ParseObject(json, err);
    if (!parsed) {
        lastMessage_ = err;
        return 3;
    }
    root_ = std::move(*parsed);
    lastMessage_ = "config updated in memory";
    return 0;
}

std::optional<std::string> ConfigStore::GetString(const std::string& dottedPath) const
{
    std::lock_guard lock(mu_);
    return cfgjson::GetString(root_, dottedPath);
}

int ConfigStore::SetString(const std::string& dottedPath, const std::string& value, std::string& err)
{
    (void)err;
    std::lock_guard lock(mu_);
    if (!cfgjson::SetString(root_, dottedPath, value)) {
        lastMessage_ = "set string failed";
        return 4;
    }
    lastMessage_ = "set " + dottedPath;
    return 0;
}

std::optional<double> ConfigStore::GetNumber(const std::string& dottedPath) const
{
    std::lock_guard lock(mu_);
    return cfgjson::GetNumber(root_, dottedPath);
}

int ConfigStore::SetNumber(const std::string& dottedPath, double value, std::string& err)
{
    (void)err;
    std::lock_guard lock(mu_);
    if (!cfgjson::SetNumber(root_, dottedPath, value)) {
        lastMessage_ = "set number failed";
        return 4;
    }
    lastMessage_ = "set " + dottedPath;
    return 0;
}