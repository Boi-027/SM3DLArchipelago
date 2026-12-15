"""Read the 3D Land RomFS: file table, Yaz0, NARC and BYML."""
import struct
def load(path):
    f=open(path,'rb'); h=f.read(512); o=struct.unpack_from('<I',h,0x1b0)[0]*512
    f.seek(o); iv=f.read(0x60); assert iv[:4]==b'IVFC'
    mh=struct.unpack_from('<I',iv,8)[0]; bs=1<<struct.unpack_from('<I',iv,0x4c)[0]
    base=o+((0x60+mh+bs-1)//bs)*bs
    f.seek(base); H=struct.unpack('<10I',f.read(40))
    f.seek(base+H[3]); D=f.read(H[4]); f.seek(base+H[7]); F=f.read(H[8]); out={}
    def walk(d,p):
        while d!=0xffffffff:
            par,sib,ch,fi,hh,nl=struct.unpack_from('<6I',D,d); n=D[d+24:d+24+nl].decode('utf-16le')
            q=p+n+'/' if n else p
            while fi!=0xffffffff:
                pa,s,off,sz,hh,nl=struct.unpack_from('<IIQQII',F,fi); out[q+F[fi+32:fi+32+nl].decode('utf-16le')]=(base+H[9]+off,sz); fi=s
            walk(ch,q) if ch!=0xffffffff else None
            d=sib
    walk(0,''); return f,out
def yaz(b):
    if b[:4]!=b'Yaz0': return b
    n=struct.unpack_from('>I',b,4)[0]; o=bytearray(); p=16
    while len(o)<n:
        c=b[p];p+=1
        for i in range(8):
            if len(o)>=n: break
            if c&(0x80>>i): o.append(b[p]);p+=1
            else:
                a=b[p]<<8|b[p+1];p+=2; l=a>>12; d=(a&0xfff)+1
                if l==0: l=b[p]+18;p+=1
                else: l+=2
                for _ in range(l): o.append(o[-d])
    return bytes(o)
def byml(b):
    E='<' if b[:2]==b'YB' else '>'
    u=lambda o:struct.unpack_from(E+'I',b,o)[0]
    u3=lambda o:int.from_bytes(b[o:o+3],'little' if E=='<' else 'big')
    def st(o):
        return [b[o+u(o+4+4*i):b.index(b'\0',o+u(o+4+4*i))].decode('shift-jis','replace') for i in range(u3(o+1))] if o else []
    K=st(u(4));S=st(u(8)); root=u(16) if u(12) and b[u(12)]in(0xc0,0xc1) and 0 or False else u(12)
    def v(t,o):
        x=u(o)
        if t==0xa0:return S[x]
        if t in(0xc0,0xc1):return node(x)
        if t==0xd0:return bool(x)
        if t==0xd1:return struct.unpack_from(E+'i',b,o)[0]
        if t==0xd2:return struct.unpack_from(E+'f',b,o)[0]
        return x if t!=0xff else None
    def node(o):
        n=u3(o+1)
        if b[o]==0xc0: return [v(b[o+4+i],o+4+((n+3)&~3)+4*i) for i in range(n)]
        return {K[u3(o+4+8*i)]:v(b[o+7+8*i],o+8+8*i) for i in range(n)}
    return node(root) if root else None
def narc(b):
    assert b[:4]==b'NARC',b[:16]
    p=struct.unpack_from('<H',b,12)[0]; S={}
    while p<len(b)-8:
        t=b[p:p+4]; n=struct.unpack_from('<I',b,p+4)[0]; S[t]=p+8; p+=n or 8
    fa=S[b'BTAF']; n=struct.unpack_from('<H',b,fa)[0]; fn=S[b'BTNF']; im=S[b'GMIF']; r={}
    def walk(i,path):
        o,first,_=struct.unpack_from('<IHH',b,fn+8*(i&0xfff)); q=fn+o
        while b[q]:
            L=b[q]&127; d=b[q]&128; nm=b[q+1:q+1+L].decode(); q+=1+L
            if d: walk(struct.unpack_from('<H',b,q)[0],path+nm+'/'); q+=2
            else:
                x,y=struct.unpack_from('<II',b,fa+4+8*first); r[path+nm]=b[im+x:im+y]; first+=1
    walk(0,''); return r
