// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <cmath>
#include <cstring>

namespace shoulder {
using Time = std::uint64_t;
struct DoubleClick {
    bool down=true, waiting=false;
    Time first=0;
    bool tick(unsigned buttons,Time ms,bool eligible){
        const bool current=(buttons&0x80)!=0;
        const bool pressed=current&&!down;
        down=current;
        // Ignore the release of a chord, including Companion and Focus.
        if(!eligible || (buttons&0x37fu)){ waiting=false; return false; }
        if(waiting && ms-first>330) waiting=false;
        if(!pressed)return false;
        if(waiting){ waiting=false; return true; }
        waiting=true; first=ms; return false;
    }
};
enum class Policy:unsigned { Passive, Left, EnterAim };
struct Result {Policy policy; bool request; bool timeout;};
// The gameplay director's base and derived third-person rigs both construct
// this exact pivot layout. First person and all other camera types are excluded.
inline bool compatibleRig(std::uintptr_t vtableRva,bool derivedKnown){
    return vtableRva==0x65b60b0u || (derivedKnown&&vtableRva==0x63d96d0u);
}
// Free focusing is also used by ordinary LT targeting. Explicit dual-stick
// Focus or the native special ability gives the game priority over INPUT,
// but no longer suspends the selected shoulder's native pivot.
struct FocusGate {
    enum State{Idle,Targeting,Special} state=Idle;
    bool tick(bool freeFocus,bool aimHeld,bool sticks,bool specialAbility=false){
        if(sticks||specialAbility){state=Special;return true;}
        if(!freeFocus){state=aimHeld?Targeting:Idle;return false;}
        if(state==Special)return true;
        if(aimHeld||state==Targeting){state=Targeting;return false;}
        // An ambiguous free-focus flag alone is not evidence of special Focus.
        return false;
    }
};
// Arm the existing native shoulder protocol as soon as the user requests
// left aiming, rather than after the native aim camera has already appeared.
// The caller still checks IS_PED_ARMED, so unarmed zoom stays on Policy::Left.
inline bool aimCandidate(bool nativeActive,bool left,bool held){
    return nativeActive||(left&&held);
}
// Social/weapon targeting may raise the gameplay hint flag, or temporarily
// drop the ordinary gameplay-rendering flag while the native director blends.
// Retain a confirmed LT lock until LT, target/focus evidence and the native hint clear.
// The ambiguous pre-lock hint is accepted only from an already-held LT zoom,
// not from an unrelated cinematic/hint. Explicit Focus and unsafe contexts reset it.
struct TargetBridge {
    bool retained=false, previousZoom=false;
    bool tick(bool eligible,bool aimHeld,bool targeting,bool freeFocus,
              bool hint,bool unarmed){
        if(!eligible){ *this={}; return false; }
        if(aimHeld&&(targeting||freeFocus||(unarmed&&previousZoom&&hint)))
            retained=true;
        if(!aimHeld&&!targeting&&!freeFocus&&!hint)retained=false;
        previousZoom=aimHeld;
        return retained;
    }
};
inline bool cameraContext(bool gameplay,bool hint,bool locked){
    return (gameplay||locked)&&(!hint||locked);
}
struct CameraDecision {bool valid,controlsOwned;};
// Focus, like the wheel, can briefly own the camera rendering/hint flag.
// It only relaxes that soft gate; all hard context guards and the existing
// native rig whitelist still have priority.
inline CameraDecision cameraDecision(bool eligible,bool gameplay,bool hint,bool locked,
                                     bool wheelInput,bool focusInput){
    return {eligible&&cameraContext(gameplay,hint,locked||wheelInput||focusInput),
            wheelInput||focusInput};
}
struct Aim {
    Time start=0,last=0;
    unsigned requests=0;
    bool running=false, manual=false, reached=false, expired=false;
    Result tick(Time t,bool left,bool change,bool active,bool held,bool physical,float raw){
        const auto side=left?Policy::Left:Policy::Passive;
        if(!active){
            *this={};
            return {side,false,false};
        }
        if(!running||change){
            *this={};running=true;start=t;
            manual=!left&&!change;
        }
        if(physical)manual=true;
        const Result idle{Policy::Passive,false,false};
        if(manual)return idle;
        // Keep the pivot bridge active for the whole native left-aim session.
        // A camera's blend can change its source/target rig even after native
        // shoulder selection is accepted; a previous negative sample is not
        // permission to expose the right pivot for one frame.
        const auto bridge=left?Policy::EnterAim:Policy::Passive;
        const Result maintain{bridge,false,false};
        if(!held)return {side,false,false};
        if(expired||reached)return maintain;
        const bool known=std::isfinite(raw)&&std::fabs(raw)>.07f;
        // The native control toggle is complete only once the intended side
        // has been observed. The bridge itself is not used as evidence.
        if(known&&((raw<0)==left)){reached=true;return maintain;}
        // Stop sending input if the engine does not accept the request;
        // keep the selected camera side rather than flashing back to default.
        if(t-start>=1500){expired=true;return {bridge,false,true};}
        bool request=known && (!requests || (requests==1 && t-last>=800 && std::fabs(raw)>.26f));
        if(request){++requests;last=t;}
        return {bridge,request,false};
    }
};
constexpr float target=-.496f;
// Ease ONLY an explicit shoulder selection. Geometry, collision, blend rigs,
// native aim and the game's own camera transitions remain native.
constexpr Time transitionMs=220;
struct ShoulderBlend {
    Time start=0;
    float from=0,to=0;
    float amount(Time now)const {
        if(from==to || now>=start+transitionMs)return to;
        if(now<=start)return from;
        const float u=float(now-start)/float(transitionMs);
        const float ease=u*u*(3.f-2.f*u);
        return from+(to-from)*ease;
    }
    bool moving(Time now)const{return from!=to&&now<start+transitionMs;}
    void select(Time now,bool left){
        from=amount(now);to=left?1.f:0.f;start=now;
    }
    void settle(bool left){from=to=left?1.f:0.f;start=0;}
};
// One atomic command publishes the policy and interpolation together.
// This avoids mixing the old side with a new transition on camera threads.
constexpr unsigned strengthBits=10;
constexpr unsigned strengthMax=(1u<<strengthBits)-1;
constexpr unsigned commandShift=2+strengthBits;
inline Time packCommand(Time now,Policy p,float amount){
    const auto q=unsigned(amount*float(strengthMax)+.5f);
    return ((now+300)<<commandShift)|(Time(q)<<2)|unsigned(p);
}
inline Time handoffCommand(Time now,bool left,bool fading,bool armed,float amount){
    return (left||fading)?packCommand(now,armed?Policy::EnterAim:Policy::Left,amount):0;
}
inline Policy commandPolicy(Time cmd){return Policy(cmd&3);}
inline float commandAmount(Time cmd){return float((cmd>>2)&strengthMax)/float(strengthMax);}
inline bool commandFresh(Time cmd,Time now){return cmd&&now<=(cmd>>commandShift);}
inline float coefficient(float raw,Policy policy,float amount){
    if(policy==Policy::Passive||amount<=0.f)return raw;
    const float want=(policy==Policy::EnterAim&&raw<-.07f)?raw:target;
    // Endpoint exactly equals 2.5, without interpolation roundoff.
    return amount>=1.f?want:raw+(want-raw)*amount;
}
// Scoped native producer output. The original producer has already
// finished its recalculation when publish is called. Restore the most recent
// genuine value after its enclosing native callback, not an earlier sample.
struct ScopedCoefficient {
    float* live=nullptr;
    float raw=0,injected=0;
    bool changed=false;
    bool hasOverride(float value)const{return changed&&value==injected;}
    bool publish(float* value,Policy policy,float amount=1.f){
        changed=false;
        live=value;
        raw=*value;
        if(policy==Policy::Passive||amount<=0.f||!std::isfinite(raw))return false;
        injected=coefficient(raw,policy,amount);
        changed=raw!=injected;
        if(changed)*live=injected;
        return true;
    }
    void restore(){
        // If a later native write supersedes ours, leave its value intact.
        if(live&&hasOverride(*live))*live=raw;
        changed=false;live=nullptr;
    }
};
template<class F>
inline void pivot(float* live,float* next,Policy policy,F original,float amount=1.f,const ScopedCoefficient* scoped=nullptr){
    const float a=*live,b=*next;
    if(policy==Policy::Passive || amount<=0.f || !std::isfinite(a)||!std::isfinite(b)){original();return;}
    // During armed aiming let a native left offset through unchanged. Protect
    // BOTH endpoints independently: a left current endpoint does not imply
    // the blend's next endpoint is also left.
    // A nested pivot may see a partial producer override. Always blend its
    // raw native coefficient, never reapply easing to an already eased value.
    const float rawA=scoped&&scoped->hasOverride(a)?scoped->raw:a;
    const float wantA=coefficient(rawA,policy,amount);
    const float wantB=coefficient(b,policy,amount);
    // Only the two local right-axis coefficients. Both are recomputed by the game.
    // Restore before the next component sees them. Never change the camera matrix.
    const bool changeA=a!=wantA,changeB=b!=wantB;
    if(changeA)*live=wantA;
    if(changeB)*next=wantB;
    original();
    if(changeA)*live=a;
    if(changeB)*next=b;
}
}
