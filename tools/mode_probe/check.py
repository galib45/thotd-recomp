import numpy as np, sys
names=sys.argv[1].split(','); addrs=[int(a,16) for a in sys.argv[2].split(',')]
for a in addrs:
    o=a-0x400000
    vals=[]
    for n in names:
        b=np.fromfile(n+'.bin',dtype=np.uint8)
        vals.append(int(b[o])|int(b[o+1])<<8|int(b[o+2])<<16|int(b[o+3])<<24)
    print('%08X '%a+' '.join('%s=%d'%(n,v) for n,v in zip(names,vals)))
