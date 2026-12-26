@echo off
rem Sends a new version to the board over wifi. First on the screen:
rem Settings, at the bottom "Update over wifi", tap twice.
set FILE=%~dp0..\update_files\roomdeck_wifi.bin
if not exist "%FILE%" (echo Run make_update_files.py first. & pause & exit /b 1)
where curl.exe >nul 2>nul
if errorlevel 1 (echo curl.exe is missing: use upload_usb.bat with the USB cable. & pause & exit /b 1)
set ADDRESS=roomdeck.local
set CODE=
echo On the screen, choose Settings, at the bottom "Update over wifi", and tap twice.
echo.
set /p CODE=Code on the screen: 
:send
echo Sending to %ADDRESS% ...
curl.exe --noproxy "*" --connect-timeout 10 --max-time 300 --progress-bar -o "%TEMP%\roomdeck_answer.txt" -H "Expect:" -H "X-Code: %CODE%" --data-binary "@%FILE%" "http://%ADDRESS%/update"
if errorlevel 1 goto missed
echo.
type "%TEMP%\roomdeck_answer.txt"
del "%TEMP%\roomdeck_answer.txt" 2>nul
pause
exit /b 0
:missed
echo.
echo No connection with %ADDRESS%.
echo Type the address shown on the screen, or press Enter to try once more.
set /p ADDRESS=Address: 
goto send
