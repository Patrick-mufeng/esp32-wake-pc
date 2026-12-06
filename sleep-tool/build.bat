@echo off
setlocal
set CSC=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe
if not exist "%CSC%" set CSC=%WINDIR%\Microsoft.NET\Framework\v4.0.30319\csc.exe
"%CSC%" /nologo /target:winexe /optimize+ /win32icon:"%~dp0moon.ico" /out:"%~dp0bin\SleepNow.exe" "%~dp0src\SleepNow.cs"
if errorlevel 1 exit /b 1
echo Built: %~dp0bin\SleepNow.exe
