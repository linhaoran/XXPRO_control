@echo off
cd /d "%~dp0"
set "MP=%USERPROFILE%\AppData\Local\Programs\Python\Python314\Scripts\mpremote.exe"
"%MP%" connect list
"%MP%" connect COM11 resume exec "import sys;print(sys.implementation);assert 'ESP32S3' in sys.implementation._machine.upper().replace('-','').replace(' ','')"
if errorlevel 1 goto end
"%MP%" connect COM11 run bridge_v2.py
:end
pause
