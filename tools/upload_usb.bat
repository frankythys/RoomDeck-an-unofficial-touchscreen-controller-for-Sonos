@echo off
rem Puts RoomDeck with the updater on the board. Needed once; after that use upload_wifi.bat.
rem Usage: upload_usb.bat COM4
if "%1"=="" (echo Give the port of your board, for example: upload_usb.bat COM4 & pause & exit /b 1)
set FILES=%~dp0..\update_files
if not exist "%FILES%\roomdeck_firmware.bin" (echo Run make_update_files.py first. & pause & exit /b 1)
set ESPTOOL=%LOCALAPPDATA%\Arduino15\packages\esp32\tools\esptool_py\5.3.1\esptool.exe
if not exist "%ESPTOOL%" (echo esptool not found: %ESPTOOL% & pause & exit /b 1)
"%ESPTOOL%" --chip esp32s3 --port %1 --baud 921600 write-flash 0x0 "%FILES%\roomdeck_start.bin" 0xe000 "%FILES%\roomdeck_firmware.bin"
if errorlevel 1 (echo Upload failed. & pause & exit /b 1)
echo.
echo Done. Now press RESET on the board briefly.
pause
