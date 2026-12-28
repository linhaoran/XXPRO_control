"""Offline trainer discovery experiment. The S3 only acts as a peripheral."""
import datetime, time, json, zipfile
from verify import ROOT, start

NAME='Think XX01-1004015'
CASES=['A FTMS','B FTMS + CSC + CPS','C FTMS + UUID128','D FTMS + CSC + CPS + UUID128']
def payload(name,profile=0):
    n=name.encode('ascii')
    flags=bytes.fromhex('020106')
    services=bytes.fromhex('0703261816181818' if profile&1 else '03032618')
    field=bytes((len(n)+1,9))+n
    extra=bytes.fromhex('11079ecadc240ee5a9e093f3a3b5c1fe406e') if profile&2 else b''
    adv=flags+services+field
    resp=extra+bytes.fromhex('06162618012000')
    assert len(adv)<=31 and len(resp)<=31
    return adv,resp

def source(name,profile=0):
    adv,resp=payload(name,profile)
    return (f'name={name!r}\nadv={adv!r}\nresp={resp!r}\n'+"""
import bluetooth as b,time,struct
ble=b.BLE()
ble.active(True)
try:
    ble.config(gap_name=name)
    u=b.UUID
    ((feat,out,rng,ctrl,status),)=ble.gatts_register_services(((u(0x1826),(
        (u(0x2acc),b.FLAG_READ),(u(0x2ad2),b.FLAG_NOTIFY),
        (u(0x2ad8),b.FLAG_READ),(u(0x2ad9),b.FLAG_WRITE|b.FLAG_INDICATE),
        (u(0x2ada),b.FLAG_NOTIFY))),))
    ble.gatts_write(feat,struct.pack('<II',0x4002,0x2008))
    ble.gatts_write(rng,struct.pack('<hhH',0,500,1))
    def irq(e,a):
        if e in (1,2,3):print('link event',e,a[0])
    ble.irq(irq)
    ble.gap_advertise(150000,adv_data=adv,resp_data=resp)
    print('READY',name)
    while True:time.sleep_ms(200)
finally:
    ble.irq(None)
    ble.active(False)
""").encode()

def scan(name,log,profile):
    import msvcrt
    t=start(source(name,profile))
    try:
        ready=False
        deadline=time.monotonic()+12
        while True:
            if t.serial.in_waiting:
                line=t.serial.readline().decode('utf8','replace').strip()
                print(line);log.append(line)
                if line=='READY '+name:
                    ready=True
                    print('重新打开智骑搜索页，等约 15 秒。看到本轮名称按 Y，搜不到按 N，显示旧名称按 C，Q 结束。')
                if any(x in line for x in ('Traceback','Error:','Guru Meditation','ESP-ROM:','\x04')):
                    raise RuntimeError('开发板异常，请检查日志')
            if not ready and time.monotonic()>deadline: raise RuntimeError('广播启动超时')
            if msvcrt.kbhit():
                k=msvcrt.getwch().lower()
                if k=='q' or (ready and k in ('y','n','c')):return k
            time.sleep(.04)
    finally:
        try:
            t.serial.write(b'\x03')
            time.sleep(.5)
            t.exit_raw_repl()
        finally:t.close()

def main(d_only=False):
    folder=ROOT/'results'
    folder.mkdir(exist_ok=True)
    path=folder/datetime.datetime.now().strftime('Discovery-%Y%m%d-%H%M%S.zip')
    if d_only: print('仅测试 D 组。关闭其他串口程序，看到 READY 后用 nRF Connect 查看尾号 15 的原始广播并截图。切回智骑后再按 Y/N。')
    else: print('请关闭真骑行台电源、MyWhoosh 和其他串口程序，保留 S3 的 USB 供电。仅搜索，不配对、不绑定。')
    input('准备好后按回车 ')
    rows=[]
    name=NAME
    for profile,label in enumerate(CASES):
        if d_only and profile!=3: continue
        if profile and not d_only:
            input('退出智骑搜索页，清除上轮列表后按回车开始下一组 ')
        print(label)
        adv,resp=payload(name,profile)
        print('本轮名称',name)
        row=dict(group=label,adv=adv.hex(),response=resp.hex(),name=name,log=[],result='未完成')
        rows.append(row)
        try:
            k=scan(name,row['log'],profile)
            row['result']={'y':'可见','n':'不可见','c':'旧名称','q':'提前结束'}[k]
            if k=='q':break
        except (Exception,KeyboardInterrupt) as e:
            row['log'].append(repr(e));print(repr(e));break
        finally:
            with zipfile.ZipFile(path,'w',zipfile.ZIP_DEFLATED) as z:
                z.writestr('discovery.json',json.dumps(rows,ensure_ascii=False,indent=2))
            print(path)
if __name__=='__main__':
    import sys
    main('--d-only' in sys.argv)
