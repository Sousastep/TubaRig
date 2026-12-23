import math,sys
# idle 60 s first, then 40 s songs: drums 6 s, bass 12 s, solo 12 s, drum loop finishes at 32 (new song), 8 s of drums again
L=float(sys.argv[1]); st=1/750; n=int(L/st)
for i in range(n):
    t=(i+1)*st; ph=(t/2)%1; dl=bl=play=new=0; d=b=u=0.0
    if t>70:
        s=(t-70)%40
        if s<6: dl=1; d=.3+.6*(.5-.5*math.cos(math.pi*s)) if s>.5 else 0
        elif s<18: dl=2; bl=1; play=1; b=.5-.5*math.cos(2*math.pi*s*.5); d=.3
        elif s<30: dl=2; bl=2; play=1 if s>18.5 else 0; u=(.5-.5*math.cos(2*math.pi*s*.5)); d=.3
        elif s<32: dl=3
        else: new=1 if s<32.1 else 0
    print("%.5f %.6f %.4f %.4f %.4f %d %d %d %d %d %d"%(t,ph,b,u,d,bl,play,dl,0,0,new))
