#pragma once
#include "PvtTrajectoryPlan.h"
#include "TcpOffsetKinematics.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace smooth_pvt {
constexpr double radians = 0.017453292519943295;

// Linear contribution of angular velocity (degrees/s) about the configured pivot.
inline void addRotation(const TcpOffsetKinematics4& kin,double angle,double rate,double* v)
{
    double x,y,z;
    kin.RotatedOffset(angle,x,y,z);
    const double w=rate*radians;
    switch(kin.rotAbout) {
    case 'X': v[1]-=w*z; v[2]+=w*y; break;
    case 'Y': v[0]+=w*z; v[2]-=w*x; break;
    default: v[0]-=w*y; v[1]+=w*x; break;
    }
}

// Controller cubic Hermite interpolation. Velocity is quadratic in normalized
// time. Check joint extrema analytically, and bound TCP speed between samples
// by max acceleration times half the sampling interval.
inline double stretchRequired(const std::vector<double>& start,const std::vector<PvtAbsSegment>& segments,
    const PvtPlanOptions& opt,const TcpOffsetKinematics4& kin)
{
    const auto& lim=opt.limits;
    const bool tcp=opt.tcp.useTcpPathLength;
    const int n=opt.axisCount, rot=kin.rotAxis;
    const int dims=tcp ? 3 : (opt.speedAxisCount>0 ? std::min(n,opt.speedAxisCount) : n);
    const double radius=std::hypot(kin.offsetX,kin.offsetY,kin.offsetZ);
    double scale=1;
    const PvtAbsSegment* prev=nullptr;
    for(const auto& seg:segments) {
        const double dt=seg.ticks*opt.tickMs/1000.;
        double c[32]{},b[32]{},a[32]{},vmax[32]{},amax[32]{};
        double feedAccel=0;
        for(int k=0;k<n;++k) {
            const double p=prev ? prev->absPos[k] : start[k];
            const double d=(seg.absPos[k]-p)/dt, end=seg.axisSpeed[k];
            c[k]=prev ? prev->axisSpeed[k] : 0.;
            b[k]=6*d-4*c[k]-2*end;
            a[k]=3*(c[k]+end-2*d);
            if(!std::isfinite(a[k]+b[k]+c[k])) return std::numeric_limits<double>::infinity();
            vmax[k]=std::max(std::abs(c[k]),std::abs(end));
            if(a[k]!=0) {
                double u=-0.5*b[k]/a[k];
                if(u>0 && u<1) vmax[k]=std::max(vmax[k],std::abs(c[k]+u*(b[k]+u*a[k])));
            }
            amax[k]=std::max(std::abs(b[k]),std::abs(b[k]+2*a[k]))/dt;
            if(k<dims) feedAccel=std::hypot(feedAccel,amax[k]);
            if(!lim.axisSpeed.empty()) scale=std::max(scale,vmax[k]/lim.axisSpeed[k]);
            for(const auto* limits:{&lim.axisAccel,&lim.axisDecel})
                if(!limits->empty()) scale=std::max(scale,std::sqrt(amax[k]/(*limits)[k]));
        }
        if(tcp) {
            double w=vmax[rot]*radians;
            feedAccel+=radius*(amax[rot]*radians+w*w);
        }
        constexpr int steps=32;
        double peak=0;
        for(int i=0;i<=steps;++i) {
            double u=static_cast<double>(i)/steps;
            double vel[32]{};
            for(int k=0;k<n;++k) vel[k]=c[k]+u*(b[k]+u*a[k]);
            if(tcp) {
                const double theta=(prev ? prev->absPos[rot] : start[rot])
                    +dt*u*(c[rot]+u*(0.5*b[rot]+u*a[rot]/3));
                addRotation(kin,theta,vel[rot],vel);
            }
            double speed=0;
            for(int k=0;k<dims;++k) speed=std::hypot(speed,vel[k]);
            peak=std::max(peak,speed);
        }
        double bound=peak+feedAccel*dt/(2*steps);
        if(!tcp || vmax[rot]==0) {
            double box=0;
            for(int k=0;k<dims;++k) box=std::hypot(box,vmax[k]);
            bound=std::min(bound,box);
        }
        scale=std::max(scale,bound/opt.cmdSpeed);
        prev=&seg;
    }
    return scale;
}
}
