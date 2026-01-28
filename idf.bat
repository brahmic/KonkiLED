@echo off
setlocal

set "IDF_PATH=C:\Espressif\frameworks\esp-idf-v5.5.2"
set "ESP_PYTHON=C:\Espressif\python_env\idf5.5_py3.11_env\Scripts"
set "ESP_GIT=C:\Espressif\tools\idf-git\2.44.0\cmd"

set "PATH=%ESP_PYTHON%;%ESP_GIT%;%PATH%"

call "%IDF_PATH%\export.bat" || exit /b %errorlevel%
cd /d "%~dp0"

python "%IDF_PATH%\tools\idf.py" %*