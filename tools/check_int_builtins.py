"""Runs the integer functions of the Metal standard library on the card and compares every result with exact arithmetic.
All eight integer types, as a scalar and as a vector of three: 416 kernels of 512 elements. Needs the driver and a card, so
it is not one of the host tests. NM_TEST_PLUGIN=<path to a built plugin> tests that one instead of the installed one."""
import random,struct,subprocess,sys,os,shutil,collections,tempfile,pathlib
T=tempfile.mkdtemp();os.makedirs(T+'/o')
runner=T+'/runner';subprocess.run(['clang','-fobjc-arc','-w','-framework','Metal','-framework','Foundation','-framework','IOKit',str(pathlib.Path(__file__).with_suffix('.m')),'-o',runner],check=True)
TY={'char':(8,1),'uchar':(8,0),'short':(16,1),'ushort':(16,0),'int':(32,1),'uint':(32,0),'long':(64,1),'ulong':(64,0)}
def w(x,b,s):
    x&=(1<<b)-1
    return x-(1<<b) if s and x>>(b-1) else x
def sat(x,b,s):
    lo,hi=(-(1<<(b-1)),(1<<(b-1))-1) if s else (0,(1<<b)-1)
    return max(lo,min(hi,x))
def bits(x,b): return x&((1<<b)-1)
def rot(x,n,b): n%=b;x=bits(x,b);return x<<n|x>>(b-n)
def ext(x,o,n,b,s):
    if n==0:return 0
    return w(bits(x,b)>>o,n,s)
def ins(x,y,o,n,b): m=((1<<n)-1)<<o;return bits(x,b)&~m|bits(y,b)<<o&m
def quo(x,y):
    q=abs(x)//abs(y);return q if (x<0)==(y<0) else -q
F={'mulhi(a,b)':lambda a,b,c,B,s:a*b>>B,'madhi(a,b,c)':lambda a,b,c,B,s:(a*b>>B)+c,'madsat(a,b,c)':lambda a,b,c,B,s:sat(a*b+c,B,s),'rotate(a,b)':lambda a,b,c,B,s:rot(a,bits(b,B),B),'addsat(a,b)':lambda a,b,c,B,s:sat(a+b,B,s),'subsat(a,b)':lambda a,b,c,B,s:sat(a-b,B,s),'hadd(a,b)':lambda a,b,c,B,s:a+b>>1,'rhadd(a,b)':lambda a,b,c,B,s:a+b+1>>1,'absdiff(a,b)':lambda a,b,c,B,s:abs(a-b),'clz(a)':lambda a,b,c,B,s:B-bits(a,B).bit_length(),'ctz(a)':lambda a,b,c,B,s:B if a==0 else (bits(a,B)&-bits(a,B)).bit_length()-1,'popcount(a)':lambda a,b,c,B,s:bin(bits(a,B)).count('1'),'reverse_bits(a)':lambda a,b,c,B,s:int(bin(bits(a,B))[2:].zfill(B)[::-1],2),'min3(a,b,c)':lambda a,b,c,B,s:min(a,b,c),'max3(a,b,c)':lambda a,b,c,B,s:max(a,b,c),'median3(a,b,c)':lambda a,b,c,B,s:sorted((a,b,c))[1],'clamp(a,min(b,c),max(b,c))':lambda a,b,c,B,s:min(max(a,min(b,c)),max(b,c)),'extract_bits(a,X,Y)':lambda a,b,c,B,s:ext(a,3,B//2-1,B,s),'insert_bits(a,b,X,Y)':lambda a,b,c,B,s:ins(a,b,3,B//2-1,B),'abs(a)':lambda a,b,c,B,s:abs(a),
'a*b+c':lambda a,b,c,B,s:a*b+c,'a/(b|1)':lambda a,b,c,B,s:quo(a,w(b|1,B,s)),'a%(b|1)':lambda a,b,c,B,s:a-w(b|1,B,s)*quo(a,w(b|1,B,s)),'a>>(b&T(SH))':lambda a,b,c,B,s:a>>(bits(b,B)&(B-1)),'a<<(b&T(SH))':lambda a,b,c,B,s:a<<(bits(b,B)&(B-1)),'select(a,b,a<b)':lambda a,b,c,B,s:b if a<b else a}
random.seed(5);N=512;sp=[0,1,2**64-1,2**63,2**63-1,0x8080808080808080,0x7f7f7f7f7f7f7f7f,0x80008000_80008000,0x7fff7fff7fff7fff,0x8000000080000000,0x7fffffff7fffffff,2,0xff,0x100]
V=[[random.choice(sp) if random.random()<.4 else random.getrandbits(64)>>random.choice((0,0,16,33,48)) for _ in range(N)] for _ in range(3)]
open(T+'/in','wb').write(b''.join(struct.pack('<3Q',*x) for x in zip(*V)))
src='#include <metal_stdlib>\nusing namespace metal;struct I{ulong a,b,c;};\n';K={}
for fi,f in enumerate(F):
    for t,(B,s) in TY.items():
        for n in (1,3):
            vt=t if n==1 else t+str(n);k=f'k{fi}_{t}_{n}';K[k]=(f,t,n)
            e=f.replace('X','3').replace('Y',str(B//2-1)).replace('T(SH)',f'T({B-1})')
            g=lambda c:f'T({t}(I_[i].{c}))' if n==1 else f'T({t}(I_[i].{c}),{t}(I_[(i+1)%{N}].{c}),{t}(I_[(i+2)%{N}].{c}))'
            src+=f'kernel void {k}(device const I*I_[[buffer(0)]],device ulong4*O[[buffer(1)]],uint i[[thread_position_in_grid]]){{typedef {vt} T;T a={g("a")},b={g("b")},c={g("c")};auto r={e};O[i]=ulong4('+('ulong(r),0,0,0' if n==1 else 'ulong(r.x),ulong(r.y),ulong(r.z),0')+');}\n'
open(T+'/s.metal','w').write(src)
r=subprocess.run([runner,T+'/s.metal',T+'/in',T+'/o','32'],stdout=subprocess.PIPE,stderr=subprocess.DEVNULL,timeout=100).stdout.decode()
ref=collections.defaultdict(list)
for l in r.splitlines():
    p=l.split(' ',2)
    if p[0]=='REFUSED': ref[K[p[1]][0]].append(K[p[1]][1]+('' if K[p[1]][2]==1 else '3'))
    else: print(l[:900])
bad=collections.OrderedDict();okk=0
for k,(f,t,n) in K.items():
    if not os.path.exists(f'{T}/o/{k}'):continue
    B,s=TY[t];o=struct.unpack(f'<{N*4}Q',open(f'{T}/o/{k}','rb').read());cnt=0;ex=None
    for i in range(N):
        for j in range(n):
            a,b,c=(w(V[z][(i+j)%N],B,s) for z in range(3));want=bits(F[f](a,b,c,B,s),B);got=bits(o[i*4+j],B)
            if want!=got:
                cnt+=1;ex=ex or (a,b,c,got,want)
    if cnt: bad[(f,t+('' if n==1 else '3'))]=(cnt,ex)
    else: okk+=1
print(len(K),'kernels,',okk,'right')
for f,x in ref.items(): print('REFUSED',f,' '.join(sorted(x)))
for (f,t),(c,e) in bad.items(): print('WRONG',f,t,c,'first a,b,c,got,want:',*map(hex,e))
shutil.rmtree(T)
sys.exit(bool(ref or bad))
