@echo off
chcp 65001 >nul
rem Create a "Sleep" shortcut on the Desktop with the moon icon
setlocal
set "HERE=%~dp0"
set "TARGET=%HERE%..\sleep-tool\bin\SleepNow.exe"
set "ICON=%HERE%..\sleep-tool\moon.ico"
set "LINK=%USERPROFILE%\Desktop\Sleep.lnk"

if not exist "%TARGET%" (
    echo SleepNow.exe not found: %TARGET%
    exit /b 1
)

powershell -NoProfile -Command "$ws = New-Object -ComObject WScript.Shell; $s = $ws.CreateShortcut('%LINK%'); $s.TargetPath = '%TARGET%'; $s.IconLocation = '%ICON%'; $s.WorkingDirectory = Split-Path '%TARGET%'; $s.Description = 'Sleep now'; $s.Save()"

if exist "%LINK%" (
    echo Created: %LINK%
) else (
    echo Failed to create shortcut
    exit /b 1
)
