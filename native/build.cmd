@echo off
setlocal
cd /d "%~dp0"
set "TARGET=%~1"
if "%TARGET%"=="" set "TARGET=esp32s3"
if /I not "%TARGET%"=="esp32s3" if /I not "%TARGET%"=="esp32c3" exit /b 2
if not defined IDF_PATH (
 echo Open an ESP-IDF 5.5.2 terminal first.
 exit /b 1
)
set "MODE=%~2"
if "%MODE%"=="" set "MODE=bridge"
if /I not "%MODE%"=="bridge" if /I not "%MODE%"=="radio" exit /b 2
set "OUT=build-%TARGET%-%MODE%"
set "CONFIG=sdkconfig.%TARGET%.%MODE%"
set "DEFAULTS=sdkconfig.defaults"
if /I "%MODE%"=="radio" set "DEFAULTS=sdkconfig.defaults;sdkconfig.radio"
if /I "%~3"=="flash" goto flash
call idf.py -B "%OUT%" -DIDF_TARGET=%TARGET% -DSDKCONFIG=%CONFIG% "-DSDKCONFIG_DEFAULTS=%DEFAULTS%" -DXXPRO_RADIO_ONLY=OFF -DCOMPONENTS=main build
exit /b %errorlevel%
:flash
if "%~4"=="" exit /b 2
if not exist "%OUT%\xxpro_native.bin" exit /b 3
echo This will replace the board firmware. Back up flash first.
choice /C YN /N /M "Flash %TARGET% %MODE% on %~4? [Y/N] "
if errorlevel 2 exit /b 1
call idf.py -B "%OUT%" -DIDF_TARGET=%TARGET% -DSDKCONFIG=%CONFIG% "-DSDKCONFIG_DEFAULTS=%DEFAULTS%" -DCOMPONENTS=main -p "%~4" flash monitor
exit /b %errorlevel%
