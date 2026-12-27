#include "../source/shoulder.hpp"
#include "../source/handoff.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace shoulder;

static void inspect(float x,float y,Policy policy,float expectedX,float expectedY){
 float live[]={x,2.1f,0.6f},next[]={y,3.8f,1.3f};
 int calls=0;
 pivot(live,next,policy,[&](){
   assert(live[0]==expectedX&&next[0]==expectedY);
   assert(live[1]==2.1f&&live[2]==.6f&&next[1]==3.8f&&next[2]==1.3f);
   ++calls;
 });
 assert(calls==1&&live[0]==x&&next[0]==y);
}
static void inspectRebuild(float x,Policy p,float expected,bool active){
    float live[]={x,2.1f,.6f},future[]={.495f,3.8f,1.3f};
    ScopedCoefficient scope;
    assert(scope.publish(live,p)==active);
    assert(live[0]==expected&&live[1]==2.1f&&live[2]==.6f);
    assert(future[0]==.495f&&future[1]==3.8f&&future[2]==1.3f);
    scope.restore();
    assert(live[0]==x);
}
static bool near(float a,float b){return std::fabs(a-b)<.00001f;}
static void testSmooth(){
    ShoulderBlend b;
    const Time t=1000;
    assert(b.amount(t)==0.f&&!b.moving(t));
    b.select(t,true);
    assert(b.moving(t)&&b.amount(t)==0.f);
    assert(near(b.amount(t+55),.15625f));
    assert(near(b.amount(t+110),.5f));
    assert(near(b.amount(t+165),.84375f));
    assert(b.amount(t+220)==1.f&&!b.moving(t+220));
    // Ease against the original, unequal live/future coefficients. Both
    // native paths must get the same weight, and only X may be changed.
    for(unsigned step:{8u,16u,33u,40u,67u}){
        float prior=.495f;
        for(unsigned dt=0;dt<transitionMs;dt+=step){
            const auto cmd=packCommand(t+dt,Policy::Left,b.amount(t+dt));
            assert(commandFresh(cmd,t+dt+300)&&!commandFresh(cmd,t+dt+301));
            assert(commandPolicy(cmd)==Policy::Left);
            float w=commandAmount(cmd);
            float live[]={.495f,2.1f,.6f},future[]={.437f,3.8f,1.3f};
            float expected=coefficient(live[0],Policy::Left,w);
            float expectedFuture=coefficient(future[0],Policy::Left,w);
            assert(expected<=prior&&expected>=target);prior=expected;
            ScopedCoefficient sc;
            assert(sc.publish(live,Policy::Left,w)==(w>0.f));
            assert(near(live[0],expected));
            // No double-lerp on a virtual pivot nested in the producer scope.
            int calls=0;
            pivot(live,future,Policy::Left,[&](){
                assert(near(live[0],expected)&&near(future[0],expectedFuture));
                assert(live[1]==2.1f&&live[2]==.6f&&future[1]==3.8f&&future[2]==1.3f);
                ++calls;
            },w,&sc);
            assert(calls==1&&near(live[0],expected)&&future[0]==.437f);
            sc.restore();assert(live[0]==.495f&&future[0]==.437f);
        }
    }
    assert(commandAmount(packCommand(t,Policy::Left,1.f))==1.f);
    assert(commandAmount(packCommand(t,Policy::Passive,0.f))==0.f);
    assert(!commandFresh(0,t));
    b.select(t+300,false);
    float previous=target;
    for(unsigned dt=0;dt<=transitionMs;++dt){
        const auto cmd=packCommand(t+300+dt,Policy::Left,b.amount(t+300+dt));
        const float x=coefficient(.495f,commandPolicy(cmd),commandAmount(cmd));
        assert(x>=previous&&x<=.495f);
        previous=x;
    }
    assert(previous==.495f&&b.amount(t+520)==0.f);
    // Reversal before the animation finishes must start at the actual
    // interpolation amount, not teleport to either side.
    b.select(t+600,true);
    const auto mid=b.amount(t+690);
    b.select(t+690,false);
    assert(b.amount(t+690)==mid&&b.amount(t+700)<mid);
    b.settle(true);assert(b.amount(t+701)==1.f&&!b.moving(t+701));
    b.settle(false);assert(b.amount(t+702)==0.f&&!b.moving(t+702));
    // Native armed left and manual native input remain untouched;
    // a right-origin armed bridge blends only the modifier's correction.
    assert(coefficient(-.32f,Policy::EnterAim,.5f)==-.32f);
    assert(coefficient(-.32f,Policy::Passive,.5f)==-.32f);
    assert(near(coefficient(.495f,Policy::EnterAim,.5f),-.0005f));
    assert(coefficient(.495f,Policy::EnterAim,1.f)==target);
    // 2.5 endpoints, including exact identity with original coefficient.
    assert(coefficient(.495f,Policy::Left,0.f)==.495f);
    assert(coefficient(.495f,Policy::Left,1.f)==target);
    puts("PASS smoothstep 220 ms in both directions, 15-125Hz sampling, exact endpoints, interrupted reversal, atomic command, nested producer no double-lerp, native aim preserved");
}
int main(){
    testSmooth();
    // Both enclosing native callbacks call the producer before direct pivot.
    for(int path=0;path<2;++path){
        float local[]={.495f,2.1f,.6f},next[]={.495f,3.8f,1.3f};
        pivot(local,next,Policy::Left,[&](){assert(local[0]==target&&next[0]==target);});
        local[0]=.437f; // native producer publishes a fresh value
        ScopedCoefficient scope;
        assert(scope.publish(local,Policy::Left));
        assert(local[0]==target&&next[0]==.495f);
        assert(scope.hasOverride(local[0])&&scope.raw==.437f);
        // Both reads of the local value in the direct native calculation.
        assert(local[0]==target);assert(local[0]==target);
        scope.restore();
        assert(local[0]==.437f&&next[0]==.495f);
        assert(scope.publish(local,Policy::Left));
        local[0]=.12f; // superseding native write
        scope.restore();assert(local[0]==.12f);
    }
    inspectRebuild(.495f,Policy::Left,target,true);
    inspectRebuild(.495f,Policy::EnterAim,target,true);
    inspectRebuild(-.3f,Policy::EnterAim,-.3f,true);
    inspectRebuild(.495f,Policy::Passive,.495f,false);
    inspectRebuild(-.3f,Policy::Passive,-.3f,false);
    puts("PASS scoped producer -> direct pivot -> restore; both callbacks, live only, raw saved after recompute, later native writes preserved");
 DoubleClick c;
 assert(!c.tick(128,0,true));
 assert(!c.tick(0,20,true));
 assert(!c.tick(128,50,true));
 assert(!c.tick(128,80,true));
 c.tick(0,100,true);assert(c.tick(128,280,true));
 c.tick(0,300,true);assert(!c.tick(128,320,true));
 c.tick(0,400,true);assert(!c.tick(128,700,true));
 for(unsigned b:{132u,136u,192u,384u}){
  c.tick(0,800,true);assert(!c.tick(b,850,true));c.tick(0,900,true);
  assert(!c.tick(128,950,true));c.tick(0,1000,false);
 }
 FocusInputGate h;WheelGate w;
 assert(!h.tick(true,false,2000)); // LB does NOT own Focus controls
 assert(w.tick(true,true,false,2000));
 assert(!h.tick(true,false,2033)); // weapon wheel does NOT own Focus controls
 assert(w.tick(true,false,true,2033));
 assert(w.tick(true,false,false,2100)); // wheel-close controls grace period
 assert(!h.tick(true,false,2100));
 assert(cameraContext(false,false,true)); // wheel context can own gameplay
 assert(!w.tick(true,false,false,2213));
 assert(w.tick(true,true,false,2300));
 assert(!w.tick(false,true,true,2333)); // unsafe/other context has priority
 assert(!w.tick(true,false,false,2366));
 assert(h.tick(true,true,2390)); // actual Focus owns controls, not position
 assert(!h.tick(true,false,2570));
 // LB chord never turns into a double-click R3 gesture.
 DoubleClick wc;
 wc.tick(0,3000,true);
 assert(!wc.tick(0x180,3033,false));
 assert(!wc.tick(0,3066,false));
 assert(!wc.tick(0x80,3100,false));
 puts("PASS LB press, wheel hold, close grace, unsafe context, true Focus and R3 control separation");
 // Free-focus targeting may appear during unarmed LT, and can linger on release.
 FocusGate g;FocusInputGate zoom;Aim a;
 for(unsigned i=0;i<60;++i){
   const bool held=i>=5&&i<45,free=i>=6&&i<50;
   assert(!zoom.tick(true,g.tick(free,held,false),3000+i*33));
   auto r=a.tick(3000+i*33,true,false,false,held,false,.495f);
   assert(r.policy==Policy::Left&&!r.request);
   inspect(.4f,.495f,r.policy,target,target);
 }
 assert(g.tick(true,false,true));
 assert(g.tick(true,true,false)); // genuine dual-stick Focus retains input ownership
 assert(!g.tick(false,false,false));
 assert(!g.tick(true,false,false)); // ambiguous flag must not latch Focus inputs
 assert(!g.tick(true,true,false)); // ordinary zoom recovered when LT is visible
 assert(!g.tick(false,false,false));
 // The previously untested integration: free-focus may precede LT.
 FocusGate entry;FocusInputGate hand;
 assert(!hand.tick(true,entry.tick(true,false,false),5000));
 assert(!hand.tick(true,entry.tick(true,true,false),5033));
 assert(!hand.tick(true,entry.tick(true,true,false),5066));
 assert(!hand.tick(true,entry.tick(true,false,false),5099));
 assert(hand.tick(true,entry.tick(true,false,true),5200));
 assert(hand.tick(true,entry.tick(true,false,false),5233));
 assert(!hand.tick(true,entry.tick(false,false,false),5413));
 // Full Focus sequence, including one-frame changes of the native
 // flags, lengthy focus, and the 180ms input grace after deactivation.
 // The same camera decision and handoff command are used by the DLL.
 FocusGate fg;FocusInputGate fi;ShoulderBlend fb;DoubleClick fc;
 TargetBridge targetDuringFocus;
 fb.settle(true);
 auto frame=[&](Time ms,bool eligible,bool dual,bool ability,bool free,
                bool lt,bool gameplay,bool hint,bool wheel,bool expectedInput,
                bool expectedValid,bool armed=false){
    if(!eligible)fg={};
    bool focus=eligible&&fg.tick(free,lt,dual,ability);
    bool focusInput=fi.tick(eligible,focus,ms);
    bool locked=targetDuringFocus.tick(eligible&&!focusInput,lt,false,free,hint,!armed);
    auto decision=cameraDecision(eligible,gameplay,hint,locked,wheel,focusInput);
    assert(focusInput==expectedInput&&decision.valid==expectedValid);
    assert(decision.controlsOwned==(wheel||expectedInput));
    assert(!fc.tick(dual?0xc0:0,ms,decision.valid&&!decision.controlsOwned));
    if(!decision.valid)return;
    if(decision.controlsOwned){
      auto c=handoffCommand(ms,true,fb.moving(ms),armed,fb.amount(ms));
      assert(commandFresh(c,ms));
      assert(commandPolicy(c)==(armed?Policy::EnterAim:Policy::Left));
      assert(commandAmount(c)==1.f);
      inspect(.495f,.437f,commandPolicy(c),target,target);
      if(armed)inspect(-.3f,.495f,commandPolicy(c),-.3f,target);
      assert(!targetDuringFocus.retained||!focusInput);
    }else{
      assert(!focusInput);
    }
 };
 frame(10000,true,false,false,false,false,true,false,false,false,true);
 // The actual chord can precede both native flags, even while the old
 // gameplay flag disappears or a hint is presented.
 frame(10033,true,true,false,false,false,false,true,false,true,true);
 frame(10066,true,false,true,false,false,false,false,false,true,true);
 frame(10099,true,false,true,true,true,false,true,false,true,true,true);
 frame(12000,true,false,true,false,false,false,true,false,true,true);
 // Native special-ability flag active without the chord (keyboard).
 frame(12100,true,false,true,true,false,true,false,false,true,true);
 frame(12133,true,false,false,true,false,false,true,false,true,true);
 frame(12166,true,false,false,false,false,false,true,false,true,true);
 frame(12312,true,false,false,false,false,true,false,false,true,true);
 frame(12313,true,false,false,false,false,true,false,false,false,true);
 // Unsafe contexts remain excluded even if Focus or the wheel was active.
 frame(12400,true,false,true,false,false,false,true,true,true,true);
 frame(12433,false,false,true,true,true,false,true,true,false,false);
 frame(12466,true,false,false,false,false,true,false,false,false,true);
 // No camera correction on the default right, and interpolation is still
 // 220ms; entering Focus mid-transition must not snap to either endpoint.
 assert(handoffCommand(13000,false,false,false,0.f)==0);
 fb.settle(false);fb.select(13000,true);
 auto middle=handoffCommand(13110,true,true,false,fb.amount(13110));
 assert(std::fabs(commandAmount(middle)-.5f)<.001f);
 assert(commandAmount(handoffCommand(13220,true,false,false,fb.amount(13220)))==1.f);
 fb.select(13300,false);
 assert(std::fabs(commandAmount(handoffCommand(13410,false,true,false,fb.amount(13410)))-.5f)<.001f);
 assert(handoffCommand(13520,false,false,false,fb.amount(13520))==0);
 assert(!cameraDecision(false,true,false,true,true,true).valid);
 assert(!cameraDecision(true,false,true,false,false,false).valid); // unrelated hint
 puts("PASS Focus entry/hold/exit, native ability without chord, soft rendering/hint transitions, no synthetic input handoff, right untouched, hard exclusions, smoothstep retained");
 // NPC target lock: the engine may raise hint or change rendering
 // state during LT. Neither may drop the left pivot on a confirmed target.
 TargetBridge lock;
 assert(!lock.tick(true,false,false,false,true,true));
 assert(!cameraContext(true,true,false)); // unrelated hint
 assert(!lock.tick(true,true,false,false,false,true)); // regular unarmed zoom
 assert(lock.tick(true,true,false,false,true,true)); // hint precedes target flag
 assert(cameraContext(false,true,true)); // blend temporarily not ordinary gameplay
 assert(lock.tick(true,true,true,true,true,true));
 assert(lock.tick(true,true,false,false,true,true)); // transient loss of native target flag
 assert(lock.tick(true,false,true,true,true,true)); // lock lingers after release
 assert(lock.tick(true,false,false,false,true,true)); // hint outlives native target during return
 assert(!lock.tick(true,false,false,false,false,true));
 assert(cameraContext(true,false,false)); // ordinary gameplay resumed
 assert(!cameraContext(false,false,false));
 assert(!lock.tick(false,true,true,true,true,true)); // Focus target reset / phone / menu / cutscene etc.
 assert(!lock.retained&&!lock.previousZoom);
 assert(lock.tick(true,true,true,false,true,false)); // armed lock
 assert(!lock.tick(false,true,true,true,true,false)); // hard gate wins
 assert(!lock.tick(true,true,false,false,true,false)); // armed hint alone insufficient
 // The resulting unarmed lock must maintain the same -49.6 cm endpoints
 // even across arbitrary right-sided native blend samples.
 lock={};Aim npc;
 for(int i=0;i<60;++i){
  bool lt=i<45, target=i>=10&&i<50, hint=i>=9&&i<50;
  bool bridge=lock.tick(true,lt,target,target,hint,true);
  bool gameplay=!hint;
  assert(cameraContext(gameplay,hint,bridge));
  auto r=npc.tick(7000+i*33,true,false,false,lt,false,.495f);
  assert(!r.request&&r.policy==Policy::Left);
  inspect(.495f,.4147f,r.policy,shoulder::target,shoulder::target);
 }
 puts("PASS target-on-person enter / lock / transient flags / release, soft hint/gameplay exceptions, hard exclusion priority, native left pivot maintained");
 // New armed entry begins on LT, before IS_AIM_CAM_ACTIVE becomes true.
 assert(aimCandidate(false,true,true));
 assert(!aimCandidate(false,false,true));
 assert(!aimCandidate(false,true,false));
 assert(aimCandidate(true,false,false));
 Aim early;
 auto earlyResult=early.tick(6000,true,false,aimCandidate(false,true,true),true,false,.4015f);
 assert(earlyResult.request&&earlyResult.policy==Policy::EnterAim);
 assert(!early.tick(6033,true,false,aimCandidate(true,true,true),true,false,.4015f).request);
 assert(early.tick(6066,true,false,true,true,false,-.495f).policy==Policy::EnterAim);
 assert(!early.tick(6100,true,false,true,true,false,-.495f).request);
 assert(early.tick(6150,true,false,false,false,false,.4015f).policy==Policy::Left);
 // No weapon: candidate is gated off by IS_PED_ARMED as in the actual loop.
 Aim unarmed;
 assert(unarmed.tick(6200,true,false,aimCandidate(false,true,true)&&false,true,false,.4015f).policy==Policy::Left);
 assert(compatibleRig(0x65b60b0,false));
 assert(compatibleRig(0x63d96d0,true)&&!compatibleRig(0x63d96d0,false));
 assert(!compatibleRig(0x65b5f10,true)); // first-person rig not touched
 assert(!compatibleRig(0,true));
 // Armed entry, native toggle, source/target blend and release.
 a={};
 assert(a.tick(0,true,false,false,true,false,.495f).policy==Policy::Left);
 auto r=a.tick(50,true,false,true,true,false,.495f);
 assert(r.request&&r.policy==Policy::EnterAim);
 inspect(.495f,.4f,r.policy,target,target);
 assert(!a.tick(100,true,false,true,true,false,.3f).request);
 r=a.tick(300,true,false,true,true,false,-.495f);
 assert(r.policy==Policy::EnterAim&&!r.request);
 // Regression: a negative CURRENT endpoint no longer leaves NEXT on right.
 inspect(-.495f,.495f,r.policy,-.495f,target);
 inspect(.495f,-.2f,r.policy,target,-.2f);
 inspect(-.495f,-.2f,r.policy,-.495f,-.2f);
 r=a.tick(350,true,false,true,true,false,.495f);
 assert(r.policy==Policy::EnterAim&&!r.request); // blend changed rig, don't flash right
 assert(a.tick(400,true,false,false,false,false,.495f).policy==Policy::Left);
 assert(a.tick(450,true,false,true,true,false,.495f).request); // rearm each new aim
 assert(a.tick(500,false,true,true,true,false,-.495f).request);
 a={};assert(!a.tick(50,true,false,true,true,true,.495f).request);
 a={};assert(a.tick(50,true,false,true,true,false,.495f).request);
 assert(!a.tick(100,true,false,true,true,false,.495f).request);
 assert(a.tick(900,true,false,true,true,false,.495f).request);
 r=a.tick(1600,true,false,true,true,false,.495f);
 assert(r.timeout&&r.policy==Policy::EnterAim&&!r.request);
 assert(a.tick(1800,true,false,true,true,false,.495f).policy==Policy::EnterAim);
 // Normal right shoulder and existing manual native shoulder remain untouched.
 a={};assert(a.tick(100,false,false,true,true,false,.495f).policy==Policy::Passive);
 inspect(.495f,.4f,Policy::Passive,.495f,.4f);
 int count=0;float x;
 while(scanf("%f",&x)==1){
   inspect(x,x+.01f,Policy::Left,target,target);
   inspect(x,x+.01f,Policy::Passive,x,x+.01f);
   inspectRebuild(x,Policy::Left,target,true);
   inspectRebuild(x,Policy::Passive,x,false);
   ++count;
 }
 printf("PASS %d synthetic lateral samples and regression cases: unarmed LT/release; real Focus; armed native entry/confirmation/timeout; both blend endpoints; pre-LT Focus classification; early armed entry; base/derived whitelist; unchanged right and controls\n",count);
}
