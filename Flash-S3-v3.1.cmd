@echo off
setlocal
cd /d "%~dp0"
set "PY=D:\Tools\Espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe"
if not exist "%PY%" set "PY=%USERPROFILE%\AppData\Local\Programs\Python\Python314\python.exe"
if not exist "%PY%" set "PY=python"
"%PY%" "%~dp0native\flash_v31.py" esp32s3 %*
set "RC=%errorlevel%"
if not "%RC%"=="0" pause
exit /b %RC%
