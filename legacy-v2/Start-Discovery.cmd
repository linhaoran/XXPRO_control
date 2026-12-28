@echo off
cd /d "%~dp0"
set "MP=%USERPROFILE%\AppData\Local\Programs\Python\Python314\Scripts\mpremote.exe"
"%MP%" connect list
if errorlevel 1 goto end
set "PORT=COM11"
set /p "PORT=Enter S3 port [COM11] or Ctrl+C to cancel: "
"%MP%" connect %PORT% resume exec "import sys;print(sys.implementation);assert 'ESP32S3' in sys.implementation._machine.upper().replace('-','').replace(' ','')"
if errorlevel 1 goto end
echo Running temporarily in RAM. Ctrl+C to stop. Reset board to restore startup.
"%MP%" connect %PORT% run discover.py
:end
pause

