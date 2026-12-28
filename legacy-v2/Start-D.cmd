@echo off
cd /d "%~dp0"
chcp 65001 >nul
"%USERPROFILE%\AppData\Local\Programs\Python\Python314\python.exe" -X utf8 -u check_discovery.py --d-only
pause

