@echo off
setlocal
cd /d "%~dp0"
set "PY=%USERPROFILE%\AppData\Local\Programs\Python\Python314\python.exe"
set "MODE=radio"
if /I "%~1"=="bridge" set "MODE=bridge"
set "APP=xxpro_native.bin"
if /I "%MODE%"=="bridge" (
    if /I "%~2"=="48" set "APP=led48.bin"
    if /I "%~2"=="38" set "APP=led38.bin"
    if not "%~2"=="" if not "%~2"=="48" if not "%~2"=="38" goto usage
) else (
    if not "%~2"=="" goto usage
    if not "%~1"=="" if /I not "%~1"=="radio" goto usage
)
if not "%~3"=="" goto usage
set "FW=firmware\esp32s3\%MODE%"
if not exist "%FW%\%APP%" exit /b 1
echo XX PRO / ESP32-S3 N16R8 / %MODE% / esptool 5
echo Stop training and close all serial tools first.
"%PY%" -c "import sys,serial.tools.list_ports as lp;sys.exit(0 if any(p.device=='COM11' and p.serial_number=='5D01004109' and p.vid==0x1a86 and p.pid==0x55d3 for p in lp.comports()) else 1)"
if errorlevel 1 goto fail
choice /C YN /N /M "Replace existing firmware with %MODE% %APP% now? [Y/N] "
if errorlevel 2 exit /b 0
"%PY%" -m esptool --chip esp32s3 --port COM11 --baud 460800 write-flash 0x0 "%FW%\bootloader.bin" 0x8000 "%FW%\partition-table.bin" 0x10000 "%FW%\%APP%"
if errorlevel 1 goto fail
echo Flash completed. Ctrl+] to leave serial monitor.
"%PY%" -m serial.tools.miniterm COM11 115200 --dtr 0 --rts 0
exit /b %errorlevel%
:fail
echo Stopped. Check COM11, the board, esptool and the output above.
pause
exit /b 1

:usage
echo Usage: Flash-S3.cmd bridge [48 or 38] or Flash-S3.cmd radio
exit /b 2
