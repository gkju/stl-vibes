import sys
# CMUdict as a lexicon transducer: phones in, word out, with disambiguation symbols.
d,o=sys.argv[1:]; phones={"<eps>":0}; words={"<eps>":0}; seen={}; st=1
pid=lambda t,k:t.setdefault(k,len(t))
with open(o+"/lex.txt","w") as f:
    for l in open(d,encoding="latin-1"):
        p=l.split("#")[0].split()
        if len(p)<2: continue
        w=p[0].split("(")[0]; ph=tuple(p[1:]); n=seen[ph]=seen.get(ph,0)+1; seq=list(ph)+["#%d"%n]; s=0
        for i,x in enumerate(seq):
            t=0 if i==len(seq)-1 else st
            if t: st+=1
            f.write(f"{s} {t} {pid(phones,x)} {pid(words,w) if i==0 else 0}\n"); s=t
    f.write("0\n")
print(st,len(phones),len(words))
