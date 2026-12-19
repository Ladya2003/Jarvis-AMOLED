@echo off
rem Flash JARVIS to the board. Usage: flash.bat [COM3]
setlocal
set PORT=COM3
if not "%~1"=="" set PORT=%~1

set ESPTOOL=
where esptool >nul 2>nul && set ESPTOOL=esptool
if not defined ESPTOOL where esptool.py >nul 2>nul && set ESPTOOL=esptool.py
if not defined ESPTOOL (
  echo esptool is not installed. Install it with:  pip install esptool
  exit /b 1
)

echo Flashing JARVIS to %PORT% ...
%ESPTOOL% --chip esp32s3 --port %PORT% --baud 921600 --before default_reset --after hard_reset write_flash --flash-mode dio --flash-freq 80m --flash-size 32MB 0x0 bootloader.bin 0x8000 partition-table.bin 0xf000 ota_data_initial.bin 0x20000 jarvis.bin
