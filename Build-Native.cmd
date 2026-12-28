@echo off
setlocal
cd /d "%~dp0native"
call build.cmd esp32s3
if errorlevel 1 exit /b 1
call build.cmd esp32c3
exit /b %errorlevel%
