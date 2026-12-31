"""Import from another Spoolman, export and metrics, compared with the original Spoolman 0.27.1.
python3 test/transfer.py PROGRAM ORIGINAL   e.g. .pio/build/native/program http://127.0.0.1:7951
The original must have an EMPTY database and run with SPOOLMAN_METRICS_ENABLED=TRUE."""
import csv,io,json,math,os,re,socket,subprocess,sys,tempfile,threading,time,urllib.error,urllib.request as r
P,WZ=os.path.abspath(sys.argv[1]),sys.argv[2].rstrip('/'); PORT=18913; ADR=f'http://127.0.0.1:{PORT}'; D=tempfile.mkdtemp()
p=subprocess.Popen([P],env=dict(os.environ,SPOOLMAN_DATA=D,SPOOLMAN_PORT=str(PORT))); time.sleep(1)
ok=bad=0
def http(m,u,b=None,h={}):
    q=r.Request(u,None if b is None else json.dumps(b).encode(),dict({'Content-Type':'application/json'} if b is not None else {},**h),method=m)
    try: o=r.urlopen(q,timeout=60)
    except urllib.error.HTTPError as x: o=x
    return o.status if hasattr(o,'status') else o.code,o.read().decode(),o.headers
def check(n,c,info=''):
    global ok,bad
    if c: ok+=1
    else: bad+=1; print('FAIL',n,str(info)[:600],flush=True)
def add(path,b):
    s,t,_=http('POST',WZ+'/api/v1'+path,b); assert s in(200,201),(path,b,s,t); return json.loads(t)
J=lambda b,u:json.loads(http('GET',b+u)[1])
imp=lambda u,h={}:http('POST',ADR+'/import',{'url':u},h)
class Num(float): # equal to one part in a million
    __eq__=lambda a,b:isinstance(b,(int,float)) and math.isclose(a,b,rel_tol=1e-6); __ne__=lambda a,b:not a==b; __hash__=float.__hash__
def norm(x):
    if isinstance(x,dict): return {k:norm(v.upper() if k.endswith('color_hex') and v else v) for k,v in x.items()} # the API of the original always sends colours in capitals
    if isinstance(x,list): return [norm(v) for v in x]
    if isinstance(x,str): return re.sub(r'^(\d{4}-\d\d-\d\d[T ]\d\d:\d\d:\d\d)\.\d+(Z?)$',r'\1\2',x)
    return Num(x) if isinstance(x,(int,float)) and not isinstance(x,bool) else x
def cell(k,v):
    if k.endswith('color_hex'): return v.upper()
    # numbers with the precision this port keeps
    try: return norm(float(v)) if v and not re.search(r'extra|name|comment|location|lot|article|tags|color|external',k) else norm(v)
    except ValueError: return norm(v)
try:
    assert J(WZ,'/api/v1/spool')==[] , 'the original is not empty'
    add('/field/spool/dried',dict(name='Dried',field_type='boolean',default_value='true')); add('/field/filament/range',dict(name='Range',field_type='integer_range',unit='°C'))
    add('/field/vendor/shop',dict(name='Shop',field_type='choice',choices=['A','B'],multi_choice=False,order=3))
    for b in (dict(name='=SUM(A1)',comment='a "quoted", text\nsecond line',empty_spool_weight=212.5,extra={'shop':'"B"'}),dict(name='Żółw \\ & "Co"'),dict(name='Unused',external_id='x')): add('/vendor',b)
    for i in range(60): add('/filament',dict(name=[None,'Red','-dash','@at','plain, comma'][i%5],vendor_id=[1,2,None][i%3],material=[None,'PLA','PETG'][i%3],density=1.24+i/100,diameter=[1.75,2.85][i%2],weight=[1000,None,750.5][i%3],price=[None,79.9,1234567.25][i%3],color_hex=[None,'ff8800','#00AA0080'][i%3],settings_extruder_temp=[None,215][i%2],**({'extra':{'range':'[200, 230]'}} if i%4==0 else {})))
    add('/filament',dict(name='Duo',density=1.2,diameter=1.75,multi_color_hexes='FF0000,00FF00',multi_color_direction='coaxial'))
    for i in range(123): add('/spool',dict(filament_id=i%61+1,initial_weight=[1000,None,2500000][i%3],used_weight=[0,12.345,333.3][i%3],location=[None,'Półka A','+1'][i%3],lot_nr=[None,'007'][i%2],price=[None,50][i%2],archived=i%7==3,comment=[None,'x\ty'][i%2],**({'extra':{'dried':'false'}} if i%5==0 else {})))
    for i in (4,77): http('DELETE',f'{WZ}/api/v1/spool/{i}')
    add('/spool/1/tag',dict(uid='04A22B91')); add('/spool/1/tag',dict(uid='04FFEE',format='ntag')); add('/filament/2/tag',dict(uid='AABBCCDD')); http('PUT',WZ+'/api/v1/spool/2/use',dict(use_weight=5))
    for k,v in (('currency','"PLN"'),('locations','["Półka A","+1"]'),('base_url','"http://old:7912"'),('round_prices','true')): add('/setting/'+k,v)

    # refused imports leave everything as it was
    http('POST',ADR+'/api/v1/vendor',dict(name='Mine')); http('POST',ADR+'/api/v1/setting/base_url','"http://board"'); before=http('GET',ADR+'/backup.json')[1]
    junk=socket.create_server(('127.0.0.1',0)); jp=junk.getsockname()[1]; mode=['']
    def serve():
        while True:
            c,_=junk.accept(); q=c.recv(4000).decode(); a=q.split(' ')[1]
            body={'html':'<html>','cut':'[{"id":1','half':'[]','badlink':'[]','chunk':'[]'}[mode[0]]
            if mode[0]=='half' and '/spool?' in a: c.sendall(b'HTTP/1.1 200 OK\r\nContent-Length: 500\r\n\r\n[{'); c.close(); continue
            if mode[0]=='badlink' and '/spool?' in a: body='[{"id":1,"filament":{"id":9},"used_weight":1}]'
            if a.endswith('/setting/') and mode[0]!='html': body='{}'
            if mode[0]=='chunk': c.sendall(f'HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n1\r\n{body[0]}\r\n1\r\n{body[1]}\r\n0\r\n\r\n'.encode())
            else: c.sendall(f'HTTP/1.1 200 OK\r\nContent-Length: {len(body)}\r\n\r\n{body}'.encode())
            c.close()
    threading.Thread(target=serve,daemon=True).start()
    for m,e in (('html','answer'),('cut','answer'),('half','connect'),('badlink','answer')):
        mode[0]=m; s,t,_=imp(f'127.0.0.1:{jp}'); check('refused '+m,s==400 and json.loads(t)['message']==e,(s,t)); check('unchanged '+m,http('GET',ADR+'/backup.json')[1]==before)
    for u,e in (('','address'),('https://127.0.0.1:7951','address'),('http://a b','address'),('x:99999','address'),('u@127.0.0.1:1','address'),('127.0.0.1:1','connect'),(WZ+'/nothing','answer')):
        s,t,_=imp(u); check('address '+u,s==400 and json.loads(t)['message']==e,(s,t))
    check('unchanged',http('GET',ADR+'/backup.json')[1]==before)
    check('other website',imp(WZ,{'Origin':'http://evil.example'})[0]==403)

    t0=time.time(); s,t,_=imp(WZ+'/'); check('import',s==200 and json.loads(t)==dict(vendors=3,filaments=61,spools=121),(s,t)); print('import %.2f s'%(time.time()-t0))
    for u in ('/vendor','/filament','/spool?allow_archived=true','/spool','/field/spool','/field/filament','/field/vendor','/spool/1','/spool?sort=remaining_weight:desc,id:asc&limit=20','/location','/material','/search?q=red'):
        a,j=norm(J(WZ,'/api/v1'+u)),norm(J(ADR,'/api/v1'+u)); check(u,a==j,[(x.get('id'),k,x.get(k),y.get(k)) for x,y in zip(a,j) if x!=y for k in set(x)|set(y) if x.get(k)!=y.get(k)][:4] if isinstance(a,list) and a and isinstance(a[0],dict) else (a,j))
    a,j=J(WZ,'/api/v1/setting/'),J(ADR,'/api/v1/setting/'); check('base_url stays',j['base_url']['value']=='"http://board"',j['base_url'])
    for k in a:
        if k!='base_url': check('setting '+k,a[k]['is_set']==j[k]['is_set'] and a[k]['type']==j[k]['type'] and json.loads(a[k]['value'])==json.loads(j[k]['value']),(a[k],j[k]))
    disk=http('GET',ADR+'/backup.json')[1]; p.kill(); p.wait(); p=subprocess.Popen([P],env=dict(os.environ,SPOOLMAN_DATA=D,SPOOLMAN_PORT=str(PORT))); time.sleep(1); check('after a restart',http('GET',ADR+'/backup.json')[1]==disk)
    for n in ('spools','filaments','vendors'):
        for q in ('','&allow_archived=true') if n=='spools' else ('',):
            u=f'/api/v1/export/{n}?fmt='
            a,j=http('GET',WZ+u+'csv'+q),http('GET',ADR+u+'csv'+q); A,Z=[list(csv.reader(io.StringIO(x[1],newline=''))) for x in (a,j)]
            check('csv headers '+n+q,all(a[2][h]==j[2][h] for h in ('Content-Type','Content-Disposition')),(a[2].items(),j[2].items())); check('csv columns '+n+q,A[0]==Z[0],(set(A[0])^set(Z[0])))
            d=[(k,x,y) for q1,q2 in zip(A[1:],Z[1:]) for k,x,y in zip(A[0],q1,q2) if cell(k,x)!=cell(k,y)]; check('csv rows '+n+q,len(A)==len(Z) and not d,(len(A),len(Z),d[:4]))
            a,j=http('GET',WZ+u+'json'+q),http('GET',ADR+u+'json'+q); A,Z=norm(json.loads(a[1])),norm(json.loads(j[1])); d=[(k,x.get(k),y.get(k)) for x,y in zip(A,Z) for k in set(x)|set(y) if x.get(k,0)!=y.get(k,0)]; check('json '+n+q,len(A)==len(Z) and not d,d[:4])
    for u in ('/api/v1/export/spools','/api/v1/export/spools?fmt=xml','/api/v1/export/cats?fmt=csv'): check(u,http('GET',WZ+u)[0]==http('GET',ADR+u)[0],(http('GET',WZ+u)[0],http('GET',ADR+u)[0]))
    def met(b):
        o={}
        for l in http('GET',b+'/metrics')[1].splitlines():
            m=re.match(r'(# \w+ spoolman_\w+) (.*)|(spoolman_\w+\{.*\}) (\S+)$',l)
            if m: o[m[1] or re.sub('color="[^"N]*"',lambda c:c[0].upper().replace('COLOR','color'),m[3])]=m[2] or norm(float(m[4]))
        return o
    for i in range(75): # the original refreshes them once a minute
        a=met(WZ)
        if sum(k.startswith('spoolman_spool_weight_used{') for k in a)==len(J(WZ,'/api/v1/spool')): break
        time.sleep(1)
    j=met(ADR); check('metrics',a==j,[(k,a.get(k),j.get(k)) for k in sorted(set(a)|set(j)) if a.get(k)!=j.get(k)][:5]); check('metrics count',len(a)>300,len(a))
    mode[0]='chunk'; s,t,_=imp(f'http://127.0.0.1:{jp}'); check('chunked answer, empty Spoolman',s==200 and json.loads(t)['spools']==0,(s,t)); check('empty export',http('GET',ADR+'/api/v1/export/spools?fmt=json')[1]=='[]')
finally: p.kill()
print(f'{ok} passed, {bad} failed'); sys.exit(bad>0)
