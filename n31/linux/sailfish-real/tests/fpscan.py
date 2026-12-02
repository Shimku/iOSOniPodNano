#!/usr/bin/env python3
# fpscan.py DIR... : for each ARM ELF, report build attributes and count
# instructions that need NEON or VFP registers d16-d31 (not on the nano's
# Cortex-A5 VFPv4-D16 without NEON).
import sys,os,re,subprocess,shutil
# the ARM GNU toolchain's readelf and objdump: on PATH (source ~/nano7/env.sh), or ARM_TC=PREFIX
TC=os.environ.get('ARM_TC') or (shutil.which('arm-none-eabi-readelf') or '/workspace/tools/arm-gnu-toolchain-14.2.rel1-x86_64-arm-none-eabi/bin/arm-none-eabi-readelf')[:-len('readelf')]
hi=re.compile(r'\bd(1[6-9]|2[0-9]|3[01])\b')
q=re.compile(r'\bq([0-9]|1[0-5])\b')
neonop=re.compile(r'^\s*v(ld[1-4]|st[1-4]|add\.i|sub\.i|mul\.i|and|orr|eor|bic|dup|ext|zip|uzp|trn|tbl|tbx|q|r?shr|shl|movl\.[su]|movn\.i|padd|pmax|pmin|cnt|clz|cls|rev|swp|bsl|bit|bif|ceq|cge|cgt|tst|abd|aba|max|min|rhadd|hadd|hsub|rsra|sra|sli|sri|recpe|rsqrte|recps|rsqrts|mla\.i|mls\.i)',re.I)
def isarm(p):
    try:
        with open(p,'rb') as f: h=f.read(20)
        return h[:4]==b'\x7fELF' and h[18:20]==b'\x28\x00'
    except: return False
tot={}
for root in sys.argv[1:]:
  for dp,dn,fn in os.walk(root):
    for n in fn:
        p=os.path.join(dp,n)
        if os.path.islink(p) or not isarm(p): continue
        a=subprocess.run([TC+'readelf','-A',p],capture_output=True,text=True).stdout
        fp=re.search(r'Tag_FP_arch: (.*)',a); simd=re.search(r'Tag_Advanced_SIMD_arch: (.*)',a)
        d=subprocess.run([TC+'objdump','-d','--no-show-raw-insn',p],capture_output=True,text=True).stdout
        nh=nq=nn=0; first=None
        for l in d.splitlines():
            if '\t' not in l: continue
            ins=l.split('\t',1)[1]
            if not ins.startswith('v'): continue
            h=bool(hi.search(ins)); qq=bool(q.search(ins)); nnn=bool(neonop.match(ins))
            if h: nh+=1
            if qq: nq+=1
            if nnn or qq: nn+=1
            if (h or qq or nnn) and first is None: first=l.strip()
        print(f"{os.path.relpath(p,root)}\tFP={fp.group(1) if fp else '-'}\tSIMD={simd.group(1) if simd else '-'}\td16-31={nh}\tneon/q={nn}\t{first or ''}")
