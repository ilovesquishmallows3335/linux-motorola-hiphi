import struct,sys,re
class Bin:
    def __init__(s,p):
        s.d=d=open(p,'rb').read(); u=s.u
        # symbol entries: id, name[32], ..., offset, size (56 bytes)
        i=d.index(b'sensorDriverData')-4; s.e={}
        # data base: right after the last entry
        n=1
        while u(i)==n:
            name=d[i+4:i+36].split(b'\0')[0].decode('latin1'); s.e[n]=(name,u(i+48),u(i+52)); i+=56; n+=1
        s.base=i
    def u(s,o): return struct.unpack_from('<I',s.d,o)[0]
    def w(s,id):
        _,o,z=s.e[id]; return [s.u(s.base+o+k) for k in range(0,z-3,4)]
    def raw(s,id):
        _,o,z=s.e[id]; return s.d[s.base+o:s.base+o+z]
    def regs(s,id):
        a=s.w(id); out=[]
        for k in range(0,len(a)-9,10):
            r=a[k:k+10]; out.append((r[2],s.w(r[4])[0] if r[3] else None,r[5],r[6],r[7],s.w(r[9])[0] if r[8] else 0,s.w(r[4])))
        return out
if __name__=='__main__':
    b=Bin(sys.argv[1]); print(hex(b.base),len(b.e))
    from collections import Counter
    print(Counter(n for n,_,_ in b.e.values()))
