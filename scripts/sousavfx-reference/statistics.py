import csv,sys,collections as C
R=[list(map(float,r)) for r in csv.reader(open(sys.argv[1]))]
t0=float(sys.argv[2]) if len(sys.argv)>2 else 70
N="bri rad dH dL wid cur rot fi fo pk pat gr mask hue span vol sw sat".split(); I={n:i+1 for i,n in enumerate(N)}
def at(t): return R[min(len(R)-1,int(t*260))]
def rate(k,a,b):  # turns per bar
    s=0; p=at(a)[I[k]]
    for i in range(int(a*260),int(b*260)):
        q=R[i][I[k]]; d=(q-p+128)%256-128; s+=d; p=q
    return s/256/(b-a)*2
out=C.defaultdict(list); prev=None
T=R[-1][0]; k=0
while t0+k*40+40<=T:
    b=t0+k*40
    for nm,o,e in(('drum',1.5,5.8),('bass',7.5,17.5),('solo',19.5,29.5)):
        seg=R[int((b+o)*260):int((b+e)*260)]
        rng={n:(min(r[I[n]] for r in seg),max(r[I[n]] for r in seg)) for n in N}
        div=[r[I['dH']]+r[I['dL']]/256 for r in seg]
        look='rad' if rng['rad'][0]<200 and 1 else 'bri' if rng['bri'][0]<150 else 'cur' if rng['cur'][1]-rng['cur'][0]>3 else 'wid'
        out[nm].append(dict(look=look,rng=rng,rot=round(rate('rot',b+o,b+e),3),gr=round(rate('gr',b+o,b+e),3),div=(div[0],div[-1]),pat=seg[-1][I['pat']],fi=seg[-1][I['fi']],fo=seg[-1][I['fo']],pk=seg[-1][I['pk']],mask=seg[-1][I['mask']],pal=[seg[-1][I[x]] for x in('hue','span','vol','sw','sat')]))
    k+=1
print(k,'songs')
allv=[x for v in out.values() for x in v]
for nm,v in out.items(): print(nm,'looks',C.Counter(x['look'] for x in v),'patterns',sorted(C.Counter(x['pat'] for x in v).items()))
print('rot',sorted(C.Counter(round(x['rot'],2) for x in allv).items()))
print('gr',sorted(C.Counter(round(x['gr'],2) for x in allv).items()))
print('fades both>0',sum(x['fi']>1 and x['fo']>1 for x in allv),'max',max(x['fi'] for x in allv),max(x['fo'] for x in allv),'both0',sum(x['fi']<=1 and x['fo']<=1 for x in allv),'of',len(allv))
print('peak',min(x['pk'] for x in allv),max(x['pk'] for x in allv))
for l in('rad','wid','cur','bri'):
    v=[x for x in allv if x['look']==l]
    if not v: continue
    print(l,len(v),{n:(min(x['rng'][n][0] for x in v),max(x['rng'][n][1] for x in v)) for n in('bri','rad','wid','cur')},'drifting',sum(abs(x['div'][1]-x['div'][0])>.02 for x in v),'div',min(x['div'][0] for x in v),max(x['div'][0] for x in v),'drift/bar',sorted(round((x['div'][1]-x['div'][0])/5,2) for x in v if abs(x['div'][1]-x['div'][0])>.02)[:12])
print('mask by song',[int(x['mask']) for x in out['bass']][:12])
for i,n in enumerate(('hue','span','vol','sw','sat')): print(n,min(x['pal'][i] for x in allv),max(x['pal'][i] for x in allv))
p=None;agree=C.Counter()
for a,b,c in zip(out['drum'],out['bass'],out['solo']):
    for x in(a,b,c):
        if p is not None and abs(x['div'][1]-x['div'][0])<.02: agree[(x['div'][0]>p, x['rot']>0)]+=1
        p=x['div'][1]
print('(divisions went up, turns forward)',dict(agree))
print('curve rest',C.Counter(x['rng']['cur'][0] for x in allv if x['look']!='cur').most_common(9))
print('curve divs',sorted(C.Counter(round(x['div'][0]) for x in allv if x['look']=='cur').items()))
print('drums/bass wid drift rates (steps per bar)',sorted(C.Counter(round((x['div'][1]-x['div'][0])/(5 if nm!='drum' else 2.15),2) for nm,v in out.items() for x in v if x['look']=='wid').items()))
