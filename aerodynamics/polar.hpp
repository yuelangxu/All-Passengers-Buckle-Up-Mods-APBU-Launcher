#pragma once
// Flight Physics Lab. Neutral 2-D section data; no finite-wing or engine/gear effects.
// SI: geometric alpha and plain-flap deflection in radians; positive deflection TE down.
// CL positive lift, CD aerodynamic drag, CM nose-up about the undeflected quarter-chord.
#include <cstdint>
#include <cmath>
namespace aero {
struct Coeff {double cl,cd,cm;};
enum class Foil : unsigned {NACA0012, SC20714, Count};
struct Quality {double confidence;unsigned flags;};
enum Flags : unsigned {
    ReClamped=1, FlapClamped=2, SeparatedProxy=4, CompressibilityProxy=8,
    ThinWaveProxy=16, MachClamped=32, LowNetworkConfidence=64, InvalidInput=128
};
namespace detail {
#include "polar_lut.inc"
constexpr double pi=3.14159265358979323846;
constexpr double deg=180./pi,rad=pi/180.;
template<class T, unsigned N> inline constexpr unsigned size(const T(&)[N]){return N;}
static_assert(size(datasets)==unsigned(Foil::Count),"Section map incomplete");
constexpr unsigned NR=size(logR),NF=size(flaps),NM=size(speeds),NA=size(angles);
static_assert(NR*NF*NM*NA*4==size(lut_naca0012),"Inconsistent interpolation strides");
inline double bound(double x,double lo,double hi){return x<lo?lo:(x>hi?hi:x);}
inline double smooth(double x){x=bound(x,0.,1.);return x*x*(3.-2.*x);}
inline Coeff mix(Coeff a,Coeff b,double u){
    return {a.cl+(b.cl-a.cl)*u,a.cd+(b.cd-a.cd)*u,a.cm+(b.cm-a.cm)*u};
}
struct Cell{unsigned i;double u;};
template<unsigned N> inline Cell locate(const double (&axis)[N],double x){
    if(x<=axis[0])return {0,0};
    if(x>=axis[N-1])return {N-2,1};
    unsigned l=0,h=N-1;
    while(l+1<h){unsigned k=(l+h)>>1;if(axis[k]<=x)l=k;else h=k;}
    return {l,(x-axis[l])/(axis[h]-axis[l])};
}
inline Coeff interp(unsigned f,double a,double m,double d,double re,double &confidence){
    Cell A=locate(angles,a),D=locate(flaps,d),M=locate(speeds,m),R=locate(logR,std::log(re));
    double out[4]={};
    for(unsigned r=0;r<=1;r++)for(unsigned j=0;j<=1;j++){
        double rf=(r?R.u:1-R.u)*(j?D.u:1-D.u);
        if(rf==0.)continue;
        for(unsigned k=0;k<=1;k++){
            double w=rf*(k?M.u:1-M.u);
            if(w==0.)continue;
            unsigned l=(((R.i+r)*NF+(D.i+j))*NM+(M.i+k))*NA+A.i;
            const std::int16_t* p=datasets[f]+4*l;
            for(unsigned q=0;q<4;q++)out[q]+=w*(p[q]+A.u*double(p[q+4]-p[q]));
        }
    }
    confidence=out[3]*.001;
    return {out[0]/11000.,std::exp(out[1]/4096.),out[2]/16000.};
}
// Fully separated fallback, forces resolved from a TWO-SIDED plate normal.
// An effective chord rotates by a fraction of a plain flap angle. This does not
// model asymmetric vortex lift or mean flutter forces on damaged structure.
inline Coeff plate(double a,double d,double cf){
    constexpr double f=.30;
    double x=1.-f+f*std::cos(d),y=f*std::sin(d);
    double l=std::sqrt(x*x+y*y);
    double effective=a+std::atan2(y,x);
    double s=std::sin(effective),c=std::cos(effective);
    double normal=2.*s*l;
    return {normal*c,normal*s+cf*l,(.25*x/l-.5*l)*normal};
}
// Linearized supersonic thin diamond section, zero mean line. Deflected aft
// chord adds supersonic pressure loading. Thickness is an equal-t/c proxy.
// Correct only for small disturbances away from Mach 1 with attached shocks.
inline Coeff wave(double a,double m,double d,double tc,double cf){
    double slope=4./std::sqrt(m*m-1.);
    constexpr double f=.30;
    double cl=slope*(a+f*d);
    double cd=cf+slope*(tc*tc+(1.-f)*a*a+f*(a+d)*(a+d));
    double cm=-slope*(.25*a+f*(.75-.5*f)*d);
    return {cl,cd,cm};
}
} // namespace detail
// separation01 represents EXTRA detached-flow fraction. The baseline map already
// includes static stall. Never force all strips into stall from a single fuselage flag.
inline Coeff evaluate(Foil type,double alpha_rad,double mach,double flap_rad,double separation01,
                      double Re,Quality* status=nullptr) noexcept {
    using namespace detail;
    unsigned id=unsigned(type),flags=0;
    if(id>=unsigned(Foil::Count)||!std::isfinite(alpha_rad)||!std::isfinite(mach)||
       !std::isfinite(flap_rad)||!std::isfinite(Re)||!std::isfinite(separation01)||Re<=0.){
        if(status)*status={0.,InvalidInput};
        return {0.,0.,0.};
    }
    if(Re<2e5||Re>12e6)flags|=ReClamped;
    if(std::abs(flap_rad)>30*rad)flags|=FlapClamped;
    if(mach<0.||mach>3.)flags|=MachClamped;
    double re=bound(Re,2e5,12e6),m=bound(mach,0.,3.),d=bound(flap_rad,-30*rad,30*rad);
    double a=std::remainder(alpha_rad,2*pi),ad=a*deg;
    double w=bound(separation01,0.,1.),confidence=0.;
    if(m>.50)flags|=CompressibilityProxy;
    double blend=smooth((m-1.08)/.22);
    if(blend>0.)flags|=ThinWaveProxy;
    // At medium and high angles transition away from linearized supersonic theory.
    double outer=std::abs(ad);
    double flat=smooth((outer-(24.-14.*blend))/(10.+8.*blend));
    double detached=flat+(1.-flat)*w;
    if(detached>0.||outer>=18.)flags|=SeparatedProxy;
    Coeff q={};
    if(blend<1.&&detached<1.){
        q=interp(id,ad,m,d*deg,re,confidence);
        if(confidence<.5)flags|=LowNetworkConfidence;
    }
    if(blend>0.||detached>0.){
        // Both sides of a turbulent flat plate. Compressibility is not included.
        double cf=.91/std::pow(std::log10(re),2.58);
        if(blend>0.&&detached<1.)q=mix(q,wave(a,m,d,thickness[id],cf),blend);
        if(detached>0.)q=mix(q,plate(a,d,cf),detached);
    }
    if(status)*status={confidence,flags};
    return q;
}
inline Coeff sampleFor(Foil type,double alpha_rad,double mach,double flap_rad,double separation01,double Re) noexcept {
    return evaluate(type,alpha_rad,mach,flap_rad,separation01,Re);
}
} // namespace aero

