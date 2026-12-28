import bluetooth as bt
import time, struct

TARGET = b'think xx01-1004014'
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

def run():
    ble = bt.BLE()
    ble.active(True)
    events = []
    peers = set()
    uid = bt.UUID
    def irq(e,a):
        if e == 5:
            if match(bytes(a[4])):
                events.append((5,(a[0],bytes(a[1]))))
        elif e == 18:
            events.append((e,(a[0],a[1],bytes(a[2]))))
        # IRQ arguments can be reused immediately after return.
        elif e == 9:
            events.append((9,(a[0],a[1],a[2],a[3]==ftms)))
        elif e == 11:
            events.append((11,(a[0],a[1],a[2],a[3],a[4]==bike)))
        elif e == 13:
            events.append((13,(a[0],a[1],a[2]==desc)))
        elif e in (1,2,7,8):
            events.append((e,(a[0],)))
        elif e == 6:
            events.append((6,()))
        elif e in (10,12,14):
            events.append((e,(a[0],a[1])))
        elif e == 17:
            events.append((17,(a[0],a[1],a[2])))
    ftms,bike,desc=uid(0x1826),uid(0x2ad2),uid(0x2902)
    try:
        ble.config(gap_name=BLE_NAME)
        ((feat,out),) = ble.gatts_register_services(((uid(0x1826),((uid(0x2acc),bt.FLAG_READ),(uid(0x2ad2),bt.FLAG_NOTIFY))),))
        ble.gatts_write(feat,struct.pack('<II',0x4002,0))
        ble.irq(irq)
        print('Bridge v1.2 | Scanning for',TARGET)
        ble.gap_scan(15000,30000,30000,True)
        addr = src = service = handle = cccd = None
        last = time.ticks_ms()
        count = 0
        while True:
            if time.ticks_diff(time.ticks_ms(),last)>20000:
                raise RuntimeError('No trainer data for 20s')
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
                if a[4]: handle=a[2]
                elif handle and a[1]>handle: end=min(end,a[1]-1)
            elif e==12:
                if not handle: raise RuntimeError('No indoor bike data')
                print("2AD2 value",handle,"descriptor end",end)
                if end<=handle: raise RuntimeError('Empty descriptor range')
                # Include the value handle so a backend advancing past it
                # still sees the first descriptor. Filter results below.
                ble.gattc_discover_descriptors(src,handle,end)
            elif e==13:
                print("Descriptor",a[1],"is 2902",a[2])
                if a[0]==src and handle<a[1]<=end and a[2]:
                    cccd=a[1]
            elif e==14:
                if not cccd: raise RuntimeError('No CCCD')
                print("Enable 2AD2 notifications at",cccd)
                ble.gattc_write(src,cccd,b'\x01\x00',1)
            elif e==17:
                if a[2]: raise RuntimeError('Subscription failed',a[2])
                print('Subscribed, waiting for data')
            elif e==18 and a[:2]==(src,handle):
                raw=a[2]
                last=time.ticks_ms()
                count+=1
                if count==1:
                    ble.gap_advertise(150000,adv_data=ADV,resp_data=SCAN_RESP)
                    print('Live:', BLE_NAME)
                for peer in peers:
                    try: ble.gatts_notify(peer,out,raw)
                    except OSError as err: print('notify',err)
                if count%4==1:
                    if len(raw)==8 and raw[:2]==b'\x44\x00':
                        s,c,p=struct.unpack('<HHh',raw[2:])
                        print(count,s/100,'km/h',c/2,'rpm',p,'W',len(peers),'links')
                    else: print(raw)
            elif e in (1,2):
                if e==1: peers.add(a[0])
                else: peers.discard(a[0])
                print('App links',len(peers))
                if len(peers)<2: ble.gap_advertise(150000,adv_data=ADV,resp_data=SCAN_RESP)
    finally:
        ble.irq(None)
        ble.active(False)

if __name__=='__main__':
    run()
