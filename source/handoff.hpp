#pragma once
struct FocusInputGate {
 unsigned long long until=0;
 bool tick(bool eligible,bool focus,unsigned long long now){
  // The game owns Focus controls, including the entry/exit grace period.
  // Never use this gate to disable the selected shoulder's camera correction.
  if(!eligible){until=0;return false;}
  if(focus)until=now+180;
  return now<until;
 }
};
struct WheelGate {
 unsigned long long until=0;
 bool tick(bool inView,bool lb,bool wheel,unsigned long long now){
  if(!inView){until=0;return false;}
  if(lb||wheel)until=now+180;
  return now<until;
 }
};
