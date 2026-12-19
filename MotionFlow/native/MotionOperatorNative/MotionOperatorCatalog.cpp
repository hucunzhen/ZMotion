#include "MotionOperators.h"

#include "MotionOperatorCatalog.inc"
#include "PlatformLog.h"

#include <cstring>
#include <mutex>
#include <set>
#include <string>

namespace {

std::set<std::string> ImplementedOperatorTypes()
{
    return {
        "Motion.Simulator.Start",
        "Motion.Simulator.Stop",
        "Motion.Connect",
        "Motion.Disconnect",
        "Motion.DispatchPath",
        "Motion.DispatchPathSync",
        "Motion.DispatchPathBuffer",
        "Motion.ReadAxes",
        "Motion.MoveAbs",
        "Motion.MoveRel",
        "Motion.Jog",
        "Motion.Stop",
        "Motion.Home",
        "Motion.WaitDone",
        "Motion.SetSpeed",
        "Motion.SetAxisParams",
        "Motion.EnableAxis",
        "Motion.ReadDigitalIn",
        "Motion.WriteDigitalOut",
        "Motion.WaitEvent",
        "Motion.WaitDigitalIn",
        "Motion.PulseOut",
        "Motion.ReadAlarm",
        "Motion.ClearAlarm",
        "Motion.ReadLimits",
        "Motion.SetLimits",
        "Motion.CompareOut",
        "Motion.CamTable",
        "Motion.Handwheel",
        "Flow.Delay",
        "Flow.Log",
        "Flow.SetVariable",
        "Flow.Assert",
        "Flow.Branch",
        "Data.LoadPoints",
        "Data.TransformPoints",
        "Data.MergeAxes",
        "Traj.Line",
        "Traj.PolylineDensify",
        "Traj.Rectangle",
        "Traj.Circle",
        "Traj.Arc3Point",
        "Traj.Spline",
        "Traj.BlendCorner",
        "Traj.Resample",
        "Traj.Rotate",
        "Traj.Scale",
        "Traj.Reverse",
        "Traj.Concatenate",
        "Traj.Spiral",
        "Traj.Helix",
        "Traj.OutwardNormalAxis",
        "Traj.HelixFourthAxis",
        "Traj.TcpSpeed4Axis",
        "Traj.Zigzag",
        "Traj.Ellipse",
        "Traj.SineWave",
        "Traj.FigureEight",
        "Traj.Rose",
        "Traj.PathMetrics",
        "Traj.FromCsv",
    };
}

void CollectCatalogTypes(const char* json, std::set<std::string>& out)
{
    if (!json)
        return;
    static constexpr char kKey[] = "\"type\":\"";
    const char* p = json;
    while ((p = std::strstr(p, kKey)) != nullptr) {
        p += sizeof(kKey) - 1;
        const char* end = std::strchr(p, '"');
        if (!end)
            break;
        out.emplace(p, static_cast<size_t>(end - p));
        p = end + 1;
    }
}

void ValidateCatalogCoverageOnce()
{
    static std::once_flag once;
    std::call_once(once, [] {
        std::set<std::string> catalog;
        CollectCatalogTypes(kMotionOperatorCatalogJson, catalog);
        const auto impl = ImplementedOperatorTypes();
        for (const auto& t : catalog) {
            if (!impl.count(t)) {
                PlatformLog::AppWarn("Catalog",
                    ("catalog type has no C++ Execute branch: " + t).c_str());
            }
        }
        for (const auto& t : impl) {
            if (t == "Traj.HelixFourthAxis")
                continue; // alias of Traj.OutwardNormalAxis
            if (!catalog.count(t)) {
                PlatformLog::AppWarn("Catalog",
                    ("C++ Execute type missing from catalog JSON: " + t).c_str());
            }
        }
    });
}

} // namespace

const char* GetMotionOperatorCatalogJson()
{
    ValidateCatalogCoverageOnce();
    return kMotionOperatorCatalogJson;
}
