import subprocess, sys, re, os
exe, sysdir = sys.argv[1], sys.argv[2]
out = subprocess.run(["objdump","-p",exe],capture_output=True,text=True).stdout
imps, cur = {}, None
for l in out.splitlines():
    m = re.match(r"\s*DLL Name: (\S+)", l)
    if m: cur = m.group(1).upper(); imps[cur]=[]; continue
    m = re.match(r"\s+[0-9a-f]+\s+([0-9a-f]+)\s+(\S+)$", l)
    if cur and m: imps[cur].append(m.group(2))
    if l.startswith("There is an export"): cur=None
bad=0
for dll, fns in imps.items():
    p = os.path.join(sysdir, dll)
    if not os.path.exists(p): print(dll, "(no comprobada)", len(fns)); continue
    ex = subprocess.run(["objdump","-p",p],capture_output=True,text=True).stdout
    names=set(re.findall(r"\]\s+(\S+)$", ex, re.M))
    miss=[f for f in fns if f not in names]
    print(dll, len(fns), "importadas, faltan:", miss); bad+=len(miss)
sys.exit(1 if bad else 0)
