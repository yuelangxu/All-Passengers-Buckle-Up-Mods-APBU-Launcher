#pragma once
// Per-strip, scalar Goman--Khrabrov memory. No automatic rolling moment,
// no stall trigger, no drag or pitching-moment law, no aircraft-specific data.
// See https://doi.org/10.1017/jfm.2022.381 . Angles in radians, rates in rad/s.
#include <cmath>
namespace aero { namespace stall {
struct State {double attachment=1.;bool ready=false;};
enum Flags : unsigned {Invalid=1,HighAngle=2,StateLimit=4,CrossedReversal=8,LargeRate=16};
struct Result {
    double value,delta,attachment,equilibrium,lag_rad,tau1_s;
    unsigned flags;
};
inline double relax(double chord_m,double speed_mps){
    return 4.24*chord_m/speed_mps;
}
// Equation (3.5) times the instantaneous rate, written without a negative
// power of zero. The local ramp assumption is approximate for arbitrary motion.
inline double rampLag(double reducedRate){
    double k=std::abs(reducedRate);
    return std::copysign(2.*(4.24*k+.0815*std::pow(k,2./9.)),reducedRate);
}
struct Delay {double seconds;unsigned flags;};
// Known sinusoidal upstroke. a = mean + amplitude*sin(omega*t)
// Static onset may differ from the mean; if delay extends past reversal,
// an upstroke prediction has ceased to be physically identifiable.
inline Delay periodic(double omega,double amplitude,double mean,double onset,double chord,double speed){
    if(!(omega>0.&&amplitude>0.&&chord>0.&&speed>0.&&std::abs(onset-mean)<amplitude))
        return {0.,Invalid};
    double phase=std::asin((onset-mean)/amplitude);
    double rate=omega*amplitude*std::cos(phase);
    double t=rampLag(rate*chord/(2*speed))/rate;
    double x=phase+omega*t;
    return {(amplitude*std::sin(x)+mean-onset)/rate,x>1.5707963267948966?CrossedReversal:0u};
}
inline double response(double x){
    double y=.5*(1.+std::sqrt(x));return y*y;
}
inline double infer(double a,double slope,double value,unsigned& flags){
    double denom=slope*std::sin(a);
    if(std::abs(denom)<1.e-7)return 1.;
    double r=value/denom;
    if(r>=1.){if(r>1.02)flags|=StateLimit;return 1.;}
    if(r<=.25){flags|=StateLimit;return 0.;}
    double y=2.*std::sqrt(r)-1.;
    return y*y;
}
// a is local effective incidence relative to zero lift; slope is per radian.
// steady(a) returns a signed, dimensionless coefficient evaluated at THIS
// incidence, with the same zero origin. Pass CL for the standard model.
// CN in the NASA TP-1100 comparison is a separately identified proxy.
// delay==nullptr: local ramp. Otherwise, use the prescribed test waveform.
template<class Function>
inline Result advance(State& state,double a,double rate,double dt,double chord,double speed,
                      double slope,const Function& steady,const Delay* delay=nullptr) {
    if(!std::isfinite(a)||!std::isfinite(rate)||!std::isfinite(dt)||!std::isfinite(chord)||
       !std::isfinite(speed)||!std::isfinite(slope)||dt<0.||chord<=0.||speed<=0.||slope<=0.||
       (delay&&(!std::isfinite(delay->seconds)||(delay->flags&Invalid))))
        return {0.,0.,0.,0.,0.,0.,Invalid};
    double reduced=rate*chord/(2.*speed);
    double lag=delay?delay->seconds*rate:rampLag(reduced);
    unsigned flags=delay?delay->flags:0;
    if(std::abs(reduced)>.12)flags|=LargeRate;
    constexpr double d=3.14159265358979323846/180.;
    double y=steady(a);
    if(!std::isfinite(y)||!std::isfinite(lag))return {0.,0.,0.,0.,0.,0.,Invalid};
    double tau=relax(chord,speed);
    if(std::abs(a)>=35.*d){
        state.ready=false;return {y,0.,0.,0.,lag,tau,flags|HighAngle};
    }
    double past=steady(a-lag);
    if(!std::isfinite(past))return {0.,0.,0.,0.,0.,0.,Invalid};
    double eq=infer(a,slope,y,flags),target=infer(a-lag,slope,past,flags);
    if(!state.ready){state.attachment=eq;state.ready=true;}
    state.attachment+=-std::expm1(-dt/tau)*(target-state.attachment);
    double dx=(response(state.attachment)-response(eq))*slope*std::sin(a);
    if(std::abs(a-lag)>25.*d)flags|=HighAngle;
    if(std::abs(a)>25.*d){
        flags|=HighAngle;
        double u=(35.-std::abs(a)/d)*.1;
        dx*=u*u*(3.-2.*u);
    }
    return {y+dx,dx,state.attachment,eq,lag,tau,flags};
}
}} // namespace aero::stall

