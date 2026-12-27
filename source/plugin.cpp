// VI-LeftShoulderCam 2.7. SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "natives.h"
#include <xinput.h>
#include "handoff.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <atomic>
HMODULE self;
std::atomic<bool> menu{false};
void menuEvent(const char* name,const char*,void*){menu=!strcmp(name,"menu_opened");}
bool menuVisible(){
 if(menu.load())return true;
 HMODULE mod=GetModuleHandleW(L"VI-ViceCam.asi");
 auto address=mod?GetProcAddress(mod,"VI_ViceCam_MenuVisible"):nullptr;
 BOOL (*f)()=nullptr;std::memcpy(&f,&address,sizeof f);
 return f&&f();
}
constexpr Hash joaat(const char* s){
 unsigned h=0;
 while(*s){h+=*s++;h+=h<<10;h^=h>>6;}
 h+=h<<3;h^=h>>11;return h+(h<<15);
}
static_assert(joaat("input_switch_shoulder")==0x827E9EE8u);
static_assert(joaat("input_aim")==0xF84FA74Fu);
bool foot(Ped p){
 return p.valid()&&ENTITY::DOES_ENTITY_EXIST(p)&&PED::IS_PED_ON_FOOT(p)
 &&!PED::IS_PED_IN_ANY_VEHICLE(p,false,false,false)&&!PED::IS_PED_GETTING_INTO_A_VEHICLE(p)
 &&!ENTITY::IS_ENTITY_DEAD(p)&&!PED::IS_PED_RAGDOLL(p)&&!PED::IS_PED_SWIMMING(p)
 &&!ENTITY::_IS_ENTITY_FROZEN(p)&&ENTITY::IS_ENTITY_VISIBLE(p)&&!PED::IS_PED_USING_ANY_SCENARIO(p,false)
 &&!PED::IS_PED_RUNNING_MOBILE_PHONE_TASK(p,false)&&!vh::invoke<BOOL>(0x7030AF245D52AA90ull,p)
 &&CAM::IS_SCREEN_FADED_IN()&&!CAM::IS_CINEMATIC_CAM_RENDERING()
 &&!CAM::IS_FIRST_PERSON_CAMERA_ACTIVE(true,true,true)&&!CAM::IS_FIRST_PERSON_AIM_CAM_ACTIVE()
 &&!PED::IS_PED_AIMING_FROM_COVER(p);
}
#include "shoulder.hpp"
using namespace shoulder;
using Byte=unsigned char;
using Step=void(*)(Byte*);
static Byte* image=nullptr;
static bool derivedKnown=false;
static Step originalStep=nullptr,originalProducer=nullptr,originalOuterA=nullptr,originalOuterB=nullptr;
static int rebuildHook=0;
static std::atomic<unsigned> rebuildHits{0};
static std::atomic<Time> command{0},lastSample{0};
static std::atomic<float> rawX{0};
static_assert(std::atomic<Time>::is_always_lock_free && std::atomic<float>::is_always_lock_free);
template<class T> static T read(const Byte* src){
    T v;std::memcpy(&v,src,sizeof v);return v;
}
template<class T> static bool checked(const Byte* src,T& value){
    SIZE_T n=0;
    return src&&ReadProcessMemory(GetCurrentProcess(),src,&value,sizeof value,&n)&&n==sizeof value;
}
static constexpr uintptr_t slot=0x65B8CB8, pivotStep=0xD9E750;
static constexpr uintptr_t producerStep=0x5720B00, outerASlot=0x65B8E08, outerBSlot=0x65B8808;
static constexpr uintptr_t outerAStep=0x975E60, outerBStep=0xED4C80;
// Unlike the direct pivot's prologue (which reaches a VEX instruction),
// this starts with ordinary x64 push/sub/lea/mov instructions that MinHook
// can relocate. The producer is called immediately before BOTH direct pivots.
static constexpr unsigned char producerPrefix[]={0x56,0x48,0x83,0xec,0x20,0x48,0x8d,0x51,0x10,
 0x48,0x89,0xce};
static bool eligiblePivot(Byte* node,Byte*& rig,bool& primary){
    if(!node)return false;
    Byte *director=nullptr,*vt=nullptr,*partner=nullptr;
    if(!checked(image+0x99FECE8,director)||!director||!checked(director,vt)||vt!=image+0x65B6020||
       !checked(director+0x910,rig))return false;
    const auto candidate=reinterpret_cast<Byte*>(reinterpret_cast<std::uintptr_t>(node)-0x35A0);
    primary=rig&&candidate==rig;
    if(!primary){
        if(!checked(director+0x918,partner)||!partner||candidate!=partner)return false;
        rig=partner;
    }
    vt=read<Byte*>(rig);
    return compatibleRig(reinterpret_cast<std::uintptr_t>(vt)-reinterpret_cast<std::uintptr_t>(image),derivedKnown)&&
       read<Byte*>(node+0x210)==rig+0x3010&&read<Byte*>(node+0x218)==rig+0x3580;
}
static void sample(float raw,Time t){
    rawX.store(raw,std::memory_order_relaxed);
    lastSample.store(t,std::memory_order_release);
}
struct NativeScope {
    NativeScope* parent;
    Byte* producer;
    Policy policy;
    float amount;
    bool primary;
    ScopedCoefficient coefficient;
};
static thread_local NativeScope* scope=nullptr;
static void updatePivot(Byte* node){
    const auto cmd=command.load(std::memory_order_acquire);
    if(!cmd){originalStep(node);return;}
    const Time t=GetTickCount64();
    Byte* rig=nullptr;bool primary=false;
    if(!commandFresh(cmd,t)||!eligiblePivot(node,rig,primary)){originalStep(node);return;}
    auto live=reinterpret_cast<float*>(rig+0x3010);
    auto future=reinterpret_cast<float*>(rig+0x3580);
    // A nested virtual consumer shares the exact interpolation of the
    // enclosing native rebuild (including its original, unblended sample).
    NativeScope* enclosing=nullptr;
    for(auto* s=scope;s;s=s->parent)
        if(s->producer==rig+0x3000){enclosing=s;break;}
    const ScopedCoefficient* scoped=enclosing?&enclosing->coefficient:nullptr;
    if(primary)sample(scoped&&scoped->hasOverride(*live)?scoped->raw:*live,t);
    const auto policy=enclosing?enclosing->policy:commandPolicy(cmd);
    const auto amount=enclosing?enclosing->amount:commandAmount(cmd);
    pivot(live,future,policy,[&]{originalStep(node);},amount,scoped);
}
static void updateProducer(Byte* producer){
    // Native writes its two vectors; do not rerun or replace any of its math.
    originalProducer(producer);
    auto* s=scope;
    if(!s||s->producer!=producer)return;
    auto* live=reinterpret_cast<float*>(producer+0x10);
    if(s->primary)sample(*live,GetTickCount64());
    if(s->coefficient.publish(live,s->policy,s->amount))
        rebuildHits.fetch_add(1,std::memory_order_relaxed);
}
static void outer(Byte* node,Step original,uintptr_t producerOffset,uintptr_t pivotOffset){
    const auto cmd=command.load(std::memory_order_acquire);
    if(!commandFresh(cmd,GetTickCount64())||commandPolicy(cmd)==Policy::Passive||commandAmount(cmd)<=0.f){original(node);return;}
    Byte *producer=read<Byte*>(node+producerOffset),*p=read<Byte*>(node+pivotOffset),*rig=nullptr;
    bool primary=false;
    if(!eligiblePivot(p,rig,primary)||producer!=rig+0x3000||read<Byte*>(producer)!=image+0x65b8c60){
        original(node);return;
    }
    // Scope lasts only for this native callback, including its direct rebuild.
    // The alternate path may have additional native consumers after the
    // direct pivot, so they also see the same coherent offset until return.
    NativeScope s{scope,producer,commandPolicy(cmd),commandAmount(cmd),primary,{}};
    scope=&s;
    original(node);
    s.coefficient.restore();
    scope=s.parent;
}
static void updateOuterA(Byte* n){outer(n,originalOuterA,0x38,0x40);}
static void updateOuterB(Byte* n){outer(n,originalOuterB,0x40,0x48);}
static bool anchor(uintptr_t rva,const void* bytes,size_t size){
    if(!memcmp(image+rva,bytes,size))return true;
    char msg[100];snprintf(msg,sizeof msg,"[VI-LSC] rebuild signature mismatch RVA=%llx",static_cast<unsigned long long>(rva));logLine(msg);
    return false;
}
static bool compatibleRebuild(){
    if(read<Byte*>(image+outerASlot)!=image+outerAStep||read<Byte*>(image+outerBSlot)!=image+outerBStep){
        logLine("[VI-LSC] rebuild callback table mismatch or busy");return false;
    }
    return anchor(producerStep,producerPrefix,sizeof producerPrefix)&&
      anchor(0x975fef,"\x48\x8b\x4e\x38\xe8\x08\xab\xda\x04",9)&&
      anchor(0x976004,"\x48\x8b\x4e\x40",4)&&
      anchor(0x97600f,"\xe9\x9c\xb1\xda\x04",5)&&
      anchor(0xed4da9,"\x48\x8b\x4e\x40",4)&&
      anchor(0xed4de3,"\xe8\x18\xbd\x84\x04\x48\x8b\x4e\x48\xe8\xbf\xc3\x84\x04",14)&&
      anchor(0x5720b0c,"\xe8\xff\x80\xd8\xfa",5)&&
      anchor(0x5720b20,"\xe9\x6b\x81\xd8\xfa",5)&&
      anchor(0x572124e,"\x48\x8b\x89\x10\x02\0\0\xc4\xe2\x79\x18\x21",12);
}
static bool compatible(){
    if(getGameVersion()!=1794606036u||getHookVersion()<0xe02||!nativeExists(0xF06CA07CB9FA3991ull))return false;
    size_t size=0;
    image=static_cast<Byte*>(getGameImage(&size));
    if(!image||size!=0xB06D000||read<WORD>(image)!=IMAGE_DOS_SIGNATURE)return false;
    auto pe=read<DWORD>(image+60);
    if(pe<64||pe>4096||read<DWORD>(image+pe)!=IMAGE_NT_SIGNATURE||
       read<WORD>(image+pe+4)!=IMAGE_FILE_MACHINE_AMD64||
       read<DWORD>(image+pe+8)!=1794606036u||read<DWORD>(image+pe+80)!=0xB06D000)return false;
    derivedKnown=read<Byte*>(image+0x63d96d8)==image+0x3222ce0 &&
       !memcmp(image+0x3222bcc,"\xe8\x3f\x5b\x63\x02\x48\x8d\x05\xf8\x6a\x1b\x03\x48\x89\x07",15) &&
       !memcmp(image+0x585898c,"\x4c\x8d\xa6\xa0\x35\0\0\x4c\x8d\x8e\x80\x35\0\0\x4c\x8d\x86\x10\x30\0\0",21);
    return read<Byte*>(image+slot)==image+pivotStep &&
       read<Byte*>(image+0x65b8c78)==image+0x4a8b90 &&
       read<Byte*>(image+0x65b60b8)==image+0x42121e0 &&
       !memcmp(image+0x5073c10,"\x48\x8b\x05\xd1\xb0\x98\x04\xc3",8)&&
       !memcmp(image+0x585a55e,"\x4c\x89\xa6\x10\x02\0\0\x4c\x89\xbe\x18\x02\0\0",14)&&
       !memcmp(image+0xd9e7eb,"\x48\x8b\x86\x10\x02\0\0",7)&&
       !memcmp(image+0xd9e9b6,"\x48\x8b\x86\x18\x02\0\0",7);
}
// Retain the proven virtual path; ViceHook owns the additional direct detour.
static bool replace(uintptr_t cellRva,Step from,Step to){
    auto cell=reinterpret_cast<void**>(image+cellRva);
    MEMORY_BASIC_INFORMATION m{};
    if(!VirtualQuery(cell,&m,sizeof m)||m.State!=MEM_COMMIT)return false;
    if(m.Protect!=PAGE_READONLY && m.Protect!=PAGE_READWRITE && m.Protect!=PAGE_WRITECOPY)return false;
    DWORD prev=0,temp=0;
    if(m.Protect==PAGE_READONLY&&!VirtualProtect(cell,sizeof(void*),PAGE_READWRITE,&prev))return false;
    bool ok=InterlockedCompareExchangePointer(cell,(void*)to,(void*)from)==(void*)from;
    if(prev&&!VirtualProtect(cell,sizeof(void*),prev,&temp))logLine("[VI-LSC] camera table protection could not be restored");
    return ok;
}
static bool attached=false,outerA=false,outerB=false;
static void cleanup(){
    command=0;
    if(outerB){replace(outerBSlot,updateOuterB,originalOuterB);outerB=false;}
    if(outerA){replace(outerASlot,updateOuterA,originalOuterA);outerA=false;}
    if(attached){replace(slot,updatePivot,originalStep);attached=false;}
    // SDK removes its own registered detours before unloading this module.
    rebuildHook=0;
}
static bool attach(){
    if(!compatible())return false;
    HMODULE keep{};
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(self),&keep))return false;
    originalStep=reinterpret_cast<Step>(image+pivotStep);
    if(!(attached=replace(slot,originalStep,updatePivot)))return false;
    rebuildHits=0;
    if(compatibleRebuild()){
        originalOuterA=reinterpret_cast<Step>(image+outerAStep);
        originalOuterB=reinterpret_cast<Step>(image+outerBStep);
        // All-or-nothing for the extra path. No custom executable patch.
        if((outerA=replace(outerASlot,originalOuterA,updateOuterA))&&
           (outerB=replace(outerBSlot,originalOuterB,updateOuterB))){
            rebuildHook=hookInstall(self,image+producerStep,reinterpret_cast<void*>(updateProducer),
                reinterpret_cast<void**>(&originalProducer),producerPrefix,sizeof producerPrefix);
            if(!rebuildHook)logLine("[VI-LSC] native producer hookInstall refused");
        }else logLine("[VI-LSC] rebuild callback table replacement refused");
        if(!rebuildHook){
            if(outerB){replace(outerBSlot,updateOuterB,originalOuterB);outerB=false;}
            if(outerA){replace(outerASlot,updateOuterA,originalOuterA);outerA=false;}
        }
    }
    logLine(rebuildHook?"[VI-LSC] scoped native rebuild attached (producer + 2 callbacks)":"[VI-LSC] scoped rebuild unavailable, original pivot retained");
    return true;
}
static void run(){
    if(!attach()){logLine("[VI-LSC] incompatible build or busy pivot");showNotification("LeftShoulderCam : caméra incompatible");return;}
    eventSubscribe(self,"menu_opened",menuEvent,nullptr);
    eventSubscribe(self,"menu_closed",menuEvent,nullptr);
    DoubleClick click;FocusInputGate focusInputGate;WheelGate wheelGate;FocusGate focusGate;TargetBridge targetBridge;Aim aim;ShoulderBlend blend;
    bool left=false,confirmed=false;
    Time previous=0;
    unsigned priorTargetState=0;
    bool rebuildConfirmed=false;
    Ped old{};
    logLine(derivedKnown?"[VI-LSC] 2.7 native pivot + scoped rebuild | double R3 | smooth 220 ms | Focus shoulder retained":"[VI-LSC] 2.7 base native pivot | smooth 220 ms | Focus shoulder retained | derived rig unverified");
    for(;;){
        WAIT(0);
        Time t=GetTickCount64();
        unsigned hits=rebuildHits.load(std::memory_order_relaxed);
        if(hits&&!rebuildConfirmed){
            logLine("[VI-LSC] direct native pivot rebuild reached and left policy applied");
            rebuildConfirmed=true;
        }
        Ped p=PLAYER::PLAYER_PED_ID();
        VhPad pad{};bool connected=getPadState(&pad);
        bool inView=connected&&gameInView()&&!menuVisible()&&p.valid()&&old==p&&t-previous<500;
        previous=t;old=p;
        if(!left&&!blend.moving(t)&&!aim.running&&!(pad.buttons&0x80)&&!click.waiting){
            command=0;blend.settle(false);click.tick(pad.buttons,t,false);focusGate={};focusInputGate={};targetBridge={};wheelGate={};priorTargetState=0;continue;
        }
        // All ordinary non-camera exclusions stay hard. The real Focus
        // ability is now classified as a control handoff, not a camera reset.
        bool eligible=inView&&!STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS()&&foot(p);
        bool aimHeld=inView&&(pad.leftTrigger>15||PAD::IS_CONTROL_PRESSED(0,joaat("input_aim")));
        int player=inView?PLAYER::GET_PLAYER_INDEX():0;
        bool freeFocus=inView&&PLAYER::_IS_PLAYER_FREE_FOCUSING(player);
        bool specialAbility=eligible&&PLAYER::IS_SPECIAL_ABILITY_ACTIVE(p,0);
        bool sticks=eligible&&(pad.buttons&0xc0)==0xc0;
        if(!eligible)focusGate={};
        bool focus=eligible&&focusGate.tick(freeFocus,aimHeld,sticks,specialAbility);
        bool focusInput=focusInputGate.tick(eligible,focus,t);
        bool wheel=inView&&read<BYTE>(image+0x9E2FF10)==1;
        bool lb=inView&&(pad.buttons&0x100)!=0;
        bool wheelInput=wheelGate.tick(inView,lb,wheel,t);
        bool gameplay=eligible&&CAM::IS_GAMEPLAY_CAM_RENDERING();
        bool hint=eligible&&CAM::IS_GAMEPLAY_HINT_ACTIVE();
        bool nativeAim=eligible&&CAM::IS_AIM_CAM_ACTIVE();
        bool armed=eligible&&(aimHeld||nativeAim||targetBridge.retained)&&WEAPON::IS_PED_ARMED(p,7);
        // Only query lock-on when relevant; no additional native calls at
        // rest on the default right shoulder.
        bool targeting=eligible&&!focusInput&&(aimHeld||targetBridge.retained)&&PLAYER::IS_PLAYER_TARGETTING_ANYTHING(player);
        // Special Focus must not be latched as an LT target when it ends.
        bool locked=targetBridge.tick(eligible&&!focusInput,aimHeld,targeting,freeFocus,hint,!armed);
        const auto context=cameraDecision(eligible,gameplay,hint,locked,wheelInput,focusInput);
        bool valid=context.valid;
        // Emit changes only, never per-frame logs. The values distinguish a
        // target gate from a different/unrecognised native rig if it persists.
        unsigned ts=(aimHeld?1u:0u)|(targeting?2u:0u)|(freeFocus?4u:0u)|(hint?8u:0u)|(gameplay?16u:0u)|(locked?32u:0u)|(valid?64u:0u)|(lb?128u:0u)|(wheel?256u:0u)|(wheelInput?512u:0u)|(focus?1024u:0u)|(specialAbility?2048u:0u)|(focusInput?4096u:0u);
        if(ts!=priorTargetState){
            if(left&&((ts|priorTargetState)&(47u|128u|256u|512u|1024u|2048u|4096u))){
                Byte *dir=nullptr,*vt=nullptr,*rig=nullptr;unsigned long long rigRva=0;
                if(checked(image+0x99FECE8,dir)&&dir&&checked(dir,vt)&&vt==image+0x65B6020&&
                   checked(dir+0x910,rig)&&rig&&checked(rig,vt)&&vt)
                    rigRva=static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(vt)-reinterpret_cast<std::uintptr_t>(image));
                char msg[384];snprintf(msg,sizeof msg,"[VI-LSC] target LT=%d lockedNative=%d freeFocus=%d hint=%d gameplay=%d bridge=%d eligible=%d rig=%llx rebuilds=%u LB=%d wheel=%d wheelGate=%d Focus=%d ability=%d focusGate=%d",int(aimHeld),int(targeting),int(freeFocus),int(hint),int(gameplay),int(locked),int(valid),rigRva,hits,int(lb),int(wheel),int(wheelInput),int(focus),int(specialAbility),int(focusInput));
                logLine(msg);
            }
            priorTargetState=ts;
        }
        bool change=click.tick(pad.buttons,t,valid&&connected&&!context.controlsOwned);
        if(!valid){command=0;blend.settle(left);aim={};lastSample=0;continue;}
        if(change){left=!left;blend.select(t,left);logLine(left?"[VI-LSC] left":"[VI-LSC] default");}
        const float amount=blend.amount(t);
        const bool fading=blend.moving(t);
        // Keep the modifier alive on the way BACK to vanilla until the
        // strength reaches zero. The native right-side values are the endpoint.
        const auto fadePolicy=armed?Policy::EnterAim:Policy::Left;
        // Focus and the weapon wheel own controls without changing the
        // camera's selected side. Do not send synthetic shoulder input.
        if(context.controlsOwned){
            aim={};
            command.store(handoffCommand(t,left,fading,armed,amount),std::memory_order_release);
            continue;
        }
        if(!left&&!change&&!fading&&!aim.running){command=0;continue;}
        bool active=aimCandidate(nativeAim,left,aimHeld)&&armed;
        bool held=active&&aimHeld;
        Time at=lastSample.load(std::memory_order_acquire);
        float raw=rawX.load(std::memory_order_relaxed);
        // Reuse a fresh unmodified native pivot sample on the first aim tick.
        // Discarding it unconditionally deferred the first shoulder request.
        if(!at||at+250<t){
            raw=0;
            if(active){
                auto c=CAM::GET_GAMEPLAY_CAM_COORD(),pos=ENTITY::GET_ENTITY_COORDS(p,true);
                float yaw=CAM::GET_GAMEPLAY_CAM_ROT(2).z;
                raw=(c.x-pos.x)*std::cos(yaw)+(c.y-pos.y)*std::sin(yaw);
            }
        }else if(!confirmed){
            char msg[100];snprintf(msg,sizeof msg,"[VI-LSC] native gameplay pivot reached, original local x=%.4f",raw);logLine(msg);confirmed=true;
        }
        auto result=aim.tick(t,left,change,active,held,(pad.buttons&4)!=0,raw);
        // Do not intercept the user's native armed shoulder input. Otherwise
        // release the left correction smoothly while Aim follows 2.5.
        auto policy=result.policy;
        if(!left&&fading&&!(pad.buttons&4)&&!aim.manual)policy=fadePolicy;
        if(left&&policy==Policy::Passive)blend.settle(true);
        command.store(packCommand(t,policy,amount),std::memory_order_release);
        if(result.request){
            bool sent=PAD::SET_CONTROL_VALUE_NEXT_FRAME(0,joaat("input_switch_shoulder"),1.f);
            logLine(sent?"[VI-LSC] requested native aim shoulder":"[VI-LSC] aim input declined");
        }
        if(result.timeout)logLine("[VI-LSC] native aim unconfirmed, shoulder bridge maintained");
    }
}
BOOL APIENTRY DllMain(HMODULE h,DWORD why,LPVOID){
    if(why==DLL_PROCESS_ATTACH){self=h;unloadHandlerRegister(h,cleanup);scriptRegister(h,run);}
    if(why==DLL_PROCESS_DETACH)scriptUnregister(h);
    return TRUE;
}
