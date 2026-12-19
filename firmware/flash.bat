@echo off
rem build + flash + monitor on COM3 (default), or: flash.bat [PORT]
set PORT=%1
if "%PORT%"=="" set PORT=COM3
call C:\esp\idf-env.bat python C:\Users\vlad\.espressif\python_env\idf5.5_py3.11_env\Scripts\idf.py -B build -p %PORT% -b 921600 flash monitor
