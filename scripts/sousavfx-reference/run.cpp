// stdin: "t phase bass tuba drum bassloop playing drumloop solo stutter newsong" per line at a fixed step; stdout: every outport change as rows at 260 Hz
#include "RNBO.h"
#include <map>
#include <vector>
#include <cstdio>
#include <cmath>
#include <string>
using namespace RNBO;
static std::map<unsigned,int> idx; static double v[18]; 
static const char* names[18]={"brightness","radius","divisionsHi","divisionsLo","width","curve","rotation","fadeIn","fadeOut","peakPosition","pattern","gradientOffset","maskType","hueBase","hueSpan","volume","volumeSwing","saturation"};
struct H: EventHandler { void eventsAvailable() override {} void handleMessageEvent(const MessageEvent& e) override { auto i=idx.find(e.getTag()); if(i!=idx.end()&&e.getType()==MessageEvent::Number) v[i->second]=e.getNumValue(); } void go(){drainEvents();} };
int main(int c,char**a){
  CoreObject o; H h; auto pi=o.createParameterInterface(ParameterEventInterface::SingleProducer,&h);
  o.prepareToProcess(48000,64,true);
  for(int i=0;i<18;i++) idx[TAG(names[i])]=i;
  double t,x[10]; int last[6]; for(auto&l:last)l=-1; const int cc[6]={67,69,71,75,77,79}; double prev[4]={0,0,0,0};
  std::vector<double> in[6]; for(auto&b:in)b.assign(64,0); double* insA[6]; double** ins=insA; for(int i=0;i<6;i++)ins[i]=in[i].data();
  long n=0; double next=0; bool first=true;
  while(scanf("%lf",&t)==1){ for(auto&y:x) if(scanf("%lf",&y)!=1) return 1;
    int m[6]={(int)x[4],(int)x[5],(int)x[6],(int)x[7],(int)x[8],(int)x[9]};
    if(n>48000/2) for(int i=0;i<6;i++) if(m[i]!=last[i]){ uint8_t b[3]={0xB0,(uint8_t)cc[i],(uint8_t)m[i]}; o.scheduleEvent(MidiEvent(RNBOTimeNow,0,b,3)); last[i]=m[i]; }
    while(n/48000.0<t){ 
      for(int s=0;s<64;s++){ double f=(s+1)/64.0; double d=x[0]-prev[0]; if(d<-0.5)d+=1; double p=prev[0]+d*f; p-=std::floor(p); in[0][s]=in[1][s]=p; in[3][s]=prev[1]+(x[1]-prev[1])*f; in[4][s]=prev[2]+(x[2]-prev[2])*f; double e=x[3]; in[5][s]=e<=0?0:std::pow(10,(-44+37*e)/20); }
      for(int i=0;i<3;i++)prev[i]=x[i];
      o.process((SampleValue**)ins,6,(SampleValue**)nullptr,0,64,nullptr,nullptr); h.go(); n+=64;
      while(next<n/48000.0){ printf("%.4f",next); for(double y:v) printf(",%g",y); puts(""); next+=1/260.0; } }
  } }
