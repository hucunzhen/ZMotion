#include "SimpleJson.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace cfgjson {
namespace {

int HexValue(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F')
        return 10 + (c - 'A');
    return -1;
}

void AppendUtf8(std::string& out, unsigned code)
{
    if (code <= 0x7F)
        out += static_cast<char>(code);
    else if (code <= 0x7FF) {
        out += static_cast<char>(0xC0 | (code >> 6));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code <= 0xFFFF) {
        out += static_cast<char>(0xE0 | (code >> 12));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
}

void SkipWs(const std::string& s, size_t& i)
{
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
}

bool ParseString(const std::string& s, size_t& i, std::string& out)
{
    SkipWs(s, i);
    if (i >= s.size() || s[i] != '"')
        return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        const char c = s[i++];
        if (c == '"')
            return true;
        if (c == '\\' && i < s.size()) {
            const char e = s[i++];
            if (e == '"' || e == '\\' || e == '/')
                out += e;
            else if (e == 'n')
                out += '\n';
            else if (e == 'r')
                out += '\r';
            else if (e == 't')
                out += '\t';
            else if (e == 'b')
                out += '\b';
            else if (e == 'f')
                out += '\f';
            else if (e == 'u' && i + 4 <= s.size()) {
                unsigned code = 0;
                bool ok = true;
                for (int k = 0; k < 4; ++k) {
                    const int hv = HexValue(s[i + static_cast<size_t>(k)]);
                    if (hv < 0) {
                        ok = false;
                        break;
                    }
                    code = (code << 4) | static_cast<unsigned>(hv);
                }
                if (ok) {
                    i += 4;
                    AppendUtf8(out, code);
                } else
                    out += 'u';
            } else
                out += e;
        } else
            out += c;
    }
    return false;
}

bool ParseNumber(const std::string& s, size_t& i, double& out)
{
    SkipWs(s, i);
    const size_t start = i;
    if (i < s.size() && (s[i] == '-' || s[i] == '+'))
        ++i;
    while (i < s.size() && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '.'))
        ++i;
    if (start == i)
        return false;
    try {
        out = std::stod(s.substr(start, i - start));
        return true;
    } catch (...) {
        return false;
    }
}

bool ParseValue(const std::string& s, size_t& i, Value& out, std::string& err);

bool ParseObjectBody(const std::string& s, size_t& i, Object& obj, std::string& err)
{
    SkipWs(s, i);
    if (i >= s.size() || s[i] != '{')
        return false;
    ++i;
    for (;;) {
        SkipWs(s, i);
        if (i < s.size() && s[i] == '}') {
            ++i;
            return true;
        }
        std::string key;
        if (!ParseString(s, i, key)) {
            err = "expected object key";
            return false;
        }
        SkipWs(s, i);
        if (i >= s.size() || s[i] != ':') {
            err = "expected ':'";
            return false;
        }
        ++i;
        Value val;
        if (!ParseValue(s, i, val, err))
            return false;
        obj.fields[std::move(key)] = std::move(val);
        SkipWs(s, i);
        if (i < s.size() && s[i] == ',') {
            ++i;
            continue;
        }
        if (i < s.size() && s[i] == '}') {
            ++i;
            return true;
        }
        err = "expected ',' or '}'";
        return false;
    }
}

bool ParseValue(const std::string& s, size_t& i, Value& out, std::string& err)
{
    SkipWs(s, i);
    if (i >= s.size()) {
        err = "unexpected end";
        return false;
    }
    if (s[i] == '"') {
        std::string str;
        if (!ParseString(s, i, str)) {
            err = "bad string";
            return false;
        }
        out = std::move(str);
        return true;
    }
    if (s[i] == '{') {
        auto obj = std::make_shared<Object>();
        if (!ParseObjectBody(s, i, *obj, err))
            return false;
        out = std::move(obj);
        return true;
    }
    if (s[i] == '-' || std::isdigit(static_cast<unsigned char>(s[i]))) {
        double n = 0;
        if (!ParseNumber(s, i, n)) {
            err = "bad number";
            return false;
        }
        out = n;
        return true;
    }
    if (s.compare(i, 4, "true") == 0) {
        const size_t end = i + 4;
        if (end >= s.size() || !std::isalnum(static_cast<unsigned char>(s[end]))) {
            i = end;
            out = 1.0;
            return true;
        }
    }
    if (s.compare(i, 5, "false") == 0) {
        const size_t end = i + 5;
        if (end >= s.size() || !std::isalnum(static_cast<unsigned char>(s[end]))) {
            i = end;
            out = 0.0;
            return true;
        }
    }
    if (s.compare(i, 4, "null") == 0) {
        const size_t end = i + 4;
        if (end >= s.size() || !std::isalnum(static_cast<unsigned char>(s[end]))) {
            i = end;
            out = std::string{};
            return true;
        }
    }
    err = "unsupported value";
    return false;
}

const Object* ResolvePath(const Object& root, const std::string& path, std::string& leaf)
{
    const Object* cur = &root;
    leaf.clear();
    size_t start = 0;
    for (;;) {
        const size_t dot = path.find('.', start);
        const std::string part = dot == std::string::npos ? path.substr(start)
                                                         : path.substr(start, dot - start);
        if (dot == std::string::npos) {
            leaf = part;
            return cur;
        }
        const auto it = cur->fields.find(part);
        if (it == cur->fields.end())
            return nullptr;
        const auto* child = std::get_if<std::shared_ptr<Object>>(&it->second);
        if (!child || !*child)
            return nullptr;
        cur = child->get();
        start = dot + 1;
    }
}

void Indent(std::ostringstream& os, int n)
{
    for (int k = 0; k < n; ++k)
        os << ' ';
}

void SerializeValue(std::ostringstream& os, const Value& v, int indent);

void SerializeObject(std::ostringstream& os, const Object& obj, int indent)
{
    os << "{\n";
    bool first = true;
    for (const auto& [k, v] : obj.fields) {
        if (!first)
            os << ",\n";
        first = false;
        Indent(os, indent + 2);
        os << '"' << k << "\": ";
        SerializeValue(os, v, indent + 2);
    }
    os << "\n";
    Indent(os, indent);
    os << "}";
}

void SerializeValue(std::ostringstream& os, const Value& v, int indent)
{
    if (const auto* s = std::get_if<std::string>(&v)) {
        os << '"';
        for (unsigned char c : *s) {
            switch (c) {
            case '"':
                os << "\\\"";
                break;
            case '\\':
                os << "\\\\";
                break;
            case '\n':
                os << "\\n";
                break;
            case '\r':
                os << "\\r";
                break;
            case '\t':
                os << "\\t";
                break;
            default:
                if (c < 0x20) {
                    char esc[7];
                    std::snprintf(esc, sizeof esc, "\\u%04X", c);
                    os << esc;
                } else
                    os << static_cast<char>(c);
                break;
            }
        }
        os << '"';
        return;
    }
    if (const auto* n = std::get_if<double>(&v)) {
        if (std::floor(*n) == *n && std::abs(*n) < 1e15)
            os << static_cast<long long>(*n);
        else
            os << *n;
        return;
    }
    if (const auto* o = std::get_if<std::shared_ptr<Object>>(&v)) {
        if (*o)
            SerializeObject(os, **o, indent);
        else
            os << "null";
    }
}

} // namespace

std::optional<Object> ParseObject(const std::string& json, std::string& err)
{
    size_t i = 0;
    Object root;
    if (!ParseObjectBody(json, i, root, err))
        return std::nullopt;
    SkipWs(json, i);
    if (i != json.size()) {
        err = "trailing characters";
        return std::nullopt;
    }
    return root;
}

std::string Serialize(const Object& obj, int indent)
{
    std::ostringstream os;
    SerializeObject(os, obj, indent);
    os << "\n";
    return os.str();
}

std::optional<std::string> GetString(const Object& root, const std::string& path)
{
    std::string leaf;
    const Object* parent = ResolvePath(root, path, leaf);
    if (!parent)
        return std::nullopt;
    const auto it = parent->fields.find(leaf);
    if (it == parent->fields.end())
        return std::nullopt;
    if (const auto* s = std::get_if<std::string>(&it->second))
        return *s;
    if (const auto* n = std::get_if<double>(&it->second)) {
        std::ostringstream os;
        if (std::floor(*n) == *n)
            os << static_cast<long long>(*n);
        else
            os << *n;
        return os.str();
    }
    return std::nullopt;
}

bool SetString(Object& root, const std::string& path, const std::string& value)
{
    std::string leaf;
    Object* cur = &root;
    size_t start = 0;
    for (;;) {
        const size_t dot = path.find('.', start);
        const std::string part = dot == std::string::npos ? path.substr(start)
                                                         : path.substr(start, dot - start);
        if (dot == std::string::npos) {
            cur->fields[part] = value;
            return true;
        }
        auto& slot = cur->fields[part];
        std::shared_ptr<Object> child;
        if (auto* p = std::get_if<std::shared_ptr<Object>>(&slot)) {
            if (!*p)
                *p = std::make_shared<Object>();
            child = *p;
        } else {
            child = std::make_shared<Object>();
            slot = child;
        }
        cur = child.get();
        start = dot + 1;
    }
}

std::optional<double> GetNumber(const Object& root, const std::string& path)
{
    std::string leaf;
    const Object* parent = ResolvePath(root, path, leaf);
    if (!parent)
        return std::nullopt;
    const auto it = parent->fields.find(leaf);
    if (it == parent->fields.end())
        return std::nullopt;
    if (const auto* n = std::get_if<double>(&it->second))
        return *n;
    if (const auto* s = std::get_if<std::string>(&it->second)) {
        try {
            return std::stod(*s);
        } catch (...) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

bool SetNumber(Object& root, const std::string& path, double value)
{
    std::string leaf;
    Object* cur = &root;
    size_t start = 0;
    for (;;) {
        const size_t dot = path.find('.', start);
        const std::string part = dot == std::string::npos ? path.substr(start)
                                                         : path.substr(start, dot - start);
        if (dot == std::string::npos) {
            cur->fields[part] = value;
            return true;
        }
        auto& slot = cur->fields[part];
        if (auto* p = std::get_if<std::shared_ptr<Object>>(&slot)) {
            if (!*p)
                *p = std::make_shared<Object>();
            cur = p->get();
        } else {
            auto child = std::make_shared<Object>();
            slot = child;
            cur = child.get();
        }
        start = dot + 1;
    }
}

} // namespace cfgjson