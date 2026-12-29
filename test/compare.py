"""Sends the same requests to the original Spoolman 0.27.1 and to this port and compares the answers.
python3 test/compare.py PROGRAM ORIGINAL   e.g. .pio/build/native/program http://127.0.0.1:7950 (original with an EMPTY database, it gets test data)"""
import json,os,re,socket,subprocess,sys,tempfile,time,urllib.request as r,urllib.error,urllib.parse as up
P,WZ=os.path.abspath(sys.argv[1]),sys.argv[2]; D=tempfile.mkdtemp(); PORT=18912; ADR=f'http://127.0.0.1:{PORT}'
e=dict(os.environ,SPOOLMAN_DATA=D,SPOOLMAN_PORT=str(PORT)); start=lambda: (subprocess.Popen([P],env=e),time.sleep(1))[0]; p=start()
def py(baza,m,sc,b=None,h={}):
    q=r.Request(baza+'/api/v1'+sc,None if b is None else json.dumps(b).encode(),dict(h,**({'Content-Type':'application/json'} if b is not None else {})),method=m)
    try: o=r.urlopen(q,timeout=15)
    except urllib.error.HTTPError as x: o=x
    t=o.read(); 
    try: t=json.loads(t) if t else None
    except ValueError: t=t.decode()
    return o.status if hasattr(o,'status') else o.code,t,{k.lower():v for k,v in o.headers.items() if k.lower().startswith('x-t')}
CZ=re.compile(r'^\d{4}-\d\d-\d\dT\d\d:\d\d')
def nor(x,k=''):
    if isinstance(x,dict): return {a:nor(b,a) for a,b in sorted(x.items())}
    if isinstance(x,list): return [nor(y,k) for y in x]
    if k in('registered','added','last_seen') or (k in('first_used','last_used') and isinstance(x,str) and x[:4]>='2026'): return 'TIME'
    if k=='value' and isinstance(x,str) and x[:1] in '[{': return json.loads(x)
    if isinstance(x,(int,float)) and not isinstance(x,bool): return float(f'{x:.6g}')
    return x
ok=zle=0
def roz(a,j,k=''):
    if a==j: return []
    if isinstance(a,dict) and isinstance(j,dict): return [x for q in sorted(set(a)|set(j)) if not(k=='' and q in('build_date','git_commit','data_dir','logs_dir','backups_dir','automatic_backups')) for x in roz(a.get(q,'MISSING'),j.get(q,'MISSING'),k+'.'+q)]
    if isinstance(a,list) and isinstance(j,list) and len(a)==len(j): 
        if a and isinstance(a[0],dict) and 'id' in a[0] and [x['id'] for x in a]!=[x['id'] for x in j]: return [f"{k} order {[x['id'] for x in a]} != {[x['id'] for x in j]}"]
        return [x for i,(p,q) in enumerate(zip(a,j)) for x in roz(p,q,f'{k}[{i}]')]
    if isinstance(a,list) and isinstance(j,list): return [f"{k} count {len(a)} != {len(j)} {[x.get('id') for x in a if isinstance(x,dict)]} {[x.get('id') for x in j if isinstance(x,dict)]}"]
    return [f'{k}: {json.dumps(a,ensure_ascii=False)[:160]} != {json.dumps(j,ensure_ascii=False)[:160]}']
def por(m,sc,b=None):
    global ok,zle
    a,j=py(WZ,m,sc,b),py(ADR,m,sc,b); d=[]
    if a[0]!=j[0]: d.append(f'status {a[0]} != {j[0]}')
    if a[0]<400:
        d+=roz(nor(a[1]),nor(j[1]))[:6]
        if {k:round(float(v),3) for k,v in a[2].items()}!={k:round(float(v),3) for k,v in j[2].items()}: d.append(f'headers {a[2]} != {j[2]}')
    elif isinstance(a[1],dict) and 'message' in a[1] and a[1]!=j[1]: d.append(f'message {a[1]} != {j[1]}')
    if d: zle+=1; print('DIFF',m,sc,json.dumps(b,ensure_ascii=False) if b is not None else '','\n    '+'\n    '.join(d),flush=True)
    else: ok+=1
G=lambda *l: [por('GET',x) for x in l]
try:
    G('/info','/health','/setting/','/spool','/filament','/vendor','/material','/location','/external/material')
    for b in ({'name':'Rosa','empty_spool_weight':200},{'name':'Fiberlogy','comment':'polska'},{'name':'Prusament','external_id':'pru'},{'comment':'x'},{'name':'a'*65},{'name':'Zła','empty_spool_weight':-1}): por('POST','/vendor',b)
    for t,k,b in (('spool','nr_partii',dict(name='Partia',field_type='text')),('spool','sucha',dict(name='Sucha',field_type='boolean',default_value='true')),('spool','proc',dict(name='Proc',field_type='integer',order=2,unit='%')),('spool','rodz',dict(name='Rodzaj',field_type='choice',choices=['a','b'],multi_choice=False)),('filament','zakres',dict(name='Zakres',field_type='integer_range')),('vendor','kraj',dict(name='Kraj',field_type='text')),('spool','ZLY',dict(name='x',field_type='text')),('spool','w',dict(name='x',field_type='choice')),('spool','proc',dict(name='x',field_type='text')),('spool','rodz',dict(name='R',field_type='choice',choices=['a'],multi_choice=False))): por('POST',f'/field/{t}/{k}',b)
    G('/field/spool','/field/filament','/field/vendor','/field/cos')
    for b in (dict(name='Czerwony',vendor_id=1,material='PETG',density=1.27,diameter=1.75,weight=1000,color_hex='#FF0000',settings_extruder_temp=240,settings_bed_temp=80,price=79.9,extra={'zakres':'[220, 250]'}),dict(name='Zielony',vendor_id=2,material='PLA',density=1.24,diameter=1.75,weight=850,spool_weight=180,color_hex='1b8a3c',article_number='FB-1'),dict(name='Tęcza',material='PLA',density=1.24,diameter=1.75,multi_color_hexes='ff0000,00ff00',multi_color_direction='coaxial'),dict(density=1.1,diameter=2.85),dict(name='x',diameter=1.75),dict(density=0,diameter=1.75),dict(density=1,diameter=1.75,color_hex='zz'),dict(density=1,diameter=1.75,vendor_id=99),dict(density=1,diameter=1.75,multi_color_hexes='ff0000,00ff00'),dict(density=1,diameter=1.75,extra={'brak':'1'}),dict(density=1,diameter=1.75,extra={'zakres':'"a"'})): por('POST','/filament',b)
    for b in (dict(filament_id=1,remaining_weight=521,location='Półka A',comment='Pierwsza',extra={'nr_partii':'"A1"','proc':'15'}),dict(filament_id=1,used_weight=100,price=50,lot_nr='L-7',location='Suszarka'),dict(filament_id=2,first_used='2025-01-02T03:04:05Z',last_used='2025-03-04T05:06:07+02:00',used_weight=849.5),dict(filament_id=3,initial_weight=750,extra={'proc':'40'}),dict(filament_id=4),dict(filament_id=4,remaining_weight=5),dict(filament_id=99),dict(filament_id=1,remaining_weight=5,used_weight=5),dict(remaining_weight=5),dict(filament_id=2,archived=True),dict(filament_id=2,first_used='wczoraj')): por('POST','/spool',b)
    for sc,b in (('/spool/1/use',dict(use_weight=21.5)),('/spool/1/use',dict(use_length=1000)),('/spool/1/use',{}),('/spool/1/use',dict(use_length=1,use_weight=1)),('/spool/3/use',dict(use_weight=-20)),('/spool/3/use',dict(use_weight=5000)),('/spool/2/measure',dict(weight=900)),('/spool/2/measure',dict(weight=1500)),('/spool/2/measure',dict(weight=100)),('/spool/5/measure',dict(weight=100)),('/spool/77/use',dict(use_weight=1))): por('PUT',sc,b)
    for sc,b in (('/spool/2',dict(remaining_weight=333,location=None)),('/spool/2',dict(comment='Zmieniona',extra={'sucha':'true','nr_partii':'"B2"'})),('/spool/1',dict(extra={'nr_partii':None})),('/spool/1',dict(filament_id=None)),('/spool/1',dict(filament_id=77)),('/spool/5',dict(remaining_weight=1)),('/spool/2',dict(used_weight=10,remaining_weight=10)),('/filament/1',dict(color_hex='00f',name='N')),('/filament/2',dict(name='Zielony ciemny',price=65.5,color_hex='1B8A3CFF')),('/filament/1',dict(density=None)),('/vendor/2',dict(comment=None,extra={'kraj':'"Polska"'})),('/vendor/2',dict(name=None)),('/vendor/88',dict(name='x')),('/spool/88',dict(comment='x'))): por('PATCH',sc,b)
    for sc,b in (('/spool/1/tag',dict(uid='04:a2:2b:91')),('/spool/1/tag',dict(uid='04A22B91')),('/spool/2/tag',dict(uid='04A22B91')),('/filament/2/tag',dict(uid='AABBCCDD',format='ndef')),('/spool/1/tag',dict(uid='xyz')),('/spool/1/tag',{})): por('POST',sc,b)
    por('DELETE','/spool/1/tag/ffff'); por('DELETE','/spool/1/tag/04-A2-2B-91'); por('POST','/spool/3/tag',dict(uid='04A22B91'))
    Q=up.quote; SP=['','?allow_archived=true','?limit=2','?limit=2&offset=1','?sort=remaining_weight:asc','?sort=remaining_weight:desc,id:asc','?sort=filament.combined_name:asc','?sort=filament.vendor.name:desc','?sort=price:asc','?sort=location:asc','?sort=last_used:desc','?sort=extra.proc:asc','?sort=id','?sort=id:bok','?filament.material=PLA','?filament.material=pl','?filament.material='+Q('"PLA"'),'?filament.name=ziel,cz','?filament.vendor.name=','?filament.vendor.id=1','?filament.vendor.id=-1','?filament.vendor.id=1,2','?filament.id=1','?filament.id=x','?location=','?location='+Q('"Półka A"'),'?location='+Q('półka'),'?lot_nr=l-7','?extra.nr_partii=b','?extra.proc=10:20','?extra.sucha=true','?tag=04A22B91','?last_used='+Q('2025-01-01|2025-12-31'),'?first_used=','?filament_material=PETG','?vendor_name=Rosa','?filament.multi_color_direction=coaxial']
    G(*['/spool'+x for x in SP]); G('/spool/1','/spool/3','/spool/99','/spool/abc','/filament/1','/filament/99','/vendor/1')
    G(*['/filament'+x for x in ('','?sort=name:asc','?sort=vendor.name:desc','?material=PLA','?vendor.id=-1','?vendor.name=rosa','?color_hex=ff0000','?color_hex=00aa00&color_similarity_threshold=60','?article_number=fb','?tag=AABBCCDD','?extra.zakres=220','?limit=1','?name=','?external_id=x')]); G('/vendor?sort=name:asc','/vendor?name=ros','/vendor?external_id=pru','/vendor?extra.kraj=pol','/material','/location','/lot-number','/article-number')
    G(*[f'/spool/group?group_by={g}{x}' for g in ('filament','vendor') for x in ('','&include_empty=true','&preview=true&include_empty=true','&allow_archived=true','&sort=group.total_remaining:desc','&sort=group.spool_count:desc','&sort=group.last_used:desc','&limit=1&offset=1')]); G(*[f'/spool/group?group_by={g}' for g in ('material','location','lot_nr','extra.nr_partii','cos','material&include_empty=true')],'/spool/group','/spool/group?group_by=vendor&include_empty=true&location=x','/spool?extra.brak=1','/spool?extra.proc=x','/spool?extra.proc=40','/spool?extra.proc=:','/spool?extra.sucha=moze','/spool?extra.sucha=','/spool?extra.rodz=a','/filament?extra.zakres=200:','/filament?extra.zakres=:240','/spool?filament.extra.zakres=200:260','/spool?filament.vendor.extra.kraj=pol','/spool?sort=filament.extra.zakres:desc','/spool?sort=brak:asc','/spool?sort=extra.brak:asc','/filament?sort=brak:asc','/spool?limit=0','/spool?limit=x')
    G(*['/search?q='+Q(x) for x in ('zielony','ros','red','#1b8a3c','1','petg czer','a1','polka','półka','nic takiego','B2')],'/search','/search?q=ros&spools_per_filament=2','/search?q=ziel&allow_archived=true&limit=1')
    G(*['/external/filament/search?query='+Q(x) for x in ('prusament petg','fiberlogy pla','rosa','zzz','')],'/external/filament/search?query=pla&limit=50&offset=300')
    for k,v in (('currency','"PLN"'),('currency','PLN'),('round_prices','true'),('round_prices','"x"'),('locations','["Półka A"]'),('dashboard_groups','{"a":[1]}'),('nie_ma','1'),('currency','')): por('POST','/setting/'+k,v); G('/setting/'+k)
    por('POST','/spool/1/tag',dict(uid='04:11:22:33')); por('POST','/filament/2/tag',dict(uid='04112244'))
    for b in (dict(uid='04-11-22-33',reader_id='desk',name='Desk reader'),dict(uid='04112244',reader_id='desk'),dict(uid='0411225566',reader_id='p.1:x_y-z',format='ntag',payload_b64='AAEC'),dict(uid='04112233'),dict(uid='zz',reader_id='desk'),dict(uid='',reader_id='desk'),dict(reader_id='desk'),dict(uid='0411',reader_id='a b'),dict(uid='0411',reader_id=''),dict(uid='0411',reader_id='x'*65),dict(uid='0411',name='n'*65),dict(uid='041'),dict(uid='0x04112233'),dict(uid='0'*130)): por('POST','/tag/scan',b)
    G('/tag/reader'); por('DELETE','/spool/1/tag/04112233'); por('DELETE','/filament/2/tag/04112244')
    G('/setting/','/field/spool/nr_partii/values','/field/spool/brak/values'); por('PATCH','/spool/field/location',dict(value='Suszarka',new_value='Szafa')); por('PATCH','/spool/field/extra.nr_partii',dict(value='B2',new_value='C3')); por('PATCH','/spool/field/cena',dict(value='a',new_value='b')); por('PATCH','/location/'+Q('Półka A'),dict(name='Regał')); G('/spool','/location')
    por('DELETE','/filament/1'); por('DELETE','/spool/2'); por('DELETE','/spool/2'); por('DELETE','/vendor/1'); por('DELETE','/field/spool/proc'); por('DELETE','/field/spool/proc'); G('/spool?allow_archived=true','/filament','/vendor','/field/spool','/nie/ma')
    def check(n,w):
        global ok,zle
        print('OK  ' if w else 'FAIL',n,flush=True); ok+=bool(w); zle+=not w
    import concurrent.futures as cf
    A=lambda q: py(ADR,'GET',q)
    def raw(t):
        g=socket.create_connection(('127.0.0.1',PORT),timeout=5); g.sendall(t.encode()); return g
    H=f'Host: 127.0.0.1:{PORT}\r\n'; WS='Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n'
    g=raw(f'GET /api/v1/spool HTTP/1.1\r\n{H}{WS}\r\n'); t=g.recv(4000); check('websocket handshake',b's3pPLMBiTxaQ9kYGzzhZRbK+xOo=' in t)
    n=py(ADR,'POST','/spool',dict(filament_id=A('/filament')[1][0]['id'],remaining_weight=250))[1]; time.sleep(1.5); t=g.recv(9000); check('live update',b'"type":"added"' in t and f'"id":{n["id"]}'.encode() in t); g.close()
    g=raw(f'POST /api/v1/vendor HTTP/1.1\r\n{H}Origin: http://evil.example\r\nContent-Type: text/plain\r\nContent-Length: 12\r\n\r\n{{"name":"x"}}'); check('other websites cannot write',b' 403 ' in g.recv(400)); g.close()
    g=raw(f'GET /api/v1/spool HTTP/1.1\r\n{H}Origin: http://evil.example\r\n{WS}\r\n'); check('other websites cannot listen',b' 403 ' in g.recv(400)); g.close()
    g=raw(f'POST /api/v1/vendor HTTP/1.1\r\n{H}Content-Length: 99999999\r\n\r\n'); check('huge request refused',b' 413 ' in g.recv(400)); g.close()
    for x in ('/','/labels','/spool/1','/favicon.svg','/LICENSE.txt'): check('page '+x,r.urlopen(ADR+x).status==200)
    idle=[socket.create_connection(('127.0.0.1',PORT)) for _ in range(4)]; t0=time.time(); w=list(cf.ThreadPoolExecutor(6).map(lambda _: A('/spool')[0],range(40))); check('40 requests next to idle connections',w==[200]*40 and time.time()-t0<8); [x.close() for x in idle]
    b1=[A(q) for q in ('/spool?allow_archived=true','/filament','/vendor','/setting/')]; p.kill(); p.wait(); p=start(); check('data survives a restart',[nor(x[1]) for x in b1]==[nor(A(q)[1]) for q in ('/spool?allow_archived=true','/filament','/vendor','/setting/')])
    def web(q,b=None):
        try: o=r.urlopen(r.Request(ADR+q,b)); return o.status,o.read()
        except urllib.error.HTTPError as x: return x.code,x.read()
    T='{"protocol":"openspool","version":"1.0","type":"PETG","color_hex":"#12AB34","brand":"Zażółć <b>","weight":"750"}'; tag=lambda b,q='/nfc': (web(q,b.encode())[0],json.loads(web('/nfc/state')[1]))
    check('empty tag refused',tag('content=')[0]==400); x=tag('content='+up.quote_plus(T)); check('described tag is new',x[0]==200 and x[1]['id']==0 and x[1]['described'] and x[1]['material']=='PETG' and x[1]['left']==750)
    check('adding with an old number refused',web('/nfc/add',json.dumps(dict(nr=x[1]['nr']+5)).encode())[0]==400); n0=len(A('/spool')[1]); check('added from the tag',web('/nfc/add',json.dumps(dict(nr=x[1]['nr'])).encode())[0]==200 and len(A('/spool')[1])==n0+1)
    y=tag(T)[1]; check('the same tag now finds the spool',y['id']>0 and y['vendor']=='Zażółć <b>' and y['left']==750)
    sid=A('/spool')[1][0]['id']; x=tag('https://example.com/abc')[1]; check('unknown link is new',x['nr'] and x['id']==0 and not x['described']); check('linked to a spool',web('/nfc/link',json.dumps(dict(nr=x['nr'],id=sid)).encode())[0]==200 and tag('https://example.com/abc')[1]['id']==sid)
    import hashlib; check('tag number is SHA-256 of the content',all(hashlib.sha256(q.encode()).hexdigest()[:16].upper()==(tag(q),json.loads(web('/nfc/state')[1])['uid'])[1] for q in ('abc','x'*55,'y'*64,'zażółć '*40+'k')))
    w5=web(f'/api/v1/spool/{sid}/tag',json.dumps(dict(uid='04AABBCCDDEEFF')).encode()); check('number of the tag from an app',w5[0]==201 and tag('{"uid":"04:aa:bb:cc:dd:ee:ff"}')[1]['id']==sid and tag('{"uid":"04112233"}')[1]['id']==0)
    o=r.urlopen(ADR+'/spool/5'); check('short address opens the spool',o.url.endswith('/spool/show/5') and o.status==200)
    J=lambda q,o: web(q,json.dumps(o).encode()); W=lambda: json.loads(web('/nfc/write')[1]); sj=[x['id'] for x in A('/spool')[1]][:2]
    check('nothing to write at first',W()=={'nr':0,'id':0,'done':False}); check('missing spool cannot be written',J('/nfc/write',dict(id=9999))[0]==400 and W()['nr']==0)
    check('spool waits for a phone',J('/nfc/write',dict(id=sj[1]))[0]==200 and W()['id']==sj[1] and not W()['done']); w=W()['nr']
    check('wrong number or tag refused',J('/nfc/written',dict(nr=w+9,uid='04AABBCCDDEEFF'))[0]==400 and J('/nfc/written',dict(nr=w,uid='xyz'))[0]==400 and not W()['done'])
    tg=lambda i: [q['uid'] for q in A(f'/spool/{i}')[1]['tags']]; web(f'/api/v1/spool/{sj[0]}/tag',b'{"uid":"04BBBBCCDDEE01"}')
    check('written tag moves to the chosen spool',J('/nfc/written',dict(nr=w,uid='04:bb:bb:cc:dd:ee:01'))[0]==200 and W()['done'] and '04BBBBCCDDEE01' in tg(sj[1]) and '04BBBBCCDDEE01' not in tg(sj[0]))
    check('cancel',J('/nfc/write',dict(id=sj[0]))[0]==200 and J('/nfc/write',dict(id=0))[0]==200 and W()['nr']==0); check('button in the page',b'/nfc/tag.js' in __import__('gzip').decompress(web('/spool/show/1')[1]) and b'u1lab://tag' in web('/nfc/tag.js')[1])
    def ws(q): z=raw(f'GET /api/v1{q} HTTP/1.1\r\n{H}{WS}\r\n'); z.recv(4000); z.settimeout(1); return z
    def got(z):
        try: return json.loads(z.recv(20000).split(b'{',1)[1].join([b'{',b'']))
        except (TimeoutError,IndexError): return None
    z1,z2,z3=ws('/tag/scan'),ws('/tag/scan/desk'),ws('/tag/scan/other'); sc=dict(uid='04BBBBCCDDEE01',reader_id='desk'); J('/api/v1/tag/scan',sc); m=got(z1)
    check('scan reaches the browser',m and m['type']=='scanned' and m['resource']=='tag_scan' and m['payload']['matched_spool_id']==sj[1] and got(z2)==m and got(z3) is None); J('/api/v1/tag/scan',sc); check('repeated scan is announced once',got(z1) is None); [q.close() for q in (z1,z2,z3)]
    check('older address works',tag('content=web%2Bspoolman%3As-'+str(sid),'/spool?t=abc')[1]['id']==sid); check('missing spool refused',web('/nfc/link',json.dumps(dict(nr=json.loads(web('/nfc/state')[1])['nr'],id=9999)).encode())[0]==400); check('nfc page',b'nfc/state' in web('/nfc')[1])
    b1=[A(q) for q in ('/spool?allow_archived=true','/filament','/vendor','/setting/')]
    bk=r.urlopen(ADR+'/backup.json').read(); st=[nor(x[1]) for x in b1]
    def rest(b):
        try: return r.urlopen(r.Request(ADR+'/backup.json',b)).status
        except urllib.error.HTTPError as x: return x.code
    now=lambda: [nor(A(q)[1]) for q in ('/spool?allow_archived=true','/filament','/vendor','/setting/')]
    check('bad backups change nothing',[rest(x) for x in (b'{}',b'hello',b'{"vendor":[],"filament":[],"spool":[{"id":0}],"setting":{}}',bk[:-20])]==[400]*4 and now()==st)
    check('empty restore',rest(b'{"vendor":[],"filament":[],"spool":[],"setting":{}}')==200 and A('/spool')[1]==[]); check('backup brings everything back',rest(bk)==200 and now()==st)
    p.kill(); p.wait(); open(D+'/spoolman','w').write('{broken'); p=start(); check('unreadable database is kept aside',A('/spool')[1]==[] and open(D+'/spoolman.bad').read()=='{broken')
    p.kill(); p.wait(); e['SPOOLMAN_SETUP']='1'; p=start(); check('setup page',b'data-t' in r.urlopen(ADR+'/anything').read()); q=r.Request(ADR+'/setup/connect',json.dumps(dict(ssid='Home',password='secret')).encode()); r.urlopen(q); time.sleep(.5)
    check('Wi-Fi is remembered',open(D+'/wifi').read()=='Home\nsecret'); check('password is never sent back',b'secret' not in r.urlopen(ADR+'/setup/status').read()); check('Spoolman opens after setup',A('/spool')[0]==200)
    print('same',ok,'different',zle)
finally: p.kill()
sys.exit(zle>0)
