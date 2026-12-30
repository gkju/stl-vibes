# A bigram word grammar over the lexicon's words, from the start of enwik8.
import sys,re,math,collections
d,t,o=sys.argv[1:]; words={}
for l in open(d,encoding="latin-1"):
    p=l.split("#")[0].split()
    if len(p)>1: words.setdefault(p[0].split("(")[0],len(words)+1)
txt=[words[w] for w in re.findall(r"[a-z']+",open(t,encoding="utf-8",errors="ignore").read(10_000_000).lower()) if w in words]
bi=collections.Counter(zip(txt,txt[1:])); un=collections.Counter(txt); st={}
s=lambda w:st.setdefault(w,len(st)+1)
with open(o+"/gram.txt","w") as f:
    for w,c in sorted(un.items()): f.write(f"0 {s(w)} {w} {w} {-math.log(c/len(txt)):.5f}\n")
    for (a,b),c in sorted(bi.items()): f.write(f"{s(a)} {s(b)} {b} {b} {-math.log(c/un[a]):.5f}\n")
    for w in un: f.write(f"{s(w)} 0 0 0 2.3\n")
    for w in un: f.write(f"{s(w)}\n")
print(len(un),len(bi))
