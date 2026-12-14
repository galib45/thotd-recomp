import numpy as np, sys
L=lambda n: np.fromfile(n+'.bin',dtype=np.uint8)
menus=sys.argv[1].split(','); games=sys.argv[2].split(',')
M=[L(n) for n in menus]; G=[L(n) for n in games]; D=L('demo1')
m0=M[0]; g0=G[0]
ok=np.ones(len(m0),bool)
for a in M[1:]: ok&=(a==m0)
for a in G[1:]: ok&=(a==g0)
ok&=(m0!=g0)
idx=np.nonzero(ok)[0]
print('byte candidates:',len(idx))
def dw(arr,i): return int(arr[i])|int(arr[i+1])<<8|int(arr[i+2])<<16|int(arr[i+3])<<24
seen=set(); rows=[]
for i in idx:
  a=int(i)&~3
  if a in seen: continue
  seen.add(a)
  mv=[dw(x,a) for x in M]; gv=[dw(x,a) for x in G]
  if len(set(mv))==1 and len(set(gv))==1 and mv[0]!=gv[0] and mv[0]<256 and gv[0]<256:
    rows.append((a+0x400000,mv[0],gv[0],dw(D,a)))
print('small-dword candidates:',len(rows))
for r in rows[:80]: print('%08X menu=%d game=%d demo=%d'%r)
