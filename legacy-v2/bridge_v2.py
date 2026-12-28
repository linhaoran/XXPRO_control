import bluetooth as bt
import time, struct

TARGET = b'think xx01-1004014'
ERG_CAP_W = 500
BLE_NAME = 'Think XX01-1004015'
_name = BLE_NAME.encode()
ADV = b'\x02\x01\x06\x03\x03\x26\x18' + bytes([len(_name)+1,9]) + _name
SCAN_RESP = b'\x06\x16\x26\x18\x01\x20\x00'

def match(raw):
    i = 0
    while i < len(raw):
        n = raw[i]
        if not n or i+n >= len(raw):
            break
        if raw[i+1] in (8,9) and raw[i+2:i+n+1].lower() == TARGET:
            return True
        i += n+1
    return False

def check(raw,targets,limits,owner,granted):
    if not owner: return 5
    if not raw: return 3
    op=raw[0]
    if op!=0 and not granted: return 5
    size={0:1,1:1,5:3,7:1,8:2,17:7}.get(op)
    if not size: return 2
    if len(raw)!=size: return 3
    if op==8 and raw[1] not in (1,2): return 3
    if op==5:
        if not targets&8: return 2
        w=struct.unpack('<h',raw[1:])[0]
        lo,hi,step=limits
        if not max(0,lo)<=w<=min(ERG_CAP_W,hi) or (step and (w-lo)%step):
            print('ERG rejected',w,'W; range',max(0,lo),min(ERG_CAP_W,hi),'step',step)
            return 3
        print('ERG watts',w)
    if op==17:
        if not targets&0x2000: return 2
        wind,grade,crr,cw=struct.unpack('<hhBB',raw[1:])
        if abs(grade)>300 or abs(wind)>5000 or crr>100 or cw>100: return 3
        print('SIM grade %',grade/100)
    return 0

def run():
    ble = bt.BLE()
    ble.active(True)
    events = []
    peers = set()
    from binascii import hexlify
    uid=bt.UUID
    F,D,R,C,S=0x2acc,0x2ad2,0x2ad8,0x2ad9,0x2ada
    kinds=(F,D,R,C,S)
    ids=[uid(k) for k in kinds]
    ftms,desc=uid(0x1826),uid(0x2902)
    chars=[]
    h={}
    limits=None
    pending=None
    requests=[]
    confirming=None
    owner=None
    granted=False
    live=False
    def irq(e,a):
        if e==5:
            if match(bytes(a[4])): events.append((5,(a[0],bytes(a[1]))))
        elif e in (15,18,19):
            events.append((e,(a[0],a[1],bytes(a[2]))))
        elif e==3 and a[1]==ctrl:
            events.append((3,(a[0],bytes(ble.gatts_read(ctrl)))))
        elif e==9:
            events.append((9,(a[0],a[1],a[2],a[3]==ftms)))
        elif e==11:
            k=0
            for i in range(len(ids)):
                if a[4]==ids[i]: k=kinds[i]
            events.append((11,(a[1],a[2],k)))
        elif e==13:
            events.append((13,(a[0],a[1],a[2]==desc)))
        elif e in (1,2,7,8): events.append((e,(a[0],)))
        elif e==6: events.append((6,()))
        elif e in (10,12,14): events.append((e,(a[0],a[1])))
        elif e in (16,17,20): events.append((e,(a[0],a[1],a[2])))
    def reply(peer,raw):
        print('REPLY',peer,hexlify(raw))
        ble.gatts_indicate(peer,ctrl,raw)
    def send(attr,raw):
        for peer in peers:
            try: ble.gatts_notify(peer,attr,raw)
            except OSError as err: print('notify',err)
    try:
        ble.config(gap_name=BLE_NAME)
        ((feat,out,rng,ctrl,status),)=ble.gatts_register_services(((ftms,(
            (ids[0],bt.FLAG_READ),(ids[1],bt.FLAG_NOTIFY),(ids[2],bt.FLAG_READ),
            (ids[3],bt.FLAG_WRITE|bt.FLAG_INDICATE),(ids[4],bt.FLAG_NOTIFY))),))
        ble.irq(irq)
        print('Bridge v2.4 | ERG cap W',ERG_CAP_W,'| scanning',TARGET)
        ble.gap_scan(15000,30000,30000,True)
        addr = src = service = handle = cccd = None
        last = time.ticks_ms()
        count = 0
        while True:
            if time.ticks_diff(time.ticks_ms(),last)>20000:
                raise RuntimeError('No trainer data for 20s')
            if pending and time.ticks_diff(time.ticks_ms(),pending[2])>4000:
                raise RuntimeError('Control timeout; disconnecting trainer')
            if confirming and time.ticks_diff(time.ticks_ms(),confirming[1])>4000:
                raise RuntimeError('App indication timeout')
            if requests and not pending and not confirming and not events:
                peer,raw=requests.pop(0)
                if peer not in peers: continue
                op=raw[0] if raw else 255
                err=check(raw,targets,limits,peer==owner,granted)
                if err:
                    print('LOCAL REJECT',hexlify(raw),'code',err)
                    confirming=(peer,time.ticks_ms())
                    reply(peer,bytes([128,op,err]))
                else:
                    pending=(peer,op,time.ticks_ms(),raw)
                    ble.gattc_write(src,h[C],raw,1)
                continue
            if not events:
                time.sleep_ms(10)
                continue
            e,a = events.pop(0)
            if e in (7,8,10,12,14,17): print("BLE event",e,a)
            if e in (10,12,14) and a[1]: raise RuntimeError("Discovery failed",e,a[1])
            if e==5 and addr is None:
                addr=a
                ble.gap_scan(None)
            elif e==6:
                if addr is None:
                    raise RuntimeError('Trainer not found. Disconnect Edge and apps.')
                print('Found trainer | connecting')
                time.sleep_ms(250)
                ble.gap_connect(addr[0],addr[1])
                print("Waiting for connection")
            elif e==7:
                src=a[0]
                last=time.ticks_ms()
                print("GATT discover_services")
                ble.gattc_discover_services(src)
            elif e==8:
                raise RuntimeError('Trainer disconnected')
            elif e==9 and a[3]:
                service=a[1:3]
            elif e==10:
                if not service: raise RuntimeError('No FTMS')
                end=service[1]
                print("GATT discover_characteristics")
                ble.gattc_discover_characteristics(src,*service)
            elif e==11:
                chars.append(a)
                if a[2]: h[a[2]]=a[1]
            elif e==12:
                print('FTMS handles',h)
                for k in kinds:
                    if k not in h: raise RuntimeError('Missing characteristic',hex(k))
                ble.gattc_read(src,h[F])
            elif e==15 and a[1]==h[F]:
                features,targets=struct.unpack('<II',a[2])
                print('Trainer features',hex(features),'targets',hex(targets))
                targets &= 0x2008
                if not targets: raise RuntimeError('No ERG or SIM support')
                ble.gatts_write(feat,struct.pack('<II',features & 0x4002,targets))
            elif e==15 and a[1]==h[R]:
                limits=struct.unpack('<hhH',a[2])
                print('Power range',limits)
                lo,hi,step=limits
                ble.gatts_write(rng,struct.pack('<hhH',max(0,lo),min(ERG_CAP_W,hi),step))
            elif e==16:
                if a[2]: raise RuntimeError('Read failed',a)
                if a[1]==h[F]:
                    ble.gattc_read(src,h[R])
                    continue
                if limits is None: raise RuntimeError('Power range missing')
                todo=[C,S,D]
                bounds={}
                found={}
                for k in todo:
                    end=service[1]
                    # Match only discovered 0x2902 attributes, bounded by
                    # the next value handle, including unknown characteristics.
                    for _,val,_kind in chars:
                        if val>h[k]: end=min(end,val-1)
                    bounds[k]=(h[k],end)
                start=min(h[k] for k in todo)
                stop=min(service[1],max(h[k] for k in todo)+16)
                print('FTMS service',service,'CCCD scan',start,stop,'bounds',bounds)
                if stop<=start: raise RuntimeError('Invalid FTMS range')
                time.sleep_ms(100)
                ble.gattc_discover_descriptors(src,start,stop)
            elif e==13:
                if a[0]==src and a[2]:
                    print('CCCD',a[1])
                    for k in bounds:
                        low,high=bounds[k]
                        if low<a[1]<=high:
                            if k in found and found[k]!=a[1]: raise RuntimeError('Ambiguous CCCD')
                            found[k]=a[1]
            elif e==14:
                for k in todo:
                    if k not in found: raise RuntimeError('Missing CCCD',hex(k))
            elif e==17:
                if a[2]: raise RuntimeError('Write failed',a)
                if a[1]==h[C]: continue
                if a[1]!=cccd: continue
            elif e==18 and a[1]==h[D]:
                raw=a[2]
                last=time.ticks_ms()
                count+=1
                if not live:
                    live=True
                    ble.gap_advertise(150000,adv_data=ADV,resp_data=SCAN_RESP)
                    print('Live:', BLE_NAME, '| ESP32 bridge ready')
                send(out,raw)
                if count%4==1 and len(raw)==8 and raw[:2]==bytes([68,0]):
                    s,c,p=struct.unpack('<HHh',raw[2:])
                    print(count,s/100,'km/h',c/2,'rpm',p,'W',len(peers),'links')
            elif e==18 and a[1]==h[S]:
                if a[2] and a[2][0] in (1,255): granted=False
                send(status,a[2])
            elif e==1:
                peers.add(a[0])
                if owner is None: owner=a[0]
                print('App links',len(peers),'peer',a[0],'controller link',owner)
                if len(peers)<2: ble.gap_advertise(150000,adv_data=ADV,resp_data=SCAN_RESP)
            elif e==2:
                peers.discard(a[0])
                requests=[r for r in requests if r[0]!=a[0]]
                if confirming and confirming[0]==a[0]: confirming=None
                if a[0]==owner: raise RuntimeError('Controller left; restart bridge')
                ble.gap_advertise(150000,adv_data=ADV,resp_data=SCAN_RESP)
            elif e==3:
                peer,raw=a
                op=raw[0] if raw else 255
                print('CTRL',peer,hexlify(raw))
                previous=requests[-1] if requests else ((pending[0],pending[3]) if pending else None)
                if op in (5,17) and previous==(peer,raw):
                    print('Merged duplicate',hexlify(raw))
                elif len(requests)>=16:
                    raise RuntimeError('Control queue full')
                else:
                    requests.append((peer,raw))
            elif e==19 and a[1]==h[C]:
                raw=a[2]
                if not pending or len(raw)!=3 or raw[0]!=128 or raw[1]!=pending[1]:
                    raise RuntimeError('Unexpected trainer response')
                if raw[1]==0: granted=raw[2]==1
                if raw[2]==5 or (raw[1]==1 and raw[2]==1): granted=False
                print('TRAINER REPLY',hexlify(raw))
                confirming=(pending[0],time.ticks_ms())
                reply(pending[0],raw)
                pending=None
            elif e==20 and confirming and a[:2]==(confirming[0],ctrl):
                if a[2]: print('Indication status',a)
                confirming=None
            if e in (14,17) and todo:
                sub=todo.pop(0)
                cccd=found[sub]
                print('Subscribe',hex(sub),cccd)
                ble.gattc_write(src,cccd,bytes([2 if sub==C else 1,0]),1)
    finally:
        ble.irq(None)
        ble.active(False)

if __name__=='__main__':
    run()
