"""Fills an EMPTY Spoolman (this port or the original) with 150 made-up spools and 10 archived ones, every field filled in, always the same.
python3 test/demo.py http://127.0.0.1:7912 [number of spools]"""
import json,random,sys,time,urllib.parse as up,urllib.request as r
A=sys.argv[1].rstrip('/')+'/api/v1'; N=int(sys.argv[2]) if len(sys.argv)>2 else 150; R=random.Random(7)
def q(m,p,b=None):
    with r.urlopen(r.Request(A+p,None if b is None else json.dumps(b).encode(),{'Content-Type':'application/json'},method=m),timeout=30) as o: return json.loads(o.read() or 'null')
if q('GET','/spool?allow_archived=true&limit=1') or q('GET','/filament?limit=1'): sys.exit('This Spoolman is not empty, nothing was changed.')
t0=time.time()
q('POST','/field/spool/dried',dict(name='Dried',field_type='boolean',order=1)); q('POST','/field/spool/opened',dict(name='Opened',field_type='datetime',order=2)); q('POST','/field/filament/finish',dict(name='Finish',field_type='choice',choices=['Matte','Silk','Glossy'],multi_choice=False))
F=[]; V={}; T=dict(PLA=(215,60),PETG=(240,80),ASA=(260,100),ABS=(250,100),TPU=(225,50),PC=(275,110),PA=(270,90))
for brand,mats in (('Prusament',('PLA','PETG','ASA')),('Fillamentum',('PLA','PETG','ABS')),('eSun',('PLA','PETG','TPU')),('Polymaker',('PLA','ASA','PC')),('Bambu Lab',('PLA','PETG','PA')),('Sunlu',('PLA','PETG','ABS')),('Overture',('PLA','PETG','TPU')),('Hatchbox',('PLA','ABS','PETG'))):
    for m in mats:
        l=q('GET','/external/filament/search?limit=40&query='+up.quote(f'{brand} {m}')); l=l if isinstance(l,list) else l.get('items',l.get('filaments',[])); l=[x for x in l if x.get('color_hex')and x.get('manufacturer','').lower().startswith(brand.split()[0].lower())]
        for x in R.sample(l,min(3,len(l))):
            n=x['manufacturer']
            if n not in V: V[n]=q('POST','/vendor',dict(name=n,empty_spool_weight=R.choice([140,193,215,230]),comment='Made-up test data',external_id=n.lower().replace(' ','-')))['id']
            F.append(q('POST','/filament',dict(name=x['name'][:64],vendor_id=V[n],material=x['material'],density=x['density'],diameter=x['diameter'],weight=x['weight'],price=R.choice([59.9,74.99,89,109.5,139]),color_hex=x['color_hex'],spool_weight=R.choice([140,193,215,230]),article_number=f'ART-{len(F)+100}',comment=R.choice(['Prints well at 60 mm/s','Needs a dry box','Good for functional parts','Ładny kolor, mało nitek']),settings_extruder_temp=x.get('extruder_temp')or T[m][0],settings_bed_temp=x.get('bed_temp')or T[m][1],external_id=x.get('id'),extra={'finish':json.dumps(R.choice(['Matte','Silk','Glossy']))})))
for n,(c,d) in enumerate((('FF5A36,3A7BFF','coaxial'),('F7D23E,E0457B,4B2FA8','longitudinal'),('111111,C0C0C0','coaxial'))):
    F.append(q('POST','/filament',dict(name=('Duo Fire & Ice','Rainbow Sunset','Duo Night Silver')[n],vendor_id=list(V.values())[n],material='PLA',density=1.24,diameter=1.75,weight=1000,spool_weight=200,price=119,article_number=f'ART-{len(F)+100}',comment='Several colours in one filament',multi_color_hexes=c,multi_color_direction=d,settings_extruder_temp=220,settings_bed_temp=60,external_id=f'demo-multi-{n}',extra={'finish':'"Silk"'})))
places=['Shelf A','Shelf B','Shelf C','Dry box 1','Dry box 2','Printer','Workshop']
for i in range(N+10):
    f=F[i] if i<len(F) else R.choice(F); w=f['weight']; day=lambda a,b:f'2026-{R.randint(a,b):02d}-{R.randint(1,28):02d}T{R.randint(8,21):02d}:{R.randint(0,59):02d}:00Z'; first=day(1,6)
    s=q('POST','/spool',dict(filament_id=f['id'],initial_weight=w,spool_weight=f['spool_weight'],used_weight=w if i>=N else round(w*(.02+.96*R.random()**1.3),1),price=R.choice([49.9,65,79.99,99,119]),
        first_used=first,last_used=day(7,12),location=places[i%len(places)],lot_nr=f'LOT-{1000+i}',archived=i>=N,comment=R.choice(['For functional parts','Dry before use','Left over from a big print','Żółta naklejka, półka przy oknie','Gift, colour a bit darker than in the photo']),
        extra={'dried':json.dumps(R.random()<.5),'opened':json.dumps(first)}))
    q('POST',f"/spool/{s['id']}/tag",dict(uid=f'04DE{i:04X}2A9180',format='ntag'))
q('POST','/setting/locations',json.dumps(places)); q('POST','/setting/currency','"PLN"')
print(f"{N} spools + 10 archived, {len(F)} filaments, {len(V)} vendors in {time.time()-t0:.1f} s")
