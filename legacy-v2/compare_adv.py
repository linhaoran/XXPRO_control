"""Collect just the paired trainer's public BLE advertising fields."""
from verify import start, ROOT
import datetime
from pathlib import Path

SCAN = r"""
import bluetooth as bt, time
from binascii import hexlify
ble=bt.BLE()
ble.active(True)
state=[None,False]
cache={}
def irq(e,a):
    if e==6:
        state[1]=True
    if e!=5: return
    key=(a[0],bytes(a[1]))
    kind=a[2]
    raw=bytes(a[4])
    if state[0] is None and match(raw):
        state[0]=key
    if state[0] is not None and key!=state[0]: return
    if key not in cache:
        if len(cache)>=48: cache.pop(next(iter(cache)))
        cache[key]={}
    if raw: cache[key][kind]=raw
try:
    ble.irq(irq)
    ble.gap_scan(10000,60000,55000,True)
    t=time.ticks_ms()
    while not state[1] and time.ticks_diff(time.ticks_ms(),t)<12000:
        time.sleep_ms(50)
    ble.irq(None)
    if state[0] is None: print('NO_TARGET')
    else:
        for k,v in cache[state[0]].items():
            print('AIR',k,hexlify(v).decode())
    print('CONFIG 0',hexlify(ADV).decode())
    print('CONFIG 4',hexlify(SCAN_RESP).decode())
finally:
    ble.irq(None)
    ble.active(False)
"""
def program():
    # Use the actual configuration and name matcher, never run the bridge.
    pre=(ROOT/'bridge_v2.py').read_text(encoding='utf8').split('def check(',1)[0]
    if 'def match(' not in pre or 'def run(' in pre: raise ValueError('Unexpected bridge layout')
    return (pre+SCAN).encode()

def fields(data):
    names={1:'Flags',2:'UUID16 partial',3:'UUID16 complete',6:'UUID128 partial',7:'UUID128 complete',8:'Short name',9:'Name',10:'TX power',22:'Service data',25:'Appearance',255:'Manufacturer'}
    out=[]
    while data and data[0]:
        n=data[0]
        if n>=len(data):return out+['truncated field']
        typ=data[1]
        v=data[2:n+1]
        value=v.decode('utf8','replace') if typ in (8,9) else v.hex(' ')
        out.append(f'{typ:02x} {names.get(typ,"Other")} = {value}')
        data=data[n+1:]
    return out

def report(lines):
    rows=['XX PRO | AIR = trainer 14, CONFIG = bridge 15 (configured, not over the air)']
    seen=set()
    for line in lines:
        rows.append(line)
        if line.startswith(('AIR ','CONFIG ')):
            side,kind,raw=line.split()
            if side=='AIR':seen.add(kind)
            rows.extend('  '+f for f in fields(bytes.fromhex(raw)))
    if 'NO_TARGET' in lines:rows.append('未找到真机。确认通电且未被其他设备连接。')
    elif not seen:rows.append('未取得有效扫描记录，请检查上方错误。')
    elif '4' not in seen:rows.append('未单独收到扫描响应，不能据此断定该字段不存在。')
    return '\n'.join(rows)

def main():
    dest=ROOT/'results'/datetime.datetime.now().strftime('ADV-%Y%m%d-%H%M%S.txt')
    dest.parent.mkdir(exist_ok=True)
    lines=[]
    try:
        print('正在扫描尾号 14 的真机，约 10 秒。无需踩踏。')
        t=start(program())
        try:
            output,err=t.follow(timeout=22)
            lines.extend((output+err).decode('utf8','replace').splitlines())
            t.exit_raw_repl()
        finally:t.close()
    except Exception as e:lines.append(repr(e))
    result=report(lines)
    dest.write_text(result,encoding='utf-8-sig')
    print(result,'\n结果文件',dest)
if __name__=='__main__':main()
