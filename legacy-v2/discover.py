"""Temporary MicroPython FTMS test peripheral. No trainer connection."""
import struct

class Bike:
    def __init__(self):
        self.owner = None
        self.watts = 150
        self.running = True
        self.grade = 0

    def command(self, peer, raw):
        op = raw[0] if raw else 255
        status = None
        result = 1
        sizes = {0:1,1:1,5:3,7:1,8:2,17:7}
        if op not in sizes:
            result = 2
        elif len(raw) != sizes[op]:
            result = 3
        elif op == 0 and self.owner is None:
            self.owner = peer
        elif peer != self.owner:
            result = 5
        elif op == 1:
            self.__init__()
            status = b'\x01'
        elif op == 5:
            w = struct.unpack('<h',raw[1:])[0]
            if 0 <= w <= 500:
                self.watts = w
                status = b'\x08'+raw[1:]
            else:
                result = 3
        elif op == 7:
            self.running = True
            status = b'\x04'
        elif op == 8:
            if raw[1] in (1,2):
                self.running = False
                status = b'\x02'+raw[1:]
            else:
                result = 3
        elif op == 17:
            self.grade = struct.unpack('<h',raw[3:5])[0]/100
            status = b'\x12'+raw[1:]
        return bytes([128,op,result]),status

    def packet(self):
        return struct.pack('<HHHh',68,3000,164,self.watts) if self.running else struct.pack('<HHHh',68,0,0,0)

def run():
    import bluetooth as bt, time
    from binascii import hexlify
    ble = bt.BLE()
    ble.active(True)
    ble.config(gap_name='THINK XX01-1004')
    uid = bt.UUID
    service = (uid(0x1826),(
        (uid(0x2acc),bt.FLAG_READ),
        (uid(0x2ad2),bt.FLAG_NOTIFY),
        (uid(0x2ad8),bt.FLAG_READ),
        (uid(0x2ad9),bt.FLAG_WRITE | bt.FLAG_INDICATE),
        (uid(0x2ada),bt.FLAG_NOTIFY)))
    ((features,data,limits,control,state),) = ble.gatts_register_services((service,))
    ble.gatts_write(features,struct.pack('<II',0x4002,0x2008))
    ble.gatts_write(limits,struct.pack('<hhH',0,500,1))
    adv = b'\x02\x01\x06\x03\x03\x26\x18\x10\x09THINK XX01-1004\x06\x16\x26\x18\x01\x20\x00'
    assert len(adv) == 31
    bike = Bike()
    peers = set()
    def advertise():
        ble.gap_advertise(150000,adv_data=adv)
    def notify(handle,value):
        for peer in list(peers):
            try:
                ble.gatts_notify(peer,handle,value)
            except OSError as e:
                print('notify',peer,e)
    def irq(event,args):
        if event in (1,2):
            peer = args[0]
            if event == 1:
                peers.add(peer)
            else:
                peers.discard(peer)
                if peer == bike.owner:
                    bike.__init__()
            print('links',list(peers),'owner',bike.owner)
            if len(peers)<2:
                try:
                    advertise()
                except OSError as e:
                    print('advertise',e)
        elif event == 3 and args[1] == control:
            raw = ble.gatts_read(control)
            reply,status = bike.command(args[0],raw)
            print('CTRL',args[0],hexlify(raw),'reply',hexlify(reply),'W',bike.watts,'grade%',bike.grade)
            try:
                ble.gatts_indicate(args[0],control,reply)
            except OSError as e:
                print('indicate',e)
            if status:
                notify(state,status)
        elif event == 20 and args[2]:
            print('confirmation error',args[2])
    ble.irq(irq)
    try:
        advertise()
        print('THINK XX01-1004 ready | discovery only | Ctrl+C to stop')
        while True:
            pass  # Discovery only: never transmit simulated ride data.
            time.sleep_ms(500)
    finally:
        ble.irq(None)
        ble.active(False)

if __name__ == '__main__':
    run()

