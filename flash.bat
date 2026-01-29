
@echo off
setlocal

call "idf.bat -C mpu_test -p COM3 flash monitor" || exit /b %errorlevel%
cd /d "%~dp0"

