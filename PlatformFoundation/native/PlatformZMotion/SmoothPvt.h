#pragma once
#include "PvtTrajectoryPlan.h"
#include "SCurveProfile.h"
#include "PvtSegmentValidator.h"
#include "TcpOffsetKinematics.h"
#include <limits>

namespace smooth_pvt {
using Row = std::vector<double>;
struct Knot {
    Row p, tangent;
    double s = 0;
    bool stop = false;
};
inline double norm(const Row& p,int axes)
{
    double d=0;
    for(int a=0;a<axes;++a) d=std::hypot(d,p[a]);
    return d;
}
inline Row slope(const Knot& a,const Knot& b)
{
    Row d(a.p.size());
    for(size_t k=0;k<d.size();++k) d[k]=(b.p[k]-a.p[k])/(b.s-a.s);
    return d;
}

// Hermite geometry shares one derivative per knot. The time law is independent
// of the number of waypoints, including very dense input.
inline void interpolate(const Knot& a,const Knot& b,double s,double speed,Row& pos,Row& vel)
{
    const double h=b.s-a.s, u=std::clamp((s-a.s)/h,0.,1.);
    for(size_t k=0;k<pos.size();++k) {
        const double d=(b.p[k]-a.p[k])/h;
        const double m0=a.stop ? d : a.tangent[k], m1=b.stop ? d : b.tangent[k];
        const double c=3*d-2*m0-m1, e=m0+m1-2*d;
        pos[k]=a.p[k]+h*u*(m0+u*(c+u*e));
        vel[k]=speed*(m0+u*(2*c+3*u*e));
    }
}

struct Span {
    double begin, end, cap;
    bool stop;
};

inline double reachable(double v,double cap,double length,double a,double j)
{
    if(cap<=v || transition(v,cap,a,j)<=length) return cap;
    double lo=v,hi=cap;
    for(int i=0;i<55;++i) {
        const double m=(lo+hi)*0.5;
        if(transition(v,m,a,j)<=length) lo=m;
        else hi=m;
    }
    return lo;
}

inline bool build(const Row& start,const std::vector<Row>& points,const PvtPlanOptions& opt,
    std::vector<PvtAbsSegment>& out,std::string& err,PvtPlanStats* stats)
{
    const bool tcp=opt.tcp.useTcpPathLength;
    const int n=opt.axisCount, dims=tcp ? 3 : (opt.speedAxisCount>0 ? std::min(n,opt.speedAxisCount) : n);
    TcpOffsetKinematics4 kin;
    kin.offsetX=opt.tcp.offsetX; kin.offsetY=opt.tcp.offsetY; kin.offsetZ=opt.tcp.offsetZ;
    kin.rotAxis=opt.tcp.rotAxis; kin.rotAbout=opt.tcp.rotAbout;
    const auto& lim=opt.limits;
    const double tick=opt.tickMs/1000.;
    auto fail=[&](const char* reason){err=reason;out.clear();return false;};
    if (!(opt.cmdSpeed>0 && tick>0 && lim.accel>0 && lim.decel>0 && lim.jerk>0) ||
        !std::isfinite(opt.cmdSpeed+tick+lim.accel+lim.decel+lim.jerk))
        return fail("Invalid S-curve limits");
    if(!(lim.normalAccel>0 && std::isfinite(lim.normalAccel))) return fail("Invalid normal acceleration");
    for(const auto* values:{&lim.axisSpeed,&lim.axisAccel,&lim.axisDecel}) {
        if(!values->empty() && values->size()!=static_cast<size_t>(n)) return fail("Axis limit count mismatch");
        for(double x:*values) if(!(x>0 && std::isfinite(x))) return fail("Invalid axis limit");
    }
    if(tcp && (kin.rotAxis<3 || kin.rotAxis>=n ||
        (kin.rotAbout!='X' && kin.rotAbout!='Y' && kin.rotAbout!='Z') ||
        !std::isfinite(kin.offsetX+kin.offsetY+kin.offsetZ))) return fail("Invalid TCP rotation or offset");
    std::vector<Knot> path;
    auto push=[&](Row p){
        if(p.size()<static_cast<size_t>(n)) return false;
        p.resize(n);
        for(double v:p) if(!std::isfinite(v) || std::abs(v)>1e10) return false;
        if(tcp) {
            double x,y,z;
            kin.ForwardTcp(p,x,y,z);
            p[0]=x; p[1]=y; p[2]=z;
        }
        double s=0;
        if(!path.empty()){
            const auto& prev=path.back();
            Row delta(n);
            for(int k=0;k<n;++k) delta[k]=p[k]-prev.p[k];
            const double d=norm(delta,dims);
            if(d<1e-5) return norm(delta,n)<1e-5;
            s=prev.s+d;
        }
        path.push_back({std::move(p),Row(n),s});
        return true;
    };
    if(!push(start)) return fail("Invalid PVT start");
    for(const auto& p:points) if(!push(p)) return fail("Invalid waypoint or zero feed distance with auxiliary motion");
    if(path.size()<2) return fail("No moving PVT segment");
    path.front().tangent=slope(path[0],path[1]);
    path.back().tangent=slope(path[path.size()-2],path.back());
    std::vector<double> caps(path.size(),opt.cmdSpeed);
    for(size_t i=1;i+1<path.size();++i) {
        auto l=slope(path[i-1],path[i]),r=slope(path[i],path[i+1]);
        double h=path[i].s-path[i-1].s,k=path[i+1].s-path[i].s;
        Row change(n);
        for(int a=0;a<n;++a) {
            change[a]=r[a]-l[a];
            path[i].tangent[a]=(k*l[a]+h*r[a])/(h+k);
        }
        const double turn=norm(change,dims);
        // Hard corners have distinct one-sided tangents and are traversed at rest.
        if(turn>0.765366865) path[i].stop=true; // 45 degrees
        else if(turn>1e-9) {
            const double curvature=2*turn/(h+k);
            caps[i]=std::min(caps[i],std::sqrt(lim.normalAccel/curvature));
        }
    }
    std::vector<Span> spans;
    double acc=lim.accel,dec=lim.decel;
    for(size_t i=1;i<path.size();++i) {
        double cap=std::min(caps[i-1],caps[i]);
        const Row d=slope(path[i-1],path[i]);
        for(int a=0;a<n;++a) {
            const double rate=std::abs(d[a]);
            if(rate<1e-12) continue;
            if(!lim.axisSpeed.empty()) cap=std::min(cap,lim.axisSpeed[a]/rate);
            if(!lim.axisAccel.empty()) acc=std::min(acc,lim.axisAccel[a]/rate);
            if(!lim.axisDecel.empty()) dec=std::min(dec,lim.axisDecel[a]/rate);
        }
        // Coalesce constant-speed runs so dense waypoints don't restart ramps.
        if(!spans.empty() && !spans.back().stop && std::abs(spans.back().cap-cap)<1e-7*cap) {
            spans.back().end=path[i].s;
            spans.back().stop=path[i].stop;
            spans.back().cap=std::min(spans.back().cap,cap);
        } else spans.push_back({path[i-1].s,path[i].s,cap,path[i].stop});
    }
    std::vector<double> v(spans.size()+1,0);
    for(size_t i=0;i+1<spans.size();++i) {
        const auto& b=spans[i];
        if(!b.stop) v[i+1]=reachable(v[i],std::min(b.cap,spans[i+1].cap),b.end-b.begin,acc,lim.jerk);
    }
    for(size_t i=spans.size();i-->0;) {
        const auto& b=spans[i];
        v[i]=reachable(v[i+1],v[i],b.end-b.begin,dec,lim.jerk);
    }

    double stretch=1.;
    for(int attempt=0;attempt<8;++attempt) {
    out.clear();
    Row pos(n),vel(n);
    size_t edge=1;
    double planned=0;
    int total=0;
    const int stride=std::max(1,static_cast<int>(std::min(1000.,std::floor(0.010/tick))));
    for(size_t j=0;j<spans.size();++j) {
        const auto& b=spans[j];
        Profile profile(b.end-b.begin,v[j],v[j+1],b.cap,acc,dec,lim.jerk);
        planned+=profile.duration;
        if(!std::isfinite(planned) || planned*stretch/tick>20000000)
            return fail("PVT duration exceeds planning budget");
        // Each constrained span owns its rounding slack; never borrow a tick from the next ramp.
        const int ticks=std::max(1,static_cast<int>(std::ceil(profile.duration*stretch/tick-1e-9)));
        const double factor=profile.duration/(ticks*tick);
        const int count=std::min(ticks,std::max(4,(ticks+stride-1)/stride));
        if(out.size()+count>500000) return fail("Too many PVT samples");
        int previous=0;
        for(int i=1;i<=count;++i) {
            const int t=static_cast<int>(std::llround(static_cast<double>(ticks)*i/count));
            auto x=profile.at(t*tick*factor);
            double s=b.begin+x.s, speed=x.v*factor;
            if(i==count) {s=b.end;speed=v[j+1]/stretch;}
            while(edge+1<path.size() && path[edge].s<s) ++edge;
            interpolate(path[edge-1],path[edge],s,speed,pos,vel);
            if(tcp) {
                const double r=pos[kin.rotAxis];
                addRotation(kin,r,-vel[kin.rotAxis],vel.data());
                double x,y,z;
                kin.RotatedOffset(r,x,y,z);
                pos[0]-=x; pos[1]-=y; pos[2]-=z;
            }
            PvtAbsSegment seg;
            seg.ticks=t-previous;
            for(int a=0;a<n;++a) {
                seg.absPos.push_back(static_cast<float>(pos[a]));
                seg.axisSpeed.push_back(static_cast<float>(vel[a]));
            }
            out.push_back(std::move(seg));
            previous=t;
        }
        total+=ticks;
    }
    const double needed=stretchRequired(start,out,opt,kin);
    if(!std::isfinite(needed)) return fail("Invalid PVT interpolation");
    if(needed>1.000001) {
        stretch*=needed*1.00002;
        continue;
    }
    if(stats) *stats={points.size(),out.size(),planned*1000,total*opt.tickMs,total*tick/planned,total};
    return true;
    }
    return fail("Quantized PVT speed or acceleration exceeds limits after retiming");
}
}
