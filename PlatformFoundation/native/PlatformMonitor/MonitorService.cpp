#include "MonitorService.h"

#include "MonitorDispatchPath.h"
#include "MonitorProtocol.h"
#include "SharedSnapshot.h"

#include "../PlatformConfig/PlatformConfigExport.h"
#include "../PlatformLog/PlatformLog.h"
#include "../PlatformZMotion/ZMotionBridge.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <cctype>
#include <cstddef>
#include <fstream>
#include <optional>
#include <sstream>
#include <vector>

namespace {

void SkipJsonWs(const std::string& s, size_t& i)
{
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
}

bool ParseJsonDoubleArray(const char* json, std::vector<float>& out)
{
    out.clear();
    if (!json || !json[0])
        return false;
    const std::string s(json);
    size_t i = 0;
    SkipJsonWs(s, i);
    if (i >= s.size() || s[i] != '[')
        return false;
    ++i;
    while (i < s.size()) {
        SkipJsonWs(s, i);
        if (i < s.size() && s[i] == ']') {
            ++i;
            return true;
        }
        size_t start = i;
        while (i < s.size() && s[i] != ',' && s[i] != ']')
            ++i;
        if (start == i)
            return false;
        try {
            out.push_back(static_cast<float>(std::stod(s.substr(start, i - start))));
        } catch (...) {
            return false;
        }
        SkipJsonWs(s, i);
        if (i < s.size() && s[i] == ',')
            ++i;
    }
    return false;
}

MonitorService* g_activeService = nullptr;

uint64_t NowUs()
{
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

bool ReadPipeExact(HANDLE pipe, void* buf, DWORD bytes)
{
    auto* out = static_cast<uint8_t*>(buf);
    DWORD got = 0;
    DWORD total = 0;
    while (total < bytes) {
        if (!ReadFile(pipe, out + total, bytes - total, &got, nullptr))
            return false;
        total += got;
    }
    return true;
}

bool WritePipeExact(HANDLE pipe, const void* buf, DWORD bytes)
{
    DWORD written = 0;
    return WriteFile(pipe, buf, bytes, &written, nullptr) && written == bytes;
}

std::string Utf8FromWide(const std::wstring& w)
{
    if (w.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
    if (n > 0)
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& u8)
{
    if (u8.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, u8.c_str(), -1, nullptr, 0);
    std::wstring out(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 0)
        MultiByteToWideChar(CP_UTF8, 0, u8.c_str(), -1, out.data(), n);
    return out;
}

void ApplyEnvIfSet(const char* cfgKey, const wchar_t* envName)
{
    char buf[512]{};
    if (PCFG_GetString(cfgKey, buf, sizeof buf) != 0 || !buf[0])
        return;
    const std::wstring w = Utf8ToWide(buf);
    SetEnvironmentVariableW(envName, w.c_str());
}

} // namespace

void MonitorService::SetStatusMessage(const std::string& msg, int cmdRc)
{
    auto* b = SharedSnapshot::Instance().block();
    if (!b)
        return;
    b->hdr.lastCmdRc = cmdRc;
    strncpy_s(b->hdr.lastMessage, msg.c_str(), _TRUNCATE);
}

void MonitorService::PublishSnapshot(uint32_t axisCount, bool estop, uint32_t diBits)
{
    auto* b = SharedSnapshot::Instance().block();
    if (!b)
        return;
    const uint32_t seq = b->hdr.sequence + 1;
    b->hdr.sequence = seq;
    b->hdr.axisCount = axisCount;
    b->hdr.sampleCount = static_cast<uint32_t>(
        std::min(samples_.size(), static_cast<size_t>(kPmonMaxSamples)));
    b->hdr.sparseSampleCount = static_cast<uint32_t>(
        std::min(allActive_.size(), static_cast<size_t>(kPmonMaxSparseSamples)));
    b->hdr.catalogCount = static_cast<uint32_t>(sampleCatalog_.size());
    b->hdr.timestampUs = NowUs();
    b->hdr.connected = zHandle_ ? 1u : 0u;
    b->hdr.estopActive = estop ? 1u : 0u;
    b->hdr.digitalInBits = diBits;
    exclusive_.SyncToSnapshot(b->hdr);
}

namespace {

MonitorSampleKind ParseSampleKind(const char* kind)
{
    if (!kind || !kind[0])
        return MonitorSampleKind::Unknown;
    std::string k = kind;
    for (auto& c : k)
        c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    if (k == "table")
        return MonitorSampleKind::Table;
    if (k == "vr")
        return MonitorSampleKind::Vr;
    if (k == "axismpos" || k == "axis_mpos")
        return MonitorSampleKind::AxisMpos;
    if (k == "axisdpos" || k == "axis_dpos")
        return MonitorSampleKind::AxisDpos;
    if (k == "axismspeed" || k == "axis_mspeed")
        return MonitorSampleKind::AxisMspeed;
    if (k == "axisstatus" || k == "axis_status")
        return MonitorSampleKind::AxisStatus;
    if (k == "digitalin" || k == "di")
        return MonitorSampleKind::DigitalIn;
    if (k == "digitalout" || k == "do" || k == "op")
        return MonitorSampleKind::DigitalOut;
    if (k == "remainbuffer" || k == "buffer")
        return MonitorSampleKind::RemainBuffer;
    if (k == "param")
        return MonitorSampleKind::Param;
    if (k == "fwdin" || k == "limitfwdin" || k == "limit_fwdin")
        return MonitorSampleKind::LimitFwdIn;
    if (k == "revin" || k == "limitrevin" || k == "limit_revin")
        return MonitorSampleKind::LimitRevIn;
    if (k == "datumin" || k == "limitdatumin" || k == "limit_datumin")
        return MonitorSampleKind::LimitDatumIn;
    if (k == "fslimit" || k == "limit_fs")
        return MonitorSampleKind::FsLimit;
    if (k == "rslimit" || k == "limit_rs" || k == "rslimit")
        return MonitorSampleKind::RsLimit;
    if (k == "fwdhard" || k == "limit_fwdhard" || k == "poslimit" || k == "fwd_hard")
        return MonitorSampleKind::LimitFwdHard;
    if (k == "revhard" || k == "limit_revhard" || k == "neglimit" || k == "rev_hard")
        return MonitorSampleKind::LimitRevHard;
    if (k == "fsexceeded" || k == "fs_exceeded" || k == "soft_fwd")
        return MonitorSampleKind::FsExceeded;
    if (k == "rsexceeded" || k == "rs_exceeded" || k == "soft_rev")
        return MonitorSampleKind::RsExceeded;
    return MonitorSampleKind::Unknown;
}

std::vector<int> ParseAxisList(const char* text, int maxAxis)
{
    std::vector<int> out;
    if (!text || !text[0])
        return out;
    std::string s = text;
    for (auto& c : s) {
        if (c == ' ' || c == ';')
            c = ',';
    }
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ',' || s[i] == '\t'))
            ++i;
        if (i >= s.size())
            break;
        const size_t dash = s.find('-', i);
        const size_t comma = s.find(',', i);
        const size_t end = comma == std::string::npos ? s.size() : comma;
        if (dash != std::string::npos && dash < end) {
            int a0 = atoi(s.substr(i, dash - i).c_str());
            int a1 = atoi(s.substr(dash + 1, end - dash - 1).c_str());
            if (a0 > a1)
                std::swap(a0, a1);
            for (int a = a0; a <= a1; ++a)
                if (a >= 0 && a < maxAxis)
                    out.push_back(a);
        } else {
            const int a = atoi(s.substr(i, end - i).c_str());
            if (a >= 0 && a < maxAxis)
                out.push_back(a);
        }
        i = end + 1;
    }
    return out;
}

MonitorSampleKind LimitFieldKind(const std::string& field)
{
    std::string f = field;
    for (auto& c : f)
        c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    if (f == "fwdin")
        return MonitorSampleKind::LimitFwdIn;
    if (f == "revin")
        return MonitorSampleKind::LimitRevIn;
    if (f == "datumin")
        return MonitorSampleKind::LimitDatumIn;
    if (f == "fslimit")
        return MonitorSampleKind::FsLimit;
    if (f == "rslimit")
        return MonitorSampleKind::RsLimit;
    if (f == "fwdhard")
        return MonitorSampleKind::LimitFwdHard;
    if (f == "revhard")
        return MonitorSampleKind::LimitRevHard;
    if (f == "fsexceeded")
        return MonitorSampleKind::FsExceeded;
    if (f == "rsexceeded")
        return MonitorSampleKind::RsExceeded;
    return MonitorSampleKind::Unknown;
}

std::string LimitFieldLabel(MonitorSampleKind k)
{
    switch (k) {
    case MonitorSampleKind::LimitFwdIn:
        return "fwdIn";
    case MonitorSampleKind::LimitRevIn:
        return "revIn";
    case MonitorSampleKind::LimitDatumIn:
        return "datumIn";
    case MonitorSampleKind::FsLimit:
        return "FsLimit";
    case MonitorSampleKind::RsLimit:
        return "RsLimit";
    case MonitorSampleKind::LimitFwdHard:
        return "fwdHard";
    case MonitorSampleKind::LimitRevHard:
        return "revHard";
    case MonitorSampleKind::FsExceeded:
        return "fsExceeded";
    case MonitorSampleKind::RsExceeded:
        return "rsExceeded";
    default:
        return "?";
    }
}

std::string LimitKindFieldKey(MonitorSampleKind k)
{
    std::string s = LimitFieldLabel(k);
    for (auto& c : s)
        c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

MonitorEventTrigger ParseEventTrigger(const char* t)
{
    if (!t || !t[0])
        return MonitorEventTrigger::Rising;
    std::string s = t;
    for (auto& c : s)
        c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    if (s == "falling" || s == "fall")
        return MonitorEventTrigger::Falling;
    if (s == "level" || s == "high")
        return MonitorEventTrigger::Level;
    if (s == "below" || s == "lt")
        return MonitorEventTrigger::Below;
    if (s == "above" || s == "gt")
        return MonitorEventTrigger::Above;
    return MonitorEventTrigger::Rising;
}

MonitorEventDelivery ParseEventDelivery(const char* d)
{
    if (!d || !d[0])
        return MonitorEventDelivery::Pulse;
    std::string s = d;
    for (auto& c : s)
        c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    if (s == "latch" || s == "hold")
        return MonitorEventDelivery::Latch;
    return MonitorEventDelivery::Pulse;
}

bool ParseEventSource(const char* src, MonitorSampleKind& kind, bool& isEstop)
{
    isEstop = false;
    if (!src || !src[0])
        return false;
    std::string k = src;
    for (auto& c : k)
        c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    if (k == "estop" || k == "emergency")
        isEstop = true;
    if (k == "sample" || k == "sampleref")
        kind = MonitorSampleKind::Unknown;
    else if (k == "axisidle" || k == "idle")
        kind = MonitorSampleKind::Param;
    else if (k == "axisalarm" || k == "alarm")
        kind = MonitorSampleKind::AxisStatus;
    else
        kind = ParseSampleKind(src);
    return kind != MonitorSampleKind::Unknown || isEstop || k == "sample" || k == "sampleref" ||
           k == "axisidle" || k == "idle" || k == "axisalarm" || k == "alarm";
}

constexpr int kMaxSampleCatalog = 128;

bool ParseConfigBool(const char* value, bool defaultValue)
{
    if (!value || !value[0])
        return defaultValue;
    std::string v = value;
    for (auto& c : v)
        c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    if (v == "0" || v == "false" || v == "no" || v == "off")
        return false;
    if (v == "1" || v == "true" || v == "yes" || v == "on")
        return true;
    return defaultValue;
}

bool LoadOneSampleDef(const std::string& prefix, int catalogIndex, MonitorSampleDef& def, std::string& err)
{
    char buf[256];
    buf[0] = '\0';
    const std::string nameKey = prefix + "name";
    const std::string kindKey = prefix + "kind";
    if (PCFG_GetString(nameKey.c_str(), buf, sizeof buf) != 0)
        return false;
    def = {};
    def.name = buf;
    def.catalogIndex = catalogIndex;
    def.enabled = true;
    def.fromLimits = false;
    buf[0] = '\0';
    if (PCFG_GetString(kindKey.c_str(), buf, sizeof buf) != 0) {
        err = "missing " + kindKey;
        return true;
    }
    def.kind = ParseSampleKind(buf);
    if (def.kind == MonitorSampleKind::Unknown) {
        err = std::string("unknown sample kind: ") + buf;
        return true;
    }
    const std::string indexKey = prefix + "index";
    const std::string axisKey = prefix + "axis";
    const std::string bitKey = prefix + "bit";
    buf[0] = '\0';
    if (PCFG_GetString(indexKey.c_str(), buf, sizeof buf) == 0)
        def.index = atoi(buf);
    else if (PCFG_GetString(axisKey.c_str(), buf, sizeof buf) == 0)
        def.index = atoi(buf);
    else if (PCFG_GetString(bitKey.c_str(), buf, sizeof buf) == 0)
        def.index = atoi(buf);
    const std::string paramKey = prefix + "param";
    buf[0] = '\0';
    if (PCFG_GetString(paramKey.c_str(), buf, sizeof buf) == 0)
        def.paramName = buf;
    const std::string pollKey = prefix + "pollPeriodMs";
    buf[0] = '\0';
    if (PCFG_GetString(pollKey.c_str(), buf, sizeof buf) == 0)
        def.pollPeriodMs = atoi(buf);
    const std::string pollModeKey = prefix + "pollMode";
    buf[0] = '\0';
    if (PCFG_GetString(pollModeKey.c_str(), buf, sizeof buf) == 0 && buf[0]) {
        std::string m = buf;
        for (auto& c : m)
            c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        if (m == "once" || m == "manual" || m == "onDemand" || m == "on_demand")
            def.pollPeriodMs = -1;
        else if (m == "fast" || m == "high")
            def.pollPeriodMs = 0;
    }
    const std::string hotKey = prefix + "hot";
    buf[0] = '\0';
    if (PCFG_GetString(hotKey.c_str(), buf, sizeof buf) == 0) {
        def.hotConfigured = true;
        def.hotSnapshot = ParseConfigBool(buf, true);
    }
    return true;
}

} // namespace

bool MonitorService::LoadSampleCatalog(std::string& err)
{
    sampleCatalog_.clear();
    char buf[256];
    int declaredCount = 0;
    if (PCFG_GetString("monitor.sampleCount", buf, sizeof buf) == 0)
        declaredCount = atoi(buf);
    if (declaredCount > kMaxSampleCatalog) {
        err = "monitor.sampleCount exceeds catalog max " + std::to_string(kMaxSampleCatalog);
        return false;
    }
    if (declaredCount > 0) {
        for (int i = 0; i < declaredCount; ++i) {
            MonitorSampleDef def;
            const std::string prefix = "monitor.samples." + std::to_string(i) + ".";
            if (!LoadOneSampleDef(prefix, i, def, err)) {
                err = "missing monitor.samples." + std::to_string(i) + ".name";
                return false;
            }
            if (!err.empty())
                return false;
            sampleCatalog_.push_back(std::move(def));
        }
    } else {
        for (int i = 0; i < kMaxSampleCatalog; ++i) {
            MonitorSampleDef def;
            const std::string prefix = "monitor.samples." + std::to_string(i) + ".";
            if (!LoadOneSampleDef(prefix, i, def, err))
                break;
            if (!err.empty())
                return false;
            sampleCatalog_.push_back(std::move(def));
        }
    }
    buf[0] = '\0';
    limitsEnabled_ = true;
    if (PCFG_GetString("monitor.limitsEnabled", buf, sizeof buf) == 0)
        limitsEnabled_ = ParseConfigBool(buf, true);
    if (sampleCatalog_.empty() && !limitsEnabled_) {
        err = "monitor.samples catalog empty (set limitsEnabled or add samples)";
        return false;
    }
    if (!LoadSampleEnabledOverlay(err))
        return false;
    return true;
}

std::string MonitorService::SampleEnabledStatePathUtf8() const
{
    if (configPathUtf8_.empty())
        return {};
    const size_t slash = configPathUtf8_.find_last_of("/\\");
    if (slash == std::string::npos)
        return "monitor-sample-state.json";
    return configPathUtf8_.substr(0, slash + 1) + "monitor-sample-state.json";
}

bool MonitorService::LoadSampleEnabledOverlay(std::string& err)
{
    err.clear();
    for (auto& c : sampleCatalog_)
        c.enabled = true;
    const std::string path = SampleEnabledStatePathUtf8();
    if (path.empty())
        return true;
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return true;
    std::ostringstream oss;
    oss << in.rdbuf();
    const std::string content = oss.str();
    auto isDisabled = [&](int idx) {
        char p1[32];
        char p2[32];
        snprintf(p1, sizeof p1, "\"%d\": false", idx);
        snprintf(p2, sizeof p2, "\"%d\":false", idx);
        return content.find(p1) != std::string::npos || content.find(p2) != std::string::npos;
    };
    for (auto& c : sampleCatalog_) {
        if (c.catalogIndex >= 0 && isDisabled(c.catalogIndex))
            c.enabled = false;
    }
    return true;
}

bool MonitorService::SaveSampleEnabledOverlay(std::string& err)
{
    err.clear();
    const std::string path = SampleEnabledStatePathUtf8();
    if (path.empty())
        return true;
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        err = "cannot write " + path;
        return false;
    }
    out << "{\n  \"version\": 1,\n  \"samples\": {\n";
    bool first = true;
    for (const auto& c : sampleCatalog_) {
        if (c.catalogIndex < 0 || c.enabled)
            continue;
        if (!first)
            out << ",\n";
        out << "    \"" << c.catalogIndex << "\": false";
        first = false;
    }
    out << "\n  }\n}\n";
    return true;
}

bool MonitorService::RebuildActiveSamples(std::string& err)
{
    allActive_.clear();
    for (const auto& c : sampleCatalog_) {
        if (!c.enabled)
            continue;
        allActive_.push_back(c);
    }
    if (limitsEnabled_) {
        if (!AppendLimitSamplesFromConfig(err))
            return false;
    }
    if (allActive_.size() > kMaxSampleCatalog) {
        err = "enabled active samples + limits exceed catalog max " + std::to_string(kMaxSampleCatalog) +
            " (disable points in Monitor Viewer or monitor.limitsEnabled)";
        return false;
    }

    std::vector<std::string> eventSampleNames;
    for (const auto& ev : events_) {
        if (!ev.sampleName.empty())
            eventSampleNames.push_back(ev.sampleName);
    }

    for (auto& def : allActive_) {
        if (def.fromLimits)
            continue;
        for (const auto& sn : eventSampleNames) {
            if (sn == def.name && IsPollOnceSample(def)) {
                def.pollPeriodMs = pollMs_;
                break;
            }
        }
    }

    samples_.clear();
    for (const auto& def : allActive_) {
        if (def.fromLimits)
            continue;
        bool hot = ShouldHotSample(def);
        for (const auto& sn : eventSampleNames) {
            if (sn == def.name) {
                hot = true;
                break;
            }
        }
        if (!hot)
            continue;
        samples_.push_back(def);
    }
    if (samples_.size() > kPmonMaxSamples) {
        err = "hot snapshot slots exceed kPmonMaxSamples=" + std::to_string(kPmonMaxSamples) +
            " (set monitor.samples.N.hot:false, raise pollPeriodMs, or disable limits/catalog)";
        return false;
    }

    activeRuntime_.assign(allActive_.size(), MonitorSampleRuntime{});

    if (!events_.empty())
        return RemapEventSampleIndices(err);
    return true;
}

bool MonitorService::LoadSampleDefinitions(std::string& err)
{
    if (!LoadSampleCatalog(err))
        return false;
    return RebuildActiveSamples(err);
}

bool MonitorService::RemapEventSampleIndices(std::string& err)
{
    for (auto& def : events_) {
        if (def.sampleName.empty())
            continue;
        def.sampleIndex = -1;
        for (size_t s = 0; s < samples_.size(); ++s) {
            if (samples_[s].name == def.sampleName) {
                def.sampleIndex = static_cast<int>(s);
                break;
            }
        }
    }
    for (const auto& def : events_) {
        if (!def.sampleName.empty() && def.sampleIndex < 0) {
            err = "event sampleName not in enabled samples: " + def.sampleName +
                " (enable catalog entry or fix event)";
            return false;
        }
    }
    return true;
}

bool MonitorService::ReloadFromConfigFile(std::string& err)
{
    return LoadSettings(err);
}

bool MonitorService::AppendLimitSamplesFromConfig(std::string& err)
{
    char buf[512];
    buf[0] = '\0';
    if (PCFG_GetString("monitor.limitAxes", buf, sizeof buf) != 0 || !buf[0])
        return true;
    const std::vector<int> axes = ParseAxisList(buf, axisCount_);
    if (axes.empty()) {
        err = "monitor.limitAxes parsed empty";
        return false;
    }
    std::string fields =
        "fwdIn,revIn,datumIn,fsLimit,rsLimit,fwdHard,revHard,fsExceeded,rsExceeded";
    buf[0] = '\0';
    if (PCFG_GetString("monitor.limitFields", buf, sizeof buf) == 0 && buf[0])
        fields = buf;
    std::vector<std::string> fieldTokens;
    {
        std::string f = fields;
        for (auto& c : f) {
            if (c == ' ' || c == ';')
                c = ',';
        }
        size_t i = 0;
        while (i < f.size()) {
            while (i < f.size() && f[i] == ',')
                ++i;
            if (i >= f.size())
                break;
            const size_t comma = f.find(',', i);
            const size_t end = comma == std::string::npos ? f.size() : comma;
            std::string tok = f.substr(i, end - i);
            if (!tok.empty())
                fieldTokens.push_back(tok);
            i = end + 1;
        }
    }
    if (fieldTokens.empty()) {
        err = "monitor.limitFields empty";
        return false;
    }
    for (int axis : axes) {
        for (const std::string& ft : fieldTokens) {
            const MonitorSampleKind kind = LimitFieldKind(ft);
            if (kind == MonitorSampleKind::Unknown) {
                err = "unknown monitor.limitFields entry: " + ft;
                return false;
            }
            MonitorSampleDef def;
            def.kind = kind;
            def.index = axis;
            def.fromLimits = true;
            def.catalogIndex = -1;
            def.hotConfigured = true;
            def.hotSnapshot = false;
            def.pollPeriodMs = -1;
            def.name = "轴" + std::to_string(axis) + " " + LimitFieldLabel(kind);
            {
                std::string ftKey = ft;
                for (auto& c : ftKey)
                    c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
                def.pollKey = std::to_string(axis) + ":" + ftKey;
            }
            allActive_.push_back(std::move(def));
        }
    }
    return true;
}

bool MonitorService::LoadEventDefinitions(std::string& err)
{
    events_.clear();
    eventRuntime_.clear();
    char buf[256];
    int count = 0;
    if (PCFG_GetString("monitor.eventCount", buf, sizeof buf) == 0)
        count = atoi(buf);
    if (count <= 0)
        return true;
    if (count > static_cast<int>(kPmonMaxEvents)) {
        err = "monitor.eventCount exceeds kPmonMaxEvents";
        return false;
    }
    for (int i = 0; i < count; ++i) {
        const std::string prefix = "monitor.events." + std::to_string(i) + ".";
        MonitorEventDef def;
        buf[0] = '\0';
        const std::string nameKey = prefix + "name";
        const std::string sourceKey = prefix + "source";
        if (PCFG_GetString(nameKey.c_str(), buf, sizeof buf) != 0) {
            err = "missing " + nameKey;
            return false;
        }
        def.name = buf;
        buf[0] = '\0';
        if (PCFG_GetString(sourceKey.c_str(), buf, sizeof buf) != 0) {
            err = "missing " + sourceKey;
            return false;
        }
        bool isEstop = false;
        if (!ParseEventSource(buf, def.sourceKind, isEstop)) {
            err = std::string("unknown event source: ") + buf;
            return false;
        }
        def.estopSource = isEstop;
        if (isEstop) {
            def.sourceKind = MonitorSampleKind::DigitalIn;
            // 急停 DI 抖动时避免反复触发；可在配置里覆盖 debounceMs
            if (def.debounceMs <= 0)
                def.debounceMs = 50;
        }
        const std::string triggerKey = prefix + "trigger";
        buf[0] = '\0';
        if (PCFG_GetString(triggerKey.c_str(), buf, sizeof buf) == 0)
            def.trigger = ParseEventTrigger(buf);
        const std::string deliveryKey = prefix + "delivery";
        buf[0] = '\0';
        if (PCFG_GetString(deliveryKey.c_str(), buf, sizeof buf) == 0)
            def.delivery = ParseEventDelivery(buf);
        const std::string debounceKey = prefix + "debounceMs";
        buf[0] = '\0';
        if (PCFG_GetString(debounceKey.c_str(), buf, sizeof buf) == 0)
            def.debounceMs = std::max(0, atoi(buf));
        const std::string thresholdKey = prefix + "threshold";
        buf[0] = '\0';
        if (PCFG_GetString(thresholdKey.c_str(), buf, sizeof buf) == 0)
            def.threshold = static_cast<float>(atof(buf));
        def.index = estopInBit_;
        const std::string indexKey = prefix + "index";
        const std::string axisKey = prefix + "axis";
        const std::string bitKey = prefix + "bit";
        const std::string sampleIndexKey = prefix + "sampleIndex";
        buf[0] = '\0';
        if (isEstop) {
            def.index = estopInBit_;
        } else if (PCFG_GetString(bitKey.c_str(), buf, sizeof buf) == 0) {
            def.index = atoi(buf);
        } else if (PCFG_GetString(axisKey.c_str(), buf, sizeof buf) == 0) {
            def.index = atoi(buf);
        } else if (PCFG_GetString(indexKey.c_str(), buf, sizeof buf) == 0) {
            def.index = atoi(buf);
        }
        const std::string sampleNameKey = prefix + "sampleName";
        buf[0] = '\0';
        if (PCFG_GetString(sampleNameKey.c_str(), buf, sizeof buf) == 0)
            def.sampleName = buf;
        def.sampleIndex = -1;
        buf[0] = '\0';
        if (PCFG_GetString(sampleIndexKey.c_str(), buf, sizeof buf) == 0)
            def.sampleIndex = atoi(buf);
        else if (!def.sampleName.empty()) {
            for (size_t s = 0; s < samples_.size(); ++s) {
                if (samples_[s].name == def.sampleName) {
                    def.sampleIndex = static_cast<int>(s);
                    break;
                }
            }
            if (def.sampleIndex < 0) {
                err = "event sampleName not found in monitor.samples: " + def.sampleName;
                return false;
            }
        }
        const std::string paramKey = prefix + "param";
        buf[0] = '\0';
        if (PCFG_GetString(paramKey.c_str(), buf, sizeof buf) == 0)
            def.paramName = buf;
        std::string srcLower;
        {
            char srcBuf[64]{};
            if (PCFG_GetString(sourceKey.c_str(), srcBuf, sizeof srcBuf) == 0)
                srcLower = srcBuf;
            for (auto& c : srcLower)
                c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        }
        if (srcLower == "axisidle" || srcLower == "idle") {
            def.sourceKind = MonitorSampleKind::Param;
            def.paramName = "IDLE";
        } else if (srcLower == "axisalarm" || srcLower == "alarm") {
            def.sourceKind = MonitorSampleKind::AxisStatus;
        }
        if (srcLower == "sample" || srcLower == "sampleref") {
            if (def.sampleIndex < 0) {
                err = "event source=sample requires sampleIndex or sampleName";
                return false;
            }
        }
        events_.push_back(std::move(def));
    }
    eventRuntime_.assign(events_.size(), MonitorEventRuntime{});
    return true;
}

void MonitorService::PushEventQueue(uint16_t eventIndex, uint64_t timestampUs)
{
    auto* b = SharedSnapshot::Instance().block();
    if (!b)
        return;
    const uint32_t seq = ++b->hdr.eventQueueSeq;
    const uint32_t slot = eventQueueWrite_ % kPmonEventQueueSize;
    eventQueueWrite_++;
    b->eventQueue[slot].queueSeq = seq;
    b->eventQueue[slot].eventIndex = eventIndex;
    b->eventQueue[slot].reserved = 0;
    b->eventQueue[slot].timestampUs = timestampUs;
}

bool MonitorService::ResolveEventCondition(const MonitorEventDef& def, bool estop, uint32_t diBits,
    const MonitorSnapshotBlock& block, bool& outBool, float& outValue) const
{
    outBool = false;
    outValue = 0.f;
    if (def.estopSource) {
        outBool = estop;
        outValue = estop ? 1.f : 0.f;
        return true;
    }
    const uint32_t sampleN = std::min(block.hdr.sampleCount, kPmonMaxSamples);
    auto readSample = [&](int si, float& fv) -> bool {
        if (si < 0 || si >= static_cast<int>(sampleN))
            return false;
        fv = block.samples[si].value;
        return block.samples[si].ok != 0;
    };
    switch (def.sourceKind) {
    case MonitorSampleKind::DigitalIn:
        outBool = ((diBits >> def.index) & 1u) != 0;
        outValue = outBool ? 1.f : 0.f;
        return true;
    case MonitorSampleKind::AxisStatus:
        if (def.index >= 0 && def.index < static_cast<int>(block.hdr.axisCount)) {
            outBool = block.axes[def.index].alarm != 0;
            outValue = static_cast<float>(block.axes[def.index].alarm);
            return true;
        }
        return false;
    case MonitorSampleKind::Param:
        if (def.paramName == "IDLE" || def.paramName == "idle") {
            if (def.index >= 0 && def.index < static_cast<int>(block.hdr.axisCount)) {
                outBool = block.axes[def.index].idle != 0;
                outValue = outBool ? 1.f : 0.f;
                return true;
            }
        }
        return false;
    default:
        break;
    }
    if (def.sampleIndex >= 0) {
        float fv = 0.f;
        if (!readSample(def.sampleIndex, fv))
            return false;
        outValue = fv;
        outBool = fv != 0.f;
        return true;
    }
    if (!zHandle_)
        return false;
    auto& z = ZMotionBridge::Instance();
    std::string err;
    float fv = 0.f;
    int iv = 0;
    bool ok = false;
    switch (def.sourceKind) {
    case MonitorSampleKind::Table:
        ok = z.ReadTable(zHandle_, def.index, fv, err);
        break;
    case MonitorSampleKind::Vr:
        ok = z.ReadVr(zHandle_, def.index, fv, err);
        break;
    case MonitorSampleKind::RemainBuffer:
        ok = z.GetRemainBuffer(zHandle_, def.index >= 0 ? def.index : masterAxis_, iv, err);
        fv = static_cast<float>(iv);
        break;
    case MonitorSampleKind::AxisMpos:
        if (def.index >= 0 && def.index < static_cast<int>(kPmonMaxAxes))
            fv = block.axes[def.index].mpos, ok = true;
        break;
    default:
        return false;
    }
    if (!ok)
        return false;
    outValue = fv;
    outBool = fv != 0.f;
    return true;
}

void MonitorService::EvaluateEvents(bool estop, uint32_t diBits)
{
    auto* b = SharedSnapshot::Instance().block();
    if (!b)
        return;
    const uint32_t n = static_cast<uint32_t>(std::min(events_.size(), static_cast<size_t>(kPmonMaxEvents)));
    b->hdr.eventCount = n;
    const uint64_t nowUs = NowUs();
    for (uint32_t i = 0; i < kPmonMaxEvents; ++i) {
        if (i < n) {
            strncpy_s(b->events[i].name, events_[i].name.c_str(), _TRUNCATE);
        } else {
            b->events[i] = {};
        }
    }
    for (uint32_t i = 0; i < n; ++i) {
        const auto& def = events_[i];
        auto& rt = eventRuntime_[i];
        bool rawBool = false;
        float value = 0.f;
        if (!ResolveEventCondition(def, estop, diBits, *b, rawBool, value))
            rawBool = false;

        bool condition = rawBool;
        if (def.trigger == MonitorEventTrigger::Below)
            condition = value < def.threshold;
        else if (def.trigger == MonitorEventTrigger::Above)
            condition = value > def.threshold;

        const auto now = std::chrono::steady_clock::now();
        if (condition != rt.debouncedLevel) {
            if (rt.lastFlip.time_since_epoch().count() == 0)
                rt.lastFlip = now;
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::milliseconds>(now - rt.lastFlip).count();
            if (def.debounceMs <= 0 || elapsed >= def.debounceMs) {
                rt.prevDebouncedLevel = rt.debouncedLevel;
                rt.debouncedLevel = condition;
                rt.lastFlip = now;
            }
        } else {
            rt.lastFlip = now;
        }

        b->events[i].level = rt.debouncedLevel ? 1 : 0;

        bool fire = false;
        switch (def.trigger) {
        case MonitorEventTrigger::Rising:
        case MonitorEventTrigger::Level:
        case MonitorEventTrigger::Below:
        case MonitorEventTrigger::Above:
            fire = rt.debouncedLevel && !rt.prevDebouncedLevel;
            break;
        case MonitorEventTrigger::Falling:
            fire = !rt.debouncedLevel && rt.prevDebouncedLevel;
            break;
        }

        // latch 急停：一次按下保持有效，未 Ack 前不因边沿抖动重复 fire / 入队
        if (fire && def.estopSource && def.delivery == MonitorEventDelivery::Latch &&
            b->events[i].latched != 0)
            fire = false;

        if (fire) {
            b->events[i].fireCount++;
            b->events[i].lastFireUs = nowUs;
            if (def.delivery == MonitorEventDelivery::Pulse)
                PushEventQueue(static_cast<uint16_t>(i), nowUs);
            else
                b->events[i].latched = 1;
        }
        if (def.delivery == MonitorEventDelivery::Latch && rt.debouncedLevel)
            b->events[i].latched = 1;
    }
}

bool MonitorService::ShouldHotSample(const MonitorSampleDef& def) const
{
    if (def.hotConfigured)
        return def.hotSnapshot;
    switch (def.kind) {
    case MonitorSampleKind::DigitalIn:
    case MonitorSampleKind::DigitalOut:
    case MonitorSampleKind::RemainBuffer:
    case MonitorSampleKind::Param:
        return true;
    default:
        return false;
    }
}

bool MonitorService::IsPollOnceSample(const MonitorSampleDef& def) const
{
    if (def.pollPeriodMs < 0)
        return true;
    return false;
}

int MonitorService::EffectivePollPeriodMs(const MonitorSampleDef& def) const
{
    if (def.pollPeriodMs < 0)
        return -1;
    if (def.pollPeriodMs > 0)
        return std::max(def.pollPeriodMs, pollMs_);
    if (ShouldHotSample(def))
        return pollMs_;
    switch (def.kind) {
    case MonitorSampleKind::Table:
    case MonitorSampleKind::Vr:
        return -1;
    case MonitorSampleKind::AxisMpos:
    case MonitorSampleKind::AxisDpos:
    case MonitorSampleKind::AxisMspeed:
    case MonitorSampleKind::AxisStatus:
        return defaultMediumPollMs_;
    case MonitorSampleKind::LimitFwdIn:
    case MonitorSampleKind::LimitRevIn:
    case MonitorSampleKind::LimitDatumIn:
    case MonitorSampleKind::FsLimit:
    case MonitorSampleKind::RsLimit:
    case MonitorSampleKind::LimitFwdHard:
    case MonitorSampleKind::LimitRevHard:
    case MonitorSampleKind::FsExceeded:
    case MonitorSampleKind::RsExceeded:
        return -1;
    default:
        return pollMs_;
    }
}

bool MonitorService::SampleDueForPoll(const MonitorSampleDef& def, size_t activeIndex, uint64_t nowUs,
    bool forceOnce) const
{
    if (activeIndex >= activeRuntime_.size())
        return forceOnce;
    if (IsPollOnceSample(def))
        return forceOnce;
    if (ShouldHotSample(def))
        return true;
    const int periodMs = EffectivePollPeriodMs(def);
    if (periodMs < 0)
        return forceOnce;
    const uint64_t periodUs = static_cast<uint64_t>(periodMs) * 1000ull;
    const uint64_t last = activeRuntime_[activeIndex].lastPollUs;
    if (last == 0)
        return true;
    return nowUs >= last + periodUs;
}

bool MonitorService::PollOneSampleValue(const MonitorSampleDef& def, MonitorSnapshotBlock* block, float& fv,
    int32_t& okOut, std::string& err)
{
    auto& z = ZMotionBridge::Instance();
    int iv = 0;
    bool ok = false;
    fv = 0.f;
    if (!zHandle_) {
        okOut = 0;
        return false;
    }
    switch (def.kind) {
    case MonitorSampleKind::Table:
        ok = z.ReadTable(zHandle_, def.index, fv, err);
        break;
    case MonitorSampleKind::Vr:
        ok = z.ReadVr(zHandle_, def.index, fv, err);
        break;
    case MonitorSampleKind::AxisMpos:
        if (block && def.index >= 0 && def.index < static_cast<int>(block->hdr.axisCount))
            fv = block->axes[def.index].mpos, ok = true;
        else
            ok = z.ReadAxis(zHandle_, def.index, true, fv, fv, err, false);
        break;
    case MonitorSampleKind::AxisDpos:
        if (block && def.index >= 0 && def.index < static_cast<int>(block->hdr.axisCount))
            fv = block->axes[def.index].dpos, ok = true;
        else
            ok = z.ReadAxis(zHandle_, def.index, false, fv, fv, err, false);
        break;
    case MonitorSampleKind::AxisMspeed:
        if (block && def.index >= 0 && def.index < static_cast<int>(block->hdr.axisCount))
            fv = block->axes[def.index].mspeed, ok = true;
        else {
            float pos = 0.f;
            ok = z.ReadAxis(zHandle_, def.index, true, pos, fv, err, true);
        }
        break;
    case MonitorSampleKind::AxisStatus:
        ok = z.ReadAxisStatus(zHandle_, def.index, iv, err);
        fv = static_cast<float>(iv);
        break;
    case MonitorSampleKind::DigitalIn:
        ok = z.ReadIn(zHandle_, def.index, iv, err);
        fv = static_cast<float>(iv);
        break;
    case MonitorSampleKind::DigitalOut:
        ok = z.ReadOp(zHandle_, def.index, iv, err);
        fv = static_cast<float>(iv);
        break;
    case MonitorSampleKind::RemainBuffer:
        ok = z.GetRemainBuffer(zHandle_, def.index >= 0 ? def.index : masterAxis_, iv, err);
        fv = static_cast<float>(iv);
        break;
    case MonitorSampleKind::Param:
        ok = z.ReadParam(zHandle_, def.paramName.c_str(), def.index, fv, err);
        break;
    case MonitorSampleKind::LimitFwdIn:
    case MonitorSampleKind::LimitRevIn:
    case MonitorSampleKind::LimitDatumIn:
    case MonitorSampleKind::FsLimit:
    case MonitorSampleKind::RsLimit:
    case MonitorSampleKind::LimitFwdHard:
    case MonitorSampleKind::LimitRevHard:
    case MonitorSampleKind::FsExceeded:
    case MonitorSampleKind::RsExceeded: {
        const std::string fieldKey = LimitKindFieldKey(def.kind);
        ok = z.ReadLimitField(zHandle_, def.index, fieldKey.c_str(), fv, err);
        break;
    }
    default:
        err = "unsupported kind";
        ok = false;
    }
    okOut = ok ? 1 : 0;
    if (!zHandle_)
        return false;
    return true;
}

void MonitorService::PublishSparseSamples(uint64_t nowUs)
{
    auto* b = SharedSnapshot::Instance().block();
    if (!b)
        return;
    const uint32_t n = static_cast<uint32_t>(
        std::min(allActive_.size(), static_cast<size_t>(kPmonMaxSparseSamples)));
    b->hdr.sparseSampleCount = n;
    for (uint32_t i = 0; i < kPmonMaxSparseSamples; ++i) {
        if (i < n) {
            const auto& def = allActive_[i];
            auto& rt = activeRuntime_[i];
            auto& sp = b->sparseSamples[i];
            sp.catalogId = def.catalogIndex >= 0 ? static_cast<uint16_t>(def.catalogIndex) : kPmonSparseCatalogNone;
            sp.value = rt.value;
            sp.ok = rt.ok;
            sp.kind = static_cast<uint8_t>(def.kind);
            sp.lastUpdateUs = rt.lastUpdateUs;
            strncpy_s(sp.name, def.name.c_str(), _TRUNCATE);
            const int periodMs = EffectivePollPeriodMs(def);
            if (IsPollOnceSample(def))
                sp.stale = rt.lastUpdateUs == 0 ? 1 : 0;
            else if (periodMs > 0) {
                const uint64_t periodUs = static_cast<uint64_t>(periodMs) * 1000ull;
                sp.stale = (rt.lastUpdateUs == 0 || nowUs > rt.lastUpdateUs + periodUs) ? 1 : 0;
            } else
                sp.stale = 0;
        } else {
            b->sparseSamples[i] = {};
        }
    }
}

bool MonitorService::PollActiveSample(int catalogIndex, const char* nameUtf8, std::string& err)
{
    err.clear();
    auto* b = SharedSnapshot::Instance().block();
    if (!b) {
        err = "snapshot unavailable";
        return false;
    }
    if (activeRuntime_.size() != allActive_.size())
        activeRuntime_.assign(allActive_.size(), MonitorSampleRuntime{});
    auto nameOrKeyMatch = [](const MonitorSampleDef& d, const char* q) {
        if (!q || !q[0])
            return false;
        if (_stricmp(d.name.c_str(), q) == 0)
            return true;
        if (!d.pollKey.empty() && _stricmp(d.pollKey.c_str(), q) == 0)
            return true;
        return false;
    };

    int ai = -1;
    if (catalogIndex >= 0 && catalogIndex != static_cast<int>(kPmonSparseCatalogNone)) {
        for (size_t i = 0; i < allActive_.size(); ++i) {
            if (!allActive_[i].fromLimits && allActive_[i].catalogIndex == catalogIndex) {
                ai = static_cast<int>(i);
                break;
            }
        }
    } else if (nameUtf8 && nameUtf8[0]) {
        for (size_t i = 0; i < allActive_.size(); ++i) {
            if (nameOrKeyMatch(allActive_[i], nameUtf8)) {
                ai = static_cast<int>(i);
                break;
            }
        }
    }
    if (ai < 0) {
        err = "sample not active or unknown";
        return false;
    }
    if (!zHandle_) {
        err = "board not connected";
        return false;
    }
    const uint64_t nowUs = NowUs();
    float fv = 0.f;
    int32_t ok = 0;
    const auto& def = allActive_[static_cast<size_t>(ai)];
    if (!PollOneSampleValue(def, b, fv, ok, err)) {
        err = "poll failed";
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(snapshotMu_);
        activeRuntime_[static_cast<size_t>(ai)].value = fv;
        activeRuntime_[static_cast<size_t>(ai)].ok = ok;
        activeRuntime_[static_cast<size_t>(ai)].lastPollUs = nowUs;
        activeRuntime_[static_cast<size_t>(ai)].lastUpdateUs = nowUs;

        if (def.catalogIndex >= 0) {
            const uint32_t hotN = static_cast<uint32_t>(
                std::min(samples_.size(), static_cast<size_t>(kPmonMaxSamples)));
            for (uint32_t i = 0; i < hotN; ++i) {
                if (samples_[i].catalogIndex != def.catalogIndex)
                    continue;
                b->samples[i].value = fv;
                b->samples[i].ok = ok;
                break;
            }
        }
        PublishSparseSamples(nowUs);
        b->hdr.sequence++;
        b->hdr.timestampUs = nowUs;
    }
    return true;
}

bool MonitorService::PollAllManualSamples(std::string& err)
{
    err.clear();
    auto* b = SharedSnapshot::Instance().block();
    if (!b) {
        err = "snapshot unavailable";
        return false;
    }
    if (!zHandle_) {
        err = "board not connected";
        return false;
    }
    if (activeRuntime_.size() != allActive_.size())
        activeRuntime_.assign(allActive_.size(), MonitorSampleRuntime{});

    const uint64_t nowUs = NowUs();
    std::string pollErr;
    int polled = 0;
    int okCount = 0;
    int failCount = 0;
    std::string failDetail;
    for (size_t i = 0; i < allActive_.size(); ++i) {
        const auto& def = allActive_[i];
        if (!IsPollOnceSample(def))
            continue;
        ++polled;
        float fv = 0.f;
        int32_t ok = 0;
        pollErr.clear();
        if (PollOneSampleValue(def, b, fv, ok, pollErr)) {
            activeRuntime_[i].value = fv;
            activeRuntime_[i].ok = ok;
            activeRuntime_[i].lastPollUs = nowUs;
            activeRuntime_[i].lastUpdateUs = nowUs;
            if (ok)
                ++okCount;
            else {
                ++failCount;
                if (failDetail.size() < 480) {
                    if (!failDetail.empty())
                        failDetail += "; ";
                    failDetail += def.pollKey.empty() ? def.name : def.pollKey;
                    failDetail += ": ";
                    failDetail += pollErr.empty() ? "ok=0" : pollErr;
                }
            }
        } else {
            activeRuntime_[i].ok = 0;
            ++failCount;
            if (failDetail.size() < 480) {
                if (!failDetail.empty())
                    failDetail += "; ";
                failDetail += def.pollKey.empty() ? def.name : def.pollKey;
                failDetail += ": ";
                failDetail += pollErr.empty() ? "poll failed" : pollErr;
            }
        }
    }

    const uint32_t hotN = static_cast<uint32_t>(
        std::min(samples_.size(), static_cast<size_t>(kPmonMaxSamples)));
    std::lock_guard<std::mutex> lock(snapshotMu_);
    for (uint32_t hi = 0; hi < hotN; ++hi) {
        for (size_t j = 0; j < allActive_.size(); ++j) {
            const auto& a = allActive_[j];
            if (a.catalogIndex >= 0 && a.catalogIndex == samples_[hi].catalogIndex) {
                const auto& rt = activeRuntime_[j];
                b->samples[hi].value = rt.value;
                b->samples[hi].ok = rt.ok;
                break;
            }
        }
    }
    PublishSparseSamples(nowUs);
    b->hdr.sequence++;
    b->hdr.timestampUs = nowUs;
    {
        char summary[160];
        sprintf_s(summary, "PollAllManual polled=%d ok=%d fail=%d", polled, okCount, failCount);
        PlatformLog::AppInfo("Monitor", summary);
        if (failCount > 0) {
            std::string warn = summary;
            if (!failDetail.empty()) {
                warn += " | ";
                warn += failDetail;
            }
            PlatformLog::AppWarn("Monitor", warn.c_str());
            PlatformLog::Audit("Monitor", "PollAllManual", summary, "partial");
        } else if (polled > 0) {
            PlatformLog::Audit("Monitor", "PollAllManual", summary, "ok");
        }
    }
    return true;
}

void MonitorService::PollConfiguredSamples()
{
    auto* b = SharedSnapshot::Instance().block();
    if (!b)
        return;
    if (activeRuntime_.size() != allActive_.size())
        activeRuntime_.assign(allActive_.size(), MonitorSampleRuntime{});

    const uint32_t hotN = static_cast<uint32_t>(
        std::min(samples_.size(), static_cast<size_t>(kPmonMaxSamples)));
    for (uint32_t i = 0; i < kPmonMaxSamples; ++i) {
        if (i < hotN) {
            strncpy_s(b->samples[i].name, samples_[i].name.c_str(), _TRUNCATE);
            b->samples[i].kind = static_cast<uint8_t>(samples_[i].kind);
        } else {
            b->samples[i] = {};
        }
    }

    const uint64_t nowUs = NowUs();
    std::string err;

    for (size_t i = 0; i < allActive_.size(); ++i) {
        const auto& def = allActive_[i];
        if (!SampleDueForPoll(def, i, nowUs))
            continue;
        float fv = 0.f;
        int32_t ok = 0;
        if (PollOneSampleValue(def, b, fv, ok, err)) {
            activeRuntime_[i].value = fv;
            activeRuntime_[i].ok = ok;
            activeRuntime_[i].lastPollUs = nowUs;
            activeRuntime_[i].lastUpdateUs = nowUs;
        } else if (!zHandle_) {
            activeRuntime_[i].ok = 0;
        }
    }

    auto findActiveIndex = [&](const MonitorSampleDef& hotDef) -> int {
        for (size_t j = 0; j < allActive_.size(); ++j) {
            const auto& a = allActive_[j];
            if (hotDef.fromLimits && a.fromLimits) {
                if (a.kind == hotDef.kind && a.index == hotDef.index && a.name == hotDef.name)
                    return static_cast<int>(j);
            } else if (!hotDef.fromLimits && a.catalogIndex == hotDef.catalogIndex) {
                return static_cast<int>(j);
            }
        }
        return -1;
    };

    for (uint32_t i = 0; i < hotN; ++i) {
        const int ai = findActiveIndex(samples_[i]);
        if (ai < 0)
            continue;
        const auto& rt = activeRuntime_[static_cast<size_t>(ai)];
        b->samples[i].value = rt.value;
        b->samples[i].ok = rt.ok;
    }

    {
        std::lock_guard<std::mutex> lock(snapshotMu_);
        PublishSparseSamples(nowUs);
    }
}

void MonitorService::PollOnce()
{
    auto& z = ZMotionBridge::Instance();
    auto* b = SharedSnapshot::Instance().block();
    if (!b)
        return;
    const uint32_t n = static_cast<uint32_t>(std::min(axisCount_, static_cast<int>(kPmonMaxAxes)));
    bool estop = false;
    uint32_t diBits = 0;
    bool axisPollOk = false;
    std::string axisPollErr;
    if (zHandle_) {
        if (estopInBit_ >= 0 && estopInBit_ < 32 && z.HasDigitalIo()) {
            int v = 0;
            std::string err;
            if (z.ReadIn(zHandle_, estopInBit_, v, err))
                estop = v != 0;
        }
        for (int bit = 0; bit < 32; ++bit) {
            int v = 0;
            std::string err;
            if (z.ReadIn(zHandle_, bit, v, err) && v)
                diBits |= (1u << bit);
        }
        axisPollOk = true;
        for (uint32_t a = 0; a < n; ++a) {
            float mpos = 0.f;
            float dpos = 0.f;
            float ms = 0.f;
            float msScratch = 0.f;
            std::string err;
            if (!z.ReadAxis(zHandle_, static_cast<int>(a), true, mpos, ms, err, true)) {
                axisPollOk = false;
                axisPollErr = err;
                SetStatusMessage(err, 14);
                break;
            }
            if (!z.ReadAxis(zHandle_, static_cast<int>(a), false, dpos, msScratch, err, false)) {
                axisPollOk = false;
                axisPollErr = err;
                SetStatusMessage(err, 14);
                break;
            }
            bool idle = true;
            z.IsAxisIdle(zHandle_, static_cast<int>(a), idle, err);
            b->axes[a].mpos = mpos;
            b->axes[a].dpos = dpos;
            b->axes[a].mspeed = ms;
            b->axes[a].idle = idle ? 1 : 0;
            int st = 0;
            if (z.ReadAxisStatus(zHandle_, static_cast<int>(a), st, err))
                b->axes[a].alarm = st;
        }
        if (axisPollOk) {
            consecutivePollFailures_ = 0;
        } else {
            if (++consecutivePollFailures_ >= autoReconnectFailureThreshold_) {
                const std::string why = axisPollErr.empty() ? "axis poll failed" : axisPollErr;
                MarkBoardDisconnected(why);
            }
        }
    }
    TryAutoReconnect();
    PollConfiguredSamples();
    EvaluateEvents(estop, diBits);
    {
        std::lock_guard<std::mutex> lock(snapshotMu_);
        PublishSnapshot(n, estop, diBits);
    }
}

bool MonitorService::LoadSettings(std::string& err)
{
    if (PCFG_Load() != 0) {
        err = PCFG_GetLastError();
        return false;
    }
    char buf[256];
    axisCount_ = 4;
    if (PCFG_GetString("motion.axisCount", buf, sizeof buf) == 0)
        axisCount_ = std::max(1, atoi(buf));
    buf[0] = '\0';
    if (PCFG_GetString("motion.endpoint", buf, sizeof buf) == 0)
        endpoint_ = buf;
    if (PCFG_GetString("monitor.pollIntervalMs", buf, sizeof buf) == 0)
        pollMs_ = std::max(1, atoi(buf));
    else if (PCFG_GetString("io.digitalInPollMs", buf, sizeof buf) == 0)
        pollMs_ = std::max(1, atoi(buf));
    if (PCFG_GetString("io.estopInBit", buf, sizeof buf) == 0)
        estopInBit_ = atoi(buf);
    buf[0] = '\0';
    if (PCFG_GetString("motion.units", buf, sizeof buf) == 0)
        units_ = static_cast<float>(atof(buf));
    LoadAxisKinematicsFromConfig();
    if (PCFG_GetString("motion.timeoutMs", buf, sizeof buf) == 0)
        timeoutMs_ = std::max(500, atoi(buf));
    buf[0] = '\0';
    if (PCFG_GetString("motion.link", buf, sizeof buf) == 0)
        linkKind_ = buf;
    if (PCFG_GetString("monitor.masterAxis", buf, sizeof buf) == 0)
        masterAxis_ = atoi(buf);
    if (PCFG_GetString("monitor.defaultMediumPollMs", buf, sizeof buf) == 0)
        defaultMediumPollMs_ = std::max(pollMs_, atoi(buf));
    if (PCFG_GetString("monitor.defaultSlowPollMs", buf, sizeof buf) == 0)
        defaultSlowPollMs_ = std::max(pollMs_, atoi(buf));
    ApplyEnvIfSet("paths.rtsysHome", L"MOTION_RTSYS_HOME");
    ApplyEnvIfSet("paths.zauxDllDir", L"MOTION_ZMOTION_BIN");
    buf[0] = '\0';
    if (PCFG_GetString("paths.zauxDllDir", buf, sizeof buf) != 0 || !buf[0])
        ApplyEnvIfSet("paths.rtsysHome", L"MOTION_ZMOTION_BIN");
    if (!LoadSampleDefinitions(err))
        return false;
    if (!LoadEventDefinitions(err))
        return false;
    LoadAutoReconnectSettings();
    return RebuildActiveSamples(err);
}

void MonitorService::LoadAxisKinematicsFromConfig()
{
    for (int a = 0; a < 32; ++a) {
        axisAccel_[a] = 0.f;
        axisDecel_[a] = 0.f;
    }
    char buf[1024]{};
    std::vector<float> parsed;
    if (PCFG_GetString("motion.axisAccelJson", buf, sizeof buf) == 0 && buf[0] && ParseJsonDoubleArray(buf, parsed)) {
        for (size_t i = 0; i < parsed.size() && i < 32; ++i)
            axisAccel_[i] = parsed[i];
    }
    buf[0] = '\0';
    parsed.clear();
    if (PCFG_GetString("motion.axisDecelJson", buf, sizeof buf) == 0 && buf[0] && ParseJsonDoubleArray(buf, parsed)) {
        for (size_t i = 0; i < parsed.size() && i < 32; ++i)
            axisDecel_[i] = parsed[i];
    }
}

bool MonitorService::ConnectBoard(std::string& err)
{
    auto& z = ZMotionBridge::Instance();
    if (!z.EnsureLoaded(err))
        return false;
    if (zHandle_) {
        z.Close(zHandle_);
        zHandle_ = nullptr;
    }
    if (!UseZMotionLink(linkKind_)) {
        err = "motion.link not supported (use simulator|rtsys|ethernet)";
        return false;
    }
    const std::string ip = ResolveZMotionIp(endpoint_);
    if (!z.OpenEth(ip, timeoutMs_, zHandle_, err))
        return false;
    const float sp = connectSpeed_;
    const float fallback = std::max(sp * 10.f, 100.f);
    for (int a = 0; a < axisCount_; ++a) {
        float acc = axisAccel_[a] > 0.f ? axisAccel_[a] : fallback;
        float dec = axisDecel_[a] > 0.f ? axisDecel_[a] : acc;
        if (!z.SetupAxis(zHandle_, a, sp, acc, dec, units_, err))
            return false;
    }
    if (axisCount_ > 1) {
        if (!z.SetMerge(zHandle_, 0, false, err))
            return false;
        for (int a = 1; a < axisCount_; ++a) {
            if (!z.SetMerge(zHandle_, a, true, err))
                return false;
        }
    }
    SetStatusMessage("connected " + ip + " link=" + linkKind_);
    {
        const char* lim =
            z.HasLimitsReadApi() ? "zaux limit read APIs loaded" : "zaux limit read APIs MISSING (limits will show ok=0)";
        PlatformLog::AppInfo("Monitor", lim);
    }
    return true;
}

void MonitorService::DisconnectBoard()
{
    if (zHandle_) {
        ZMotionBridge::Instance().Close(zHandle_);
        zHandle_ = nullptr;
    }
}

void MonitorService::MarkBoardDisconnected(const std::string& reason)
{
    DisconnectBoard();
    consecutivePollFailures_ = 0;
    SetStatusMessage("disconnected: " + reason, 14);
    PlatformLog::AppWarn("Monitor", ("link lost, will auto-reconnect: " + reason).c_str());
}

void MonitorService::LoadAutoReconnectSettings()
{
    char buf[64]{};
    autoReconnectEnabled_ = true;
    if (PCFG_GetString("monitor.autoReconnect", buf, sizeof buf) == 0 && buf[0]) {
        std::string v = buf;
        for (char& c : v)
            c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        if (v == "0" || v == "false" || v == "no" || v == "off")
            autoReconnectEnabled_ = false;
    }
    autoReconnectIntervalMs_ = 5000;
    if (PCFG_GetString("monitor.autoReconnectIntervalMs", buf, sizeof buf) == 0 && buf[0])
        autoReconnectIntervalMs_ = std::max(500, atoi(buf));
    autoReconnectFailureThreshold_ = 3;
    if (PCFG_GetString("monitor.autoReconnectAfterFailures", buf, sizeof buf) == 0 && buf[0])
        autoReconnectFailureThreshold_ = std::max(1, atoi(buf));
}

void MonitorService::TryAutoReconnect()
{
    if (zHandle_)
        return;
    if (!autoReconnectEnabled_ || autoReconnectIntervalMs_ <= 0)
        return;
    const auto now = std::chrono::steady_clock::now();
    if (lastReconnectAttempt_.time_since_epoch().count() != 0) {
        if (now - lastReconnectAttempt_ < std::chrono::milliseconds(autoReconnectIntervalMs_))
            return;
    }
    lastReconnectAttempt_ = now;
    std::string err;
    if (ConnectBoard(err)) {
        consecutivePollFailures_ = 0;
        PlatformLog::AppInfo("Monitor", "auto reconnect succeeded");
        return;
    }
    SetStatusMessage("auto reconnect failed: " + err, 2);
    PlatformLog::AppWarn("Monitor", ("auto reconnect failed: " + err).c_str());
}

bool MonitorService::HandleRequest(const uint8_t* payload, uint32_t payloadBytes, uint32_t cmd,
    uint64_t leaseToken, PmonResponse& resp)
{
    auto& z = ZMotionBridge::Instance();
    memset(&resp, 0, sizeof resp);
    const auto op = static_cast<PmonCmd>(cmd);
    if (exclusive_.HandleCommand(op, payload, payloadBytes, resp)) {
        if (auto* b = SharedSnapshot::Instance().block()) {
            exclusive_.SyncToSnapshot(b->hdr);
            b->hdr.sequence++;
        }
        SetStatusMessage(resp.message, resp.rc);
        return true;
    }
    if (MonitorExclusive::IsMotionGated(op) && !exclusive_.AllowMotion(leaseToken, resp)) {
        SetStatusMessage(resp.message, resp.rc);
        return true;
    }
    if (op == PmonCmd::Ping) {
        strncpy_s(resp.message, zHandle_ ? "ok" : "not connected", _TRUNCATE);
        return true;
    }
    if (op == PmonCmd::Reconnect) {
        std::string err;
        if (!ConnectBoard(err)) {
            resp.rc = 2;
            strncpy_s(resp.message, err.c_str(), _TRUNCATE);
            return true;
        }
        resp.rc = 0;
        strncpy_s(resp.message, "reconnected", _TRUNCATE);
        return true;
    }
    if (!zHandle_) {
        resp.rc = 1;
        strncpy_s(resp.message, "board not connected", _TRUNCATE);
        return true;
    }
    if (op == PmonCmd::Stop) {
        PmonStopPayload pl{};
        if (payloadBytes >= sizeof(int32_t))
            memcpy(&pl, payload, std::min(payloadBytes, static_cast<uint32_t>(sizeof pl)));
        const int stopAxis = payloadBytes >= offsetof(PmonStopPayload, axis) + sizeof(int32_t)
            ? pl.axis
            : -1;
        std::string err;
        bool ok = false;
        if (pl.releaseOnly != 0) {
            ok = true;
            strncpy_s(resp.message, "dispatch wait released", _TRUNCATE);
        } else if (stopAxis >= 0 && stopAxis < axisCount_)
            ok = z.CancelAxis(zHandle_, stopAxis, err);
        else
            ok = z.CancelAll(zHandle_, axisCount_, err);
        MonitorDispatch_ClearCancel();
        if (!ok) {
            resp.rc = 3;
            strncpy_s(resp.message, err.c_str(), _TRUNCATE);
        } else if (pl.releaseOnly == 0) {
            strncpy_s(resp.message, pl.emergency ? "emergency stop" : "stop", _TRUNCATE);
        }
        SetStatusMessage(resp.message, resp.rc);
        PlatformLog::Audit("Monitor", pl.emergency ? "EStop" : "Stop",
            stopAxis >= 0 ? ("axis " + std::to_string(stopAxis)).c_str() : "all", resp.rc == 0 ? "ok" : "fail");
        return true;
    }
    if (op == PmonCmd::MoveAbs) {
        if (payloadBytes < sizeof(PmonMoveAbsPayload)) {
            resp.rc = 10;
            strncpy_s(resp.message, "bad move payload", _TRUNCATE);
            return true;
        }
        PmonMoveAbsPayload pl{};
        memcpy(&pl, payload, sizeof pl);
        const int n = std::min(pl.axisCount, axisCount_);
        if (n <= 0) {
            resp.rc = 11;
            strncpy_s(resp.message, "invalid axisCount", _TRUNCATE);
            return true;
        }
        std::string err;
        const float spd = pl.speed > 0.f ? pl.speed : connectSpeed_;
        for (int a = 0; a < n; ++a) {
            if (!z.ApplyAxisParams(zHandle_, a, spd, -1.f, -1.f, -1.f, err)) {
                resp.rc = 12;
                strncpy_s(resp.message, err.c_str(), _TRUNCATE);
                SetStatusMessage(resp.message, resp.rc);
                return true;
            }
        }
        if (!z.MoveAbsMulti(zHandle_, n, pl.positions, err)) {
            resp.rc = 12;
            strncpy_s(resp.message, err.c_str(), _TRUNCATE);
        } else {
            std::ostringstream os;
            os << "MoveAbs axes=" << n << " speed=" << spd;
            strncpy_s(resp.message, os.str().c_str(), _TRUNCATE);
        }
        SetStatusMessage(resp.message, resp.rc);
        PlatformLog::Audit("Monitor", "MoveAbs", std::to_string(n).c_str(), resp.rc == 0 ? "ok" : "fail");
        return true;
    }
    if (op == PmonCmd::Jog) {
        if (payloadBytes < sizeof(PmonJogPayload)) {
            resp.rc = 10;
            strncpy_s(resp.message, "bad Jog payload", _TRUNCATE);
            return true;
        }
        PmonJogPayload pl{};
        memcpy(&pl, payload, sizeof pl);
        std::string err;
        if (pl.axis < 0 || pl.axis >= axisCount_) {
            resp.rc = 11;
            strncpy_s(resp.message, "invalid axis", _TRUNCATE);
        } else if (!z.JogVmove(zHandle_, pl.axis, pl.direction, pl.speed, err)) {
            resp.rc = 12;
            strncpy_s(resp.message, err.c_str(), _TRUNCATE);
        } else {
            std::ostringstream os;
            os << "Jog axis=" << pl.axis << " dir=" << pl.direction << " spd=" << pl.speed;
            strncpy_s(resp.message, os.str().c_str(), _TRUNCATE);
            resp.rc = 0;
        }
        SetStatusMessage(resp.message, resp.rc);
        PlatformLog::Audit("Monitor", "Jog", std::to_string(pl.axis).c_str(), resp.rc == 0 ? "ok" : "fail");
        return true;
    }
    if (op == PmonCmd::Datum) {
        if (payloadBytes < sizeof(PmonDatumPayload)) {
            resp.rc = 10;
            strncpy_s(resp.message, "bad Datum payload", _TRUNCATE);
            return true;
        }
        PmonDatumPayload pl{};
        memcpy(&pl, payload, sizeof pl);
        std::string err;
        if (pl.axis < 0 || pl.axis >= axisCount_) {
            resp.rc = 11;
            strncpy_s(resp.message, "invalid axis", _TRUNCATE);
        } else if (pl.mode == 0) {
            std::string derr;
            if (!z.DatumHome(zHandle_, pl.axis, pl.mode, derr)) {
                resp.rc = 12;
                strncpy_s(resp.message, derr.c_str(), _TRUNCATE);
            } else {
                resp.rc = 0;
                strncpy_s(resp.message,
                    "Datum mode=0: clear axis error only (no homing motion); use mode 3/4 + DatumIn + CREEP",
                    _TRUNCATE);
            }
        } else if (!z.DatumHome(zHandle_, pl.axis, pl.mode, err)) {
            resp.rc = 12;
            strncpy_s(resp.message, err.c_str(), _TRUNCATE);
        } else {
            std::ostringstream os;
            os << "Datum axis=" << pl.axis << " mode=" << pl.mode;
            strncpy_s(resp.message, os.str().c_str(), _TRUNCATE);
            resp.rc = 0;
        }
        SetStatusMessage(resp.message, resp.rc);
        if (resp.rc == 0)
            PlatformLog::AppInfo("Monitor", resp.message);
        else
            PlatformLog::AppWarn("Monitor", resp.message);
        PlatformLog::Audit("Monitor", "Datum", std::to_string(pl.axis).c_str(), resp.rc == 0 ? "ok" : "fail");
        return true;
    }
    if (op == PmonCmd::MoveRel) {
        if (payloadBytes < sizeof(PmonMoveRelPayload)) {
            resp.rc = 10;
            strncpy_s(resp.message, "bad MoveRel payload", _TRUNCATE);
            return true;
        }
        PmonMoveRelPayload pl{};
        memcpy(&pl, payload, sizeof pl);
        std::string err;
        if (pl.axis < 0 || pl.axis >= axisCount_) {
            resp.rc = 11;
            strncpy_s(resp.message, "invalid axis", _TRUNCATE);
        } else if (!z.MoveRel(zHandle_, pl.axis, pl.delta, pl.speed, err)) {
            resp.rc = 12;
            strncpy_s(resp.message, err.c_str(), _TRUNCATE);
        } else {
            std::ostringstream os;
            os << "MoveRel axis=" << pl.axis << " delta=" << pl.delta;
            strncpy_s(resp.message, os.str().c_str(), _TRUNCATE);
            resp.rc = 0;
        }
        SetStatusMessage(resp.message, resp.rc);
        PlatformLog::Audit("Monitor", "MoveRel", std::to_string(pl.axis).c_str(), resp.rc == 0 ? "ok" : "fail");
        return true;
    }
    if (op == PmonCmd::SetAxisParams) {
        if (payloadBytes < sizeof(PmonSetAxisParamsPayload)) {
            resp.rc = 10;
            strncpy_s(resp.message, "bad SetAxisParams payload", _TRUNCATE);
            return true;
        }
        PmonSetAxisParamsPayload pl{};
        memcpy(&pl, payload, sizeof pl);
        std::string err;
        if (pl.axis < 0 || pl.axis >= axisCount_) {
            resp.rc = 11;
            strncpy_s(resp.message, "invalid axis", _TRUNCATE);
        } else if (!z.ApplyAxisParams(zHandle_, pl.axis, pl.speed, pl.accel, pl.decel, pl.units, err)) {
            resp.rc = 12;
            strncpy_s(resp.message, err.c_str(), _TRUNCATE);
        } else {
            resp.rc = 0;
            strncpy_s(resp.message, "SetAxisParams ok", _TRUNCATE);
        }
        SetStatusMessage(resp.message, resp.rc);
        return true;
    }
    if (op == PmonCmd::SetTable) {
        if (payloadBytes < sizeof(PmonSetTablePayload)) {
            resp.rc = 10;
            strncpy_s(resp.message, "bad SetTable payload", _TRUNCATE);
            return true;
        }
        PmonSetTablePayload pl{};
        memcpy(&pl, payload, sizeof pl);
        std::string err;
        if (!z.WriteTable(zHandle_, pl.index, pl.value, err)) {
            resp.rc = 12;
            strncpy_s(resp.message, err.c_str(), _TRUNCATE);
        } else {
            resp.rc = 0;
            strncpy_s(resp.message, "SetTable ok", _TRUNCATE);
        }
        SetStatusMessage(resp.message, resp.rc);
        return true;
    }
    if (op == PmonCmd::SetVr) {
        if (payloadBytes < sizeof(PmonSetVrPayload)) {
            resp.rc = 10;
            strncpy_s(resp.message, "bad SetVr payload", _TRUNCATE);
            return true;
        }
        PmonSetVrPayload pl{};
        memcpy(&pl, payload, sizeof pl);
        std::string err;
        if (!z.WriteVr(zHandle_, pl.index, pl.value, err)) {
            resp.rc = 12;
            strncpy_s(resp.message, err.c_str(), _TRUNCATE);
        } else {
            resp.rc = 0;
            strncpy_s(resp.message, "SetVr ok", _TRUNCATE);
        }
        SetStatusMessage(resp.message, resp.rc);
        return true;
    }
    if (op == PmonCmd::ReadLimits) {
        if (payloadBytes < sizeof(PmonReadLimitsPayload)) {
            resp.rc = 10;
            strncpy_s(resp.message, "bad ReadLimits payload", _TRUNCATE);
            return true;
        }
        PmonReadLimitsPayload pl{};
        memcpy(&pl, payload, sizeof pl);
        if (pl.axis < 0 || pl.axis >= axisCount_) {
            resp.rc = 11;
            strncpy_s(resp.message, "invalid axis", _TRUNCATE);
            return true;
        }
        ZAxisLimits lim{};
        std::string err;
        if (!z.ReadLimits(zHandle_, pl.axis, lim, err)) {
            resp.rc = 12;
            strncpy_s(resp.message, err.c_str(), _TRUNCATE);
        } else {
            std::ostringstream os;
            os << "{\"fwdIn\":" << lim.fwdIn << ",\"revIn\":" << lim.revIn << ",\"datumIn\":" << lim.datumIn
               << ",\"fsLimit\":" << lim.fsLimit << ",\"rsLimit\":" << lim.rsLimit << "}";
            const std::string js = os.str();
            resp.rc = 0;
            strncpy_s(resp.message, js.c_str(), _TRUNCATE);
        }
        SetStatusMessage(resp.message, resp.rc);
        return true;
    }
    if (op == PmonCmd::SetLimits) {
        if (payloadBytes < sizeof(PmonSetLimitsPayload)) {
            resp.rc = 10;
            strncpy_s(resp.message, "bad SetLimits payload", _TRUNCATE);
            return true;
        }
        PmonSetLimitsPayload pl{};
        memcpy(&pl, payload, sizeof pl);
        if (pl.axis < 0 || pl.axis >= axisCount_) {
            resp.rc = 11;
            strncpy_s(resp.message, "invalid axis", _TRUNCATE);
            return true;
        }
        constexpr int32_t kOmitI = 0x7FFFFFFF;
        constexpr float kOmitF = -1.0e30f;
        auto omitF = [kOmitF](float v) { return v <= kOmitF * 0.5f; };
        std::optional<int> fwd, rev, dat;
        std::optional<float> fs, rs;
        if (pl.fwdIn != kOmitI)
            fwd = pl.fwdIn;
        if (pl.revIn != kOmitI)
            rev = pl.revIn;
        if (pl.datumIn != kOmitI)
            dat = pl.datumIn;
        if (!omitF(pl.fsLimit))
            fs = pl.fsLimit;
        if (!omitF(pl.rsLimit))
            rs = pl.rsLimit;
        if (!fwd && !rev && !dat && !fs && !rs) {
            resp.rc = 10;
            strncpy_s(resp.message, "no limit fields to set", _TRUNCATE);
            return true;
        }
        std::string err;
        if (!z.WriteLimits(zHandle_, pl.axis, fwd, rev, dat, fs, rs, err)) {
            resp.rc = 12;
            strncpy_s(resp.message, err.c_str(), _TRUNCATE);
        } else {
            resp.rc = 0;
            strncpy_s(resp.message, "SetLimits ok", _TRUNCATE);
        }
        SetStatusMessage(resp.message, resp.rc);
        PlatformLog::Audit("Monitor", "SetLimits", std::to_string(pl.axis).c_str(), resp.rc == 0 ? "ok" : "fail");
        return true;
    }
    if (op == PmonCmd::SetOp) {
        if (payloadBytes < sizeof(PmonSetOpPayload)) {
            resp.rc = 10;
            strncpy_s(resp.message, "bad SetOp payload", _TRUNCATE);
            return true;
        }
        PmonSetOpPayload pl{};
        memcpy(&pl, payload, sizeof pl);
        std::string err;
        if (!z.SetOut(zHandle_, pl.bit, pl.value ? 1 : 0, err)) {
            resp.rc = 13;
            strncpy_s(resp.message, err.c_str(), _TRUNCATE);
        } else {
            strncpy_s(resp.message, "SetOp ok", _TRUNCATE);
        }
        SetStatusMessage(resp.message, resp.rc);
        return true;
    }
    if (op == PmonCmd::ReloadConfig) {
        if (payloadBytes >= sizeof(PmonReloadConfigPayload)) {
            PmonReloadConfigPayload pl{};
            memcpy(&pl, payload, sizeof pl);
            if (pl.configPathUtf8[0])
                PCFG_ApplyConfigPath(pl.configPathUtf8);
            else
                PCFG_ApplyConfigPath(configPathUtf8_.empty() ? nullptr : configPathUtf8_.c_str());
        } else {
            PCFG_ApplyConfigPath(configPathUtf8_.empty() ? nullptr : configPathUtf8_.c_str());
        }
        char pathBuf[512]{};
        if (PCFG_GetConfigPath(pathBuf, sizeof pathBuf) == 0 && pathBuf[0])
            configPathUtf8_ = pathBuf;
        std::string err;
        if (!ReloadFromConfigFile(err)) {
            resp.rc = 1;
            strncpy_s(resp.message, err.empty() ? "reload failed" : err.c_str(), _TRUNCATE);
            SetStatusMessage(resp.message, resp.rc);
        } else {
            resp.rc = 0;
            strncpy_s(resp.message, "config reloaded", _TRUNCATE);
        }
        return true;
    }
    if (op == PmonCmd::SetSampleCatalogEnabled) {
        if (payloadBytes < sizeof(PmonSetSampleCatalogEnabledPayload)) {
            resp.rc = 10;
            strncpy_s(resp.message, "bad SetSampleCatalogEnabled payload", _TRUNCATE);
            return true;
        }
        PmonSetSampleCatalogEnabledPayload pl{};
        memcpy(&pl, payload, sizeof pl);
        const int idx = pl.catalogIndex;
        if (idx < 0 || idx >= static_cast<int>(sampleCatalog_.size())) {
            resp.rc = 11;
            strncpy_s(resp.message, "catalog index out of range", _TRUNCATE);
            return true;
        }
        sampleCatalog_[static_cast<size_t>(idx)].enabled = pl.enabled != 0;
        std::string err;
        if (!RebuildActiveSamples(err)) {
            sampleCatalog_[static_cast<size_t>(idx)].enabled = !sampleCatalog_[static_cast<size_t>(idx)].enabled;
            resp.rc = 12;
            strncpy_s(resp.message, err.c_str(), _TRUNCATE);
            return true;
        }
        std::string saveErr;
        if (!SaveSampleEnabledOverlay(saveErr)) {
            sampleCatalog_[static_cast<size_t>(idx)].enabled = !sampleCatalog_[static_cast<size_t>(idx)].enabled;
            if (!RebuildActiveSamples(err)) { }
            resp.rc = 13;
            strncpy_s(resp.message, saveErr.c_str(), _TRUNCATE);
            return true;
        }
        resp.rc = 0;
        strncpy_s(resp.message, pl.enabled ? "sample enabled" : "sample disabled", _TRUNCATE);
        return true;
    }
    if (op == PmonCmd::PollSample) {
        if (payloadBytes < offsetof(PmonPollSamplePayload, name)) {
            resp.rc = 10;
            strncpy_s(resp.message, "bad PollSample payload", _TRUNCATE);
            return true;
        }
        PmonPollSamplePayload pl{};
        memcpy(&pl, payload, std::min(payloadBytes, static_cast<uint32_t>(sizeof pl)));
        std::string err;
        const char* namePtr =
            (pl.catalogIndex == kPmonSparseCatalogNone && pl.name[0]) ? pl.name : nullptr;
        const int catIdx = namePtr ? -1 : static_cast<int>(pl.catalogIndex);
        if (!PollActiveSample(catIdx, namePtr, err)) {
            resp.rc = zHandle_ ? 14 : 1;
            strncpy_s(resp.message, err.c_str(), _TRUNCATE);
        } else {
            resp.rc = 0;
            strncpy_s(resp.message, "sample polled", _TRUNCATE);
        }
        return true;
    }
    if (op == PmonCmd::PollAllManual) {
        std::string err;
        if (!PollAllManualSamples(err)) {
            resp.rc = zHandle_ ? 14 : 1;
            strncpy_s(resp.message, err.c_str(), _TRUNCATE);
        } else {
            resp.rc = 0;
            strncpy_s(resp.message, "all manual samples polled", _TRUNCATE);
        }
        return true;
    }
    if (op == PmonCmd::AckEvent) {
        PmonAckEventPayload pl{};
        if (payloadBytes >= sizeof pl)
            memcpy(&pl, payload, sizeof pl);
        const int idx = pl.eventIndex;
        auto* b = SharedSnapshot::Instance().block();
        if (!b || idx < 0 || idx >= static_cast<int>(kPmonMaxEvents) ||
            idx >= static_cast<int>(events_.size())) {
            resp.rc = 10;
            strncpy_s(resp.message, "bad event index", _TRUNCATE);
        } else if (pl.clearLatch) {
            b->events[idx].latched = 0;
            strncpy_s(resp.message, "event ack", _TRUNCATE);
            const std::string tgt = std::string(events_[idx].name) + "#" + std::to_string(idx);
            PlatformLog::Audit("Monitor", "AckEventLatch", tgt.c_str(), "ok");
        } else {
            strncpy_s(resp.message, "event ack (no latch clear)", _TRUNCATE);
        }
        return true;
    }
    if (op == PmonCmd::DispatchPath) {
        PmonDispatchPathExecutePayload pl{};
        if (payloadBytes >= sizeof(uint32_t))
            memcpy(&pl, payload, std::min(payloadBytes, static_cast<uint32_t>(sizeof pl)));
        if (pl.mappingBytes < sizeof(PmonDispatchMappingHeader)) {
            resp.rc = 10;
            strncpy_s(resp.message, "bad DispatchPath payload", _TRUNCATE);
            return true;
        }
        HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, kPmonDispatchMappingName);
        if (!map) {
            resp.rc = 20;
            strncpy_s(resp.message, "dispatch mapping missing (client not prepared)", _TRUNCATE);
            return true;
        }
        void* view = MapViewOfFile(map, FILE_MAP_READ, 0, 0, pl.mappingBytes);
        if (!view) {
            CloseHandle(map);
            resp.rc = 21;
            strncpy_s(resp.message, "dispatch MapViewOfFile failed", _TRUNCATE);
            return true;
        }
        const auto* hdr = static_cast<const PmonDispatchMappingHeader*>(view);
        const size_t needPts =
            sizeof(PmonDispatchMappingHeader) + static_cast<size_t>(hdr->pointCount) *
                                                    static_cast<size_t>(hdr->axisCount) * sizeof(double);
        if (hdr->magic != kPmonMagic || pl.mappingBytes < needPts) {
            UnmapViewOfFile(view);
            CloseHandle(map);
            resp.rc = 11;
            strncpy_s(resp.message, "dispatch mapping header/size invalid", _TRUNCATE);
            return true;
        }
        const double* pts = reinterpret_cast<const double*>(
            static_cast<const uint8_t*>(view) + sizeof(PmonDispatchMappingHeader));
        const uint32_t pointCount = hdr->pointCount;
        const MonitorDispatchResult dr = MonitorExecuteDispatchMapping(zHandle_, axisCount_, connectSpeed_,
            axisAccel_, axisDecel_, pathBufferSlots_, *hdr, pts);
        UnmapViewOfFile(view);
        CloseHandle(map);
        resp.rc = dr.rc;
        strncpy_s(resp.message, dr.message.c_str(), _TRUNCATE);
        SetStatusMessage(resp.message, resp.rc);
        PlatformLog::Audit("Monitor", "DispatchPath", std::to_string(pointCount).c_str(),
            resp.rc == 0 ? "ok" : "fail");
        return true;
    }
    resp.rc = 99;
    strncpy_s(resp.message, "unknown cmd", _TRUNCATE);
    return true;
}

void MonitorService::PollThread()
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    while (!stop_.load()) {
        PollOnce();
        std::this_thread::sleep_for(std::chrono::milliseconds(pollMs_));
    }
}

void MonitorService::PipeThread()
{
    while (!stop_.load()) {
        HANDLE pipe = CreateNamedPipeW(kPmonPipeName, PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, PIPE_UNLIMITED_INSTANCES, 8192, 8192, 0,
            nullptr);
        if (pipe == INVALID_HANDLE_VALUE) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            continue;
        }
        const BOOL ok = ConnectNamedPipe(pipe, nullptr) ? TRUE
                                                        : (GetLastError() == ERROR_PIPE_CONNECTED);
        if (!ok) {
            CloseHandle(pipe);
            continue;
        }
        std::thread(&MonitorService::ServePipeClient, this, pipe).detach();
    }
}

void MonitorService::ServePipeClient(void* pipeHandle)
{
    const HANDLE pipe = static_cast<HANDLE>(pipeHandle);
    PmonRequestHeader hdr{};
    if (ReadPipeExact(pipe, &hdr, sizeof hdr) && hdr.magic == kPmonMagic && hdr.payloadBytes < 65536) {
        std::vector<uint8_t> payload(hdr.payloadBytes);
        if (hdr.payloadBytes > 0)
            ReadPipeExact(pipe, payload.data(), hdr.payloadBytes);
        PmonResponse resp{};
        const auto op = static_cast<PmonCmd>(hdr.cmd);
        if (op == PmonCmd::Stop) {
            int mode = 2;
            if (payload.size() >= sizeof(PmonStopPayload)) {
                PmonStopPayload pl{};
                memcpy(&pl, payload.data(), sizeof pl);
                if (pl.releaseOnly != 0)
                    mode = 1;
            }
            // 先置位。下发线程正占着 motionMu_ 时不要排队等锁，否则停止命令和 Cancel 会叠在同一次运动上。
            MonitorDispatch_RequestCancel(mode);
            std::unique_lock<std::mutex> motion(motionMu_, std::try_to_lock);
            if (!motion.owns_lock()) {
                resp.rc = 0;
                strncpy_s(resp.message, mode >= 2 ? "stop requested" : "dispatch wait released", _TRUNCATE);
                WritePipeExact(pipe, &resp, sizeof resp);
                FlushFileBuffers(pipe);
                DisconnectNamedPipe(pipe);
                CloseHandle(pipe);
                return;
            }
            HandleRequest(payload.empty() ? nullptr : payload.data(), hdr.payloadBytes, hdr.cmd, hdr.leaseToken,
                resp);
            WritePipeExact(pipe, &resp, sizeof resp);
            FlushFileBuffers(pipe);
            DisconnectNamedPipe(pipe);
            CloseHandle(pipe);
            return;
        }
        if (MonitorExclusive::IsMotionGated(op)) {
            std::lock_guard<std::mutex> motion(motionMu_);
            HandleRequest(payload.empty() ? nullptr : payload.data(), hdr.payloadBytes, hdr.cmd, hdr.leaseToken,
                resp);
        } else {
            HandleRequest(payload.empty() ? nullptr : payload.data(), hdr.payloadBytes, hdr.cmd, hdr.leaseToken,
                resp);
        }
        WritePipeExact(pipe, &resp, sizeof resp);
    }
    FlushFileBuffers(pipe);
    DisconnectNamedPipe(pipe);
    CloseHandle(pipe);
}

void MonitorService::RequestStop()
{
    stop_.store(true);
}

int MonitorService::Run(const std::wstring& configPath)
{
    HANDLE singleInstance = CreateMutexW(nullptr, TRUE, L"Local\\PlatformFoundation.PlatformMonitor.SingleInstance");
    if (singleInstance && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(singleInstance);
        return 0;
    }
    std::string err;
    const std::string cfgUtf8 = Utf8FromWide(configPath);
    PCFG_ApplyConfigPath(cfgUtf8.empty() ? nullptr : cfgUtf8.c_str());
    char pathBuf[512]{};
    if (PCFG_GetConfigPath(pathBuf, sizeof pathBuf) == 0 && pathBuf[0])
        configPathUtf8_ = pathBuf;
    else
        configPathUtf8_ = cfgUtf8;
    if (!LoadSettings(err)) {
        fprintf(stderr, "config: %s\n", err.c_str());
        return 1;
    }
    PlatformLog::Init("PlatformMonitor");
    PlatformLog::AppInfo("Monitor", "服务启动");
    if (!SharedSnapshot::Instance().Create()) {
        fprintf(stderr, "CreateFileMapping failed\n");
        return 2;
    }
    if (!ConnectBoard(err)) {
        fprintf(stderr, "connect: %s (will auto-reconnect per monitor.autoReconnect*)\n", err.c_str());
        PlatformLog::AppWarn("Monitor", err.c_str());
        SetStatusMessage(err, 2);
        lastReconnectAttempt_ = std::chrono::steady_clock::now();
    } else {
        PlatformLog::AppInfo("Monitor", "控制器已连接");
    }
    stop_.store(false);
    pollThread_ = std::thread(&MonitorService::PollThread, this);
    pipeThread_ = std::thread(&MonitorService::PipeThread, this);
    printf("PlatformMonitor running. Pipe=%ls Snapshot=%ls (Ctrl+C to exit)\n", kPmonPipeName,
        kPmonSnapshotMappingName);
    printf("Config link=%s axisCount=%d endpoint=%s pollMs=%d hot=%zu active=%zu catalog=%zu events=%zu\n",
        linkKind_.c_str(), axisCount_, endpoint_.c_str(), pollMs_, samples_.size(), allActive_.size(),
        sampleCatalog_.size(), events_.size());
    g_activeService = this;
    SetConsoleCtrlHandler(
        [](DWORD sig) -> BOOL {
            if (sig == CTRL_C_EVENT || sig == CTRL_BREAK_EVENT || sig == CTRL_CLOSE_EVENT) {
                if (g_activeService)
                    g_activeService->RequestStop();
                return TRUE;
            }
            return FALSE;
        },
        TRUE);
    while (!stop_.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    stop_.store(true);
    if (pollThread_.joinable())
        pollThread_.join();
    // Unblock pipe by opening a dummy client - optional; pipe thread may block on ConnectNamedPipe
    HANDLE wake = CreateFileW(kPmonPipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0,
        nullptr);
    if (wake != INVALID_HANDLE_VALUE)
        CloseHandle(wake);
    if (pipeThread_.joinable())
        pipeThread_.join();
    DisconnectBoard();
    SharedSnapshot::Instance().Close();
    PlatformLog::AppInfo("Monitor", "服务退出");
    PlatformLog::Shutdown();
    g_activeService = nullptr;
    if (singleInstance) {
        CloseHandle(singleInstance);
        singleInstance = nullptr;
    }
    return 0;
}