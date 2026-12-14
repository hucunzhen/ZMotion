#include "SimpleFlowJson.h"

#include <cctype>

namespace {

void SkipWs(const std::string& s, size_t& i)
{
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
}

bool Expect(const std::string& s, size_t& i, char c)
{
    SkipWs(s, i);
    if (i >= s.size() || s[i] != c)
        return false;
    ++i;
    return true;
}

bool ParseString(const std::string& s, size_t& i, std::string& out)
{
    SkipWs(s, i);
    if (i >= s.size() || s[i] != '"')
        return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        char c = s[i++];
        if (c == '"')
            return true;
        if (c == '\\' && i < s.size()) {
            char e = s[i++];
            if (e == '"' || e == '\\' || e == '/')
                out += e;
            else if (e == 'n')
                out += '\n';
            else if (e == 't')
                out += '\t';
            else
                out += e;
        } else {
            out += c;
        }
    }
    return false;
}

bool ParseNumberOrBare(const std::string& s, size_t& i, std::string& out)
{
    SkipWs(s, i);
    if (i < s.size() && s[i] == '"')
        return ParseString(s, i, out);
    size_t start = i;
    while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i])) && s[i] != ',' && s[i] != '}' && s[i] != ']')
        ++i;
    if (start == i)
        return false;
    out = s.substr(start, i - start);
    return true;
}

bool SkipValue(const std::string& s, size_t& i);

bool SkipObject(const std::string& s, size_t& i)
{
    if (!Expect(s, i, '{'))
        return false;
    SkipWs(s, i);
    if (i < s.size() && s[i] == '}') {
        ++i;
        return true;
    }
    for (;;) {
        std::string key;
        if (!ParseString(s, i, key))
            return false;
        if (!Expect(s, i, ':'))
            return false;
        if (!SkipValue(s, i))
            return false;
        SkipWs(s, i);
        if (i < s.size() && s[i] == ',') {
            ++i;
            continue;
        }
        if (i < s.size() && s[i] == '}')
            break;
        return false;
    }
    ++i;
    return true;
}

bool SkipArray(const std::string& s, size_t& i)
{
    if (!Expect(s, i, '['))
        return false;
    SkipWs(s, i);
    if (i < s.size() && s[i] == ']') {
        ++i;
        return true;
    }
    for (;;) {
        if (!SkipValue(s, i))
            return false;
        SkipWs(s, i);
        if (i < s.size() && s[i] == ',') {
            ++i;
            continue;
        }
        if (i < s.size() && s[i] == ']')
            break;
        return false;
    }
    ++i;
    return true;
}

bool SkipValue(const std::string& s, size_t& i)
{
    SkipWs(s, i);
    if (i >= s.size())
        return false;
    char c = s[i];
    if (c == '"') {
        std::string tmp;
        return ParseString(s, i, tmp);
    }
    if (c == '{')
        return SkipObject(s, i);
    if (c == '[')
        return SkipArray(s, i);
    std::string bare;
    return ParseNumberOrBare(s, i, bare);
}

bool ParseStringMap(const std::string& s, size_t& i, std::map<std::string, std::string>& out)
{
    out.clear();
    if (!Expect(s, i, '{'))
        return false;
    SkipWs(s, i);
    if (i < s.size() && s[i] == '}') {
        ++i;
        return true;
    }
    for (;;) {
        std::string key, val;
        if (!ParseString(s, i, key))
            return false;
        if (!Expect(s, i, ':'))
            return false;
        if (!ParseNumberOrBare(s, i, val))
            return false;
        out[key] = val;
        SkipWs(s, i);
        if (i < s.size() && s[i] == ',') {
            ++i;
            continue;
        }
        if (i < s.size() && s[i] == '}')
            break;
        return false;
    }
    ++i;
    return true;
}

bool ParseNode(const std::string& s, size_t& i, FlowNode& node)
{
    if (!Expect(s, i, '{'))
        return false;
    for (;;) {
        std::string key;
        if (!ParseString(s, i, key))
            return false;
        if (!Expect(s, i, ':'))
            return false;
        if (key == "id") {
            if (!ParseString(s, i, node.id))
                return false;
        } else if (key == "type") {
            if (!ParseString(s, i, node.type))
                return false;
        } else if (key == "params") {
            if (!ParseStringMap(s, i, node.params))
                return false;
        } else if (key == "x" || key == "y") {
            std::string num;
            if (!ParseNumberOrBare(s, i, num))
                return false;
            try {
                if (key == "x")
                    node.x = std::stod(num);
                else
                    node.y = std::stod(num);
            } catch (...) {
            }
        } else {
            if (!SkipValue(s, i))
                return false;
        }
        SkipWs(s, i);
        if (i < s.size() && s[i] == ',') {
            ++i;
            continue;
        }
        if (i < s.size() && s[i] == '}')
            break;
        return false;
    }
    ++i;
    return true;
}

bool ParseEdge(const std::string& s, size_t& i, FlowEdge& edge)
{
    if (!Expect(s, i, '{'))
        return false;
    for (;;) {
        std::string key;
        if (!ParseString(s, i, key))
            return false;
        if (!Expect(s, i, ':'))
            return false;
        if (key == "from") {
            if (!ParseString(s, i, edge.from))
                return false;
        } else if (key == "to") {
            if (!ParseString(s, i, edge.to))
                return false;
        } else if (key == "fromPort") {
            if (!ParseString(s, i, edge.fromPort))
                return false;
        } else if (key == "toPort") {
            if (!ParseString(s, i, edge.toPort))
                return false;
        } else if (key == "kind") {
            if (!ParseString(s, i, edge.kind))
                return false;
        } else {
            if (!SkipValue(s, i))
                return false;
        }
        SkipWs(s, i);
        if (i < s.size() && s[i] == ',') {
            ++i;
            continue;
        }
        if (i < s.size() && s[i] == '}')
            break;
        return false;
    }
    ++i;
    return true;
}

bool TryParseGlobalsAtRoot(const std::string& s, std::map<std::string, std::string>& globals)
{
    globals.clear();
    size_t i = 0;
    SkipWs(s, i);
    if (!Expect(s, i, '{'))
        return false;
    for (;;) {
        std::string key;
        if (!ParseString(s, i, key))
            return false;
        if (!Expect(s, i, ':'))
            return false;
        if (key == "globals") {
            std::map<std::string, std::string> parsed;
            if (!ParseStringMap(s, i, parsed))
                return false;
            globals = std::move(parsed);
        } else if (!SkipValue(s, i)) {
            return false;
        }
        SkipWs(s, i);
        if (i < s.size() && s[i] == ',') {
            ++i;
            continue;
        }
        if (i < s.size() && s[i] == '}')
            break;
        return false;
    }
    return true;
}

bool FindKeyArray(const std::string& s, const char* key, std::vector<size_t>& objectStarts)
{
    objectStarts.clear();
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = 0;
    while ((pos = s.find(needle, pos)) != std::string::npos) {
        pos += needle.size();
        size_t i = pos;
        SkipWs(s, i);
        if (i >= s.size() || s[i] != ':')
            continue;
        ++i;
        SkipWs(s, i);
        if (i >= s.size() || s[i] != '[')
            continue;
        ++i;
        SkipWs(s, i);
        while (i < s.size() && s[i] != ']') {
            SkipWs(s, i);
            if (i >= s.size() || s[i] == ']')
                break;
            if (s[i] == '{')
                objectStarts.push_back(i);
            if (!SkipValue(s, i))
                return false;
            SkipWs(s, i);
            if (i < s.size() && s[i] == ',')
                ++i;
        }
        return true;
    }
    return false;
}

} // namespace

bool ParseFlowJson(const std::string& json, FlowDocument& out, std::string& err)
{
    out = FlowDocument{};
    TryParseGlobalsAtRoot(json, out.globals);
    std::vector<size_t> nodeStarts;
    if (!FindKeyArray(json, "nodes", nodeStarts)) {
        err = "nodes array not found";
        return false;
    }
    for (size_t start : nodeStarts) {
        size_t i = start;
        FlowNode n;
        if (!ParseNode(json, i, n)) {
            err = "failed to parse node";
            return false;
        }
        if (n.id.empty() || n.type.empty()) {
            err = "node missing id or type";
            return false;
        }
        out.nodes.push_back(std::move(n));
    }

    std::vector<size_t> edgeStarts;
    if (FindKeyArray(json, "edges", edgeStarts)) {
        for (size_t start : edgeStarts) {
            size_t i = start;
            FlowEdge e;
            if (!ParseEdge(json, i, e)) {
                err = "failed to parse edge";
                return false;
            }
            out.edges.push_back(std::move(e));
        }
    }
    return true;
}

bool ParseParamsJsonObject(const std::string& json, std::map<std::string, std::string>& out, std::string& err)
{
    out.clear();
    size_t i = 0;
    if (!ParseStringMap(json, i, out)) {
        err = "invalid params json object";
        return false;
    }
    SkipWs(json, i);
    if (i < json.size()) {
        err = "trailing content in params json";
        return false;
    }
    return true;
}