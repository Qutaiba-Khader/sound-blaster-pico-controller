# Throws random and broken requests at the simulator: python3 test/fuzz.py <port> <seed> <seconds>
import socket,random,sys,json,time
port=int(sys.argv[1]); R=random.Random(int(sys.argv[2])); end=time.time()+float(sys.argv[3]); n=0; codes={}
N=["surround_on","surround","bass","bass_on","eq_on","band0","band9","preamp","dolby","scout","direct","output","volume","logo","smart_mode","nix",""]
def q(s): return "".join(c if c.isalnum() else "%%%02x"%b for c in s for b in c.encode()) if R.random()<.8 else s
def word(): return R.choice(["","Night","x"*R.randint(1,300),"ليلة","\x01\x1f\"\\",'"}]','%','%%','%zz','-1','99999999999','0','7','é'*20,'\xff'])
def req():
    k=R.randrange(12); H={"Host":R.choice(["192.168.1.50","soundblaster.local","a.b.c","","[::1]","x"*80]) if R.random()<.15 else "192.168.1.50","X-SB":"1"}
    m="POST"; body=b""
    if k==0: p="/api/set?"+"&".join(R.choice(N)+"="+R.choice([str(R.randint(-200,200)),word()]) for _ in range(R.randint(0,12)))
    elif k==1: p="/api/mode?op="+R.choice(["new","use","delete","restore",""])+"&i="+str(R.randint(-3,14))+"&name="+q(word())
    elif k==2: p="/api/preset?op="+R.choice(["new","new","delete","x"])+"&i="+str(R.randint(-3,14))+"&name="+q(word())+"&bands="+",".join(str(R.randint(-130,130)) for _ in range(R.choice([10,10,10,9,11,0,60])))
    elif k==3: p="/api/wifi?name="+q(word())+"&password="+q(R.choice(["right-password","wrong-password","short",word()]))
    elif k==4: p="/api/scan"
    elif k==5: m="GET";p="/"+R.choice(["profile","mode","output","scout","direct","eq","bass","volume","band3","dolby","preamp","x",""])+"/"+R.choice(["on","off","toggle","up","down","next","previous","30","-5","1e9","movies","",q(word()),"headphones"])
    elif k==6: m="GET";p=R.choice(["/","/api/state","/api/scan","/api/report","/index.html","/favicon.ico","/api/","/api/nix"])
    elif k==7: body=R.randbytes(R.randint(0,5000)); p="/api/update"
    elif k==8: m=R.choice(["GET","HEAD","PUT","OPTIONS",""]);p=word()
    elif k==9: m="GET";p="/sim/"+R.choice(["unplug","plug","wedge","heal","knob","button","plug","heal"])
    else: m="GET";p="/api/state"
    r=(m+" "+p+" HTTP/1.1\r\n").encode("utf8","surrogateescape")+b"".join(f"{a}: {b}\r\n".encode() for a,b in H.items())
    if body: r+=f"Content-Length: {R.choice([len(body),len(body),len(body)+50,3,655360])}\r\n".encode()
    r+=b"\r\n"+body
    hit=R.random()<.05
    if hit: r=bytearray(r); [r.__setitem__(R.randrange(len(r)),R.randrange(256)) for _ in range(3)]; r=bytes(r)
    return r,p if not hit else "?"
while time.time()<end:
    r,p=req(); ok=r
    try:
        s=socket.create_connection(("127.0.0.1",port),2); s.settimeout(1.5)
        try:
            if R.random()<.1:
                c=R.randrange(len(r)); s.sendall(r[:c]); s.sendall(r[c:])
            else: s.sendall(r)
            try: s.shutdown(1)
            except OSError: pass
            a=b""
            while True:
                d=s.recv(65536)
                if not d: break
                a+=d
        except (ConnectionError,TimeoutError): a=b""
        s.close()
    except OSError as e: print("DEAD after",n,p,e); sys.exit(1)
    n+=1; c=a[9:12].decode(errors="replace"); codes[c]=codes.get(c,0)+1
    if p=="/api/state" and a[9:12]==b"200":
        b=a.split(b"\r\n\r\n",1)[1]
        try: j=json.loads(b.decode("utf8","replace"),strict=True)
        except Exception as e: print("BAD JSON",e,len(b),b[-80:]); sys.exit(1)
        if len(j["modes"])<5 or [m["name"] for m in j["modes"][:5]]!=["Movies","Games","Music","Footsteps","No effects"]: print("BUILT-IN LOST",j["modes"]); sys.exit(1)
        codes["max"]=max(codes.get("max",0),len(b))
print(n,"requests",codes)
