"""Draws the plots of this folder from its CSV files. Needs matplotlib."""
import collections
import csv
import math
import os
import statistics as st

import matplotlib as mp
mp.use("Agg"); import matplotlib.pyplot as plt
from matplotlib.patches import FancyBboxPatch
from matplotlib.ticker import FixedLocator,FuncFormatter,NullLocator
from matplotlib.colors import LinearSegmentedColormap
B,O,A,INK,SEC,GRID="#257de0","#f47230","#00b894","#191919","#666666","#e6e6e6"
mp.rcParams.update({"font.family":"DejaVu Sans","font.size":10,"axes.edgecolor":GRID,"axes.labelcolor":SEC,"xtick.color":SEC,"ytick.color":SEC,"text.color":INK,"axes.spines.top":False,"axes.spines.right":False,"axes.grid":True,"grid.color":GRID,"grid.linewidth":.8,"axes.axisbelow":True,"svg.hashsalt":"stl-vibes","svg.fonttype":"path","xtick.major.size":0,"ytick.major.size":0,"lines.linewidth":2,"lines.solid_capstyle":"round","lines.solid_joinstyle":"round"})
def title(f,t,sub,y=.97):
    f.text(.012,y,t,fontsize=13.5,weight="bold",va="top"); f.text(.012,y-.42/f.get_figheight(),sub,fontsize=9.5,color=SEC,va="top",linespacing=1.4)
def save(f,n):
    f.savefig(f"{n}.svg",metadata={"Date":None})
    if os.environ.get("PNG"): f.savefig(os.path.join(os.environ["PNG"],n+".png"),dpi=200)
    plt.close(f)
times=lambda v,_=None:f"{v:g}×"
d=collections.defaultdict(list)
for x in csv.DictReader(open("sweep.csv")): d[x["type"],x["shape"],int(x["keys"]),x["chosen_for"],x["operation"]].append(float(x["median"]))
m={k:st.median(v) for k,v in d.items()}
def speed(t,s,n,o,rec=None): return min(m["fast",s,n,s,o],m["vibes",s,n,s,o])/m[t,s,n,rec or s,o]

# Whole programs: run, version, seconds without perf; and counters from other runs.
runs=collections.defaultdict(list)
for x in csv.DictReader(open("programs.csv")):
    if x["seconds"]: runs[x["program"],x["version"]].append(float(x["seconds"]))
PROGRAMS=("bedtools intersect","SymEngine series","GEOS iterated buffer","Gmsh eddyblade","Ninja dry run")

# 0. Whole programs.
q=lambda v,x:sorted(v)[int(x*(len(v)-1))]
f,ax=plt.subplots(figsize=(8.4,5.1)); f.subplots_adjust(left=.2,right=.95,top=.77,bottom=.1)
title(f,"Only bedtools gains much from a fitted type","Speed of the whole program relative to std: the median run, and a line from the slowest to the fastest quarter\nof the runs. For GEOS and Gmsh the tool offers no fitted type.")
for i,p in enumerate(PROGRAMS):
    base=st.median(runs[p,"std"]); print(f"| {p} | {base*1000:.0f} ms |",end="")
    for j,v in enumerate(("vibes","fast","fitted")):
        t=runs[p,v]
        if not t: print(" – |"); continue
        y=i+(j-1)*.26; s=base/st.median(t); lo,hi=base/q(t,.75),base/q(t,.25)
        ax.plot([lo,hi],[y,y],color=(O,"#6a4ce2",A)[j],lw=2); ax.plot([s],[y],"o",ms=9,color=(O,"#6a4ce2",A)[j],mec="white",mew=1.5,label=("vibes::set or map","fastset or fastmap","Fitted type")[j] if i==0 else None)
        ax.text(max(hi,s)+.008,y,f"{s:.2f}×",va="center",fontsize=9); print(f" {s:.3f} [{lo:.3f} {hi:.3f}] |",end="\n" if j==2 else "")
ax.axvline(1,color=SEC,lw=1.5,ls=(0,(6,4)),zorder=1); ax.set_yticks(range(5),PROGRAMS,color=INK); ax.set_ylim(4.6,-.6); ax.grid(axis="y",visible=False); ax.set_xlim(.95,1.5); ax.xaxis.set_major_formatter(FuncFormatter(times)); ax.legend(frameon=False,loc="lower right",fontsize=9)
save(f,"real-programs")

# 1. What is left to save.
cost=collections.defaultdict(dict)
for x in csv.DictReader(open("replays.csv")): cost[x["program"],x["container"],int(x["calls"])].setdefault(x["type"],[]).append(float(x["ns"]))
share=collections.defaultdict(lambda:[0,0,0])
for (p,c,calls),types in cost.items():
    m1={k:st.median(v) for k,v in types.items()}; tree=min(m1["vibes"],m1["fast"])
    for i,x in enumerate((m1["std"],tree,min(m1.values()))): share[p][i]+=100*calls*x/1e9/st.median(runs[p,"std"])
P=[(p,share[p]) for p in PROGRAMS]; print({p:[round(x,1) for x in v] for p,v in P})
f,ax=plt.subplots(figsize=(8.4,5.1)); f.subplots_adjust(left=.2,right=.95,top=.77,bottom=.1)
title(f,"Outside bedtools, the plain tree already saves most of it","Estimated time in the swapped containers, as a share of the original program's run time: recorded calls times\nthe time of a call in a replay. A fitted type can only save part of the orange bar.")
for i,(p,v) in enumerate(P):
    for j,(x,c) in enumerate(zip(v,(B,O,A))):
        ax.barh(i+(j-1)*.26,x,height=.235,color=c,label=("std::set or map","vibes::set or map","Best fitted type, or the tree if none is faster")[j] if i==0 else None)
        ax.text(x+.25,i+(j-1)*.26,f"{x:.1f}%",va="center",fontsize=9)
ax.set_yticks(range(len(P)),[p for p,_ in P],color=INK); ax.invert_yaxis(); ax.grid(axis="y",visible=False); ax.set_xlim(0,22); ax.xaxis.set_major_formatter(FuncFormatter(lambda v,_:f"{v:g}%"))
ax.legend(frameon=False,loc="lower right",fontsize=9); save(f,"what-is-left")

# 2. Shapes of the keys.
f,axs=plt.subplots(2,3,figsize=(9.2,6.2),sharex=True,sharey=True); f.subplots_adjust(left=.07,right=.98,top=.79,bottom=.12,hspace=.42,wspace=.12)
title(f,"Two of the five programs have nearly uniform keys","Share of the keys below a position between the least and the greatest key of the busiest container.\nA straight diagonal is uniform. A step is a cluster.")
T=[("bed","bins","bedtools: bins of the genome"),("sym","exponents","SymEngine: exponents"),("geos","nodes","GEOS: addresses of nodes"),("gmsh","elements","Gmsh: element numbers"),("ninja","wanted","Ninja: wanted edges"),("ninja","running","Ninja: running edges")]
for a,(t,s,n) in zip(axs.flat,T):
    r=[x for x in csv.DictReader(open("keys.csv")) if x["container"]==s]; y=[int(x["quantile"])/4 for x in r]
    a.plot([100*float(x["new_keys"]) for x in r],y,color=B,label="New keys"); a.plot([100*float(x["all_calls"]) for x in r],y,color=O,label="Keys of all calls",linestyle=(0,(4,2)))
    a.set_title(n,fontsize=10,loc="left",color=INK); a.set_xlim(-2,102); a.set_ylim(-2,102)
    for z in(a.xaxis,a.yaxis): z.set_major_locator(FixedLocator([0,50,100])); z.set_major_formatter(FuncFormatter(lambda v,_:f"{v:g}%"))
f.legend(*axs[0,0].get_legend_handles_labels(),frameon=False,fontsize=9,ncol=2,loc="lower right"); f.text(.3,.02,"Position between the least and the greatest key",ha="center",color=SEC); save(f,"real-keys")

# 3. Size.
N=(16,64,256,1024,4096,16384,65536); K=[("dense","dense","Dense numbers, dense<>",A),("uniform","uniform","Uniform, uniform<>",B),("bell","quantiles","Bell curve, quantiles<>",O),("clustered","uniform","Clusters, uniform<>","#6a4ce2")]
f,axs=plt.subplots(1,2,figsize=(9.2,4.7),sharey=True); f.subplots_adjust(left=.07,right=.98,top=.74,bottom=.2,wspace=.08)
title(f,"Dense keys pay off at once, a bell curve needs thousands","Speed against the faster of our two trees, 32-bit keys. Below 1× the tree is faster.")
def axis(a,lo,hi,ticks):
    a.set_yscale("log"); a.set_ylim(lo,hi); a.yaxis.set_major_locator(FixedLocator(ticks)); a.yaxis.set_minor_locator(NullLocator()); a.yaxis.set_major_formatter(FuncFormatter(times)); a.axhline(1,color=SEC,lw=1.5,ls=(0,(6,4)),zorder=1)
for a,(o,n) in zip(axs,(("find_hit","Find a key"),("insert","Insert into an empty set"))):
    axis(a,.13,20,(.25,.5,1,2,4,8,16)); a.set_xscale("log",base=2); a.xaxis.set_major_locator(FixedLocator(N)); a.xaxis.set_major_formatter(FuncFormatter(lambda v,_:f"{int(v):,}" if v<1e4 else f"{v/1024:.0f}K")); a.set_title(n,fontsize=10,loc="left",color=INK); a.set_xlabel("Keys in the set")
    for s,t,l,c in K: a.plot(N,[speed(t,s,x,o) for x in N],color=c,marker="o",ms=6,mec="white",mew=1.2,label=l)
f.legend(*axs[0].get_legend_handles_labels(),frameon=False,ncol=4,loc="lower center",fontsize=9); save(f,"size")

# 4. Misfits.
X=(0,5,10,15,20,25,30,35,40,50,60,70,80,90,100)
f,axs=plt.subplots(1,2,figsize=(9.2,4.7),sharey=True); f.subplots_adjust(left=.07,right=.98,top=.74,bottom=.2,wspace=.08)
title(f,"One stray key in ten halves the gain","Speed against the faster tree with 65,536 keys, when a part of them is not uniform but in random clusters.\nFrom 35% on, the set gives up and becomes a tree with one more check.")
for a,(o,n) in zip(axs,(("find_hit","Find a key"),("replace","Erase the oldest key, insert a new one"))):
    axis(a,.4,10,(.5,1,2,4,8)); a.set_title(n,fontsize=10,loc="left",color=INK); a.set_xlabel("Share of the keys in clusters"); a.xaxis.set_major_formatter(FuncFormatter(lambda v,_:f"{v:g}%"))
    for t,c in(("uniform",B),("quantiles",O)): a.plot(X,[speed(t,f"mix{x}",65536,o) for x in X],color=c,marker="o",ms=6,mec="white",mew=1.2,label=t+"<>")
f.legend(*axs[0].get_legend_handles_labels(),frameon=False,ncol=2,loc="lower center",fontsize=9); save(f,"misfit")

# 5. Wrong profile.
S=[("uniform","Uniform"),("bell","Bell curve"),("dense","Dense"),("clustered","Clusters"),("drifting","Drifting")]
R=[("uniform_fit","uniform","Recorded uniform keys, fixed numbers"),("uniform","","uniform<>, finds its own numbers"),("quantiles_fit","bell","Recorded a bell curve, fixed numbers"),("quantiles","","quantiles<>, finds its own numbers"),("dense_fit","dense","Recorded dense keys, fixed numbers"),("dense","","dense<>, finds its own numbers")]
OPS=("find_hit","find_waiting","insert","replace","lower_bound")
cm=LinearSegmentedColormap.from_list("d",["#c23637","#ec4647","#f6a9a9","#efefef","#b6d5f8","#257de0","#0f4a96"])
f,ax=plt.subplots(figsize=(9.2,4.6)); f.subplots_adjust(left=.36,right=.98,top=.73,bottom=.04)
title(f,"A wrong profile costs up to a quarter, a right one wins much more","Speed against the faster tree when the keys turn out to be of another shape. Geometric mean of finding,\nfinding in a chain, inserting, replacing and lower_bound, with 65,536 keys. Walking is not included.")
G={}
for i,(t,rec,l) in enumerate(R):
    for j,(s,_) in enumerate(S):
        g=math.exp(sum(math.log(speed(t,s,65536,o,rec or s)) for o in OPS)/5); G[t,s]=g; x=max(-1,min(1,math.log2(g)/2)); c=cm((x+1)/2)
        ax.add_patch(FancyBboxPatch((j+.02,i+.03),.96,.94,boxstyle="round,pad=0,rounding_size=.05",color=c,lw=0)); lum=.3*c[0]+.59*c[1]+.11*c[2]
        ax.text(j+.5,i+.5,f"{g:.2f}×" if g<9.95 else f"{g:.0f}×",ha="center",va="center",color="white" if lum<.55 else INK,fontsize=10.5)
ax.set_xlim(0,5); ax.set_ylim(6,0); ax.set_xticks([j+.5 for j in range(5)],[x for _,x in S],color=INK); ax.xaxis.tick_top(); ax.set_yticks([i+.5 for i in range(6)],[x for *_,x in R],color=INK); ax.grid(False); [s.set_visible(False) for s in ax.spines.values()]
save(f,"wrong-profile")
