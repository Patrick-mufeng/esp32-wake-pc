@echo off
rem 编译 SleepNow.exe（需要 .NET Framework，Windows 自带，无需安装）
rem
rem 版本号在 src/AssemblyInfo.cs 里（文件属性用），
rem src/SleepNow.cs 的 Version 常量（运行时 --version 用）。
rem 发 release 时两处一起改。
setlocal
set CSC=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe
if not exist "%CSC%" set CSC=%WINDIR%\Microsoft.NET\Framework\v4.0.30319\csc.exe
if not exist "%CSC%" (
    echo 找不到 csc.exe，需要 .NET Framework 4.x
    exit /b 1
)

"%CSC%" /nologo /target:winexe /optimize+ ^
    /reference:System.Windows.Forms.dll ^
    /reference:System.Drawing.dll ^
    /win32icon:"%~dp0moon.ico" ^
    /out:"%~dp0bin\SleepNow.exe" ^
    "%~dp0src\SleepNow.cs" ^
    "%~dp0src\Ui.cs" ^
    "%~dp0src\AssemblyInfo.cs"

if errorlevel 1 (
    echo 编译失败
    exit /b 1
)

rem 打印版本（从 AssemblyInfo.cs 取主版本号）
for /f "tokens=2 delims=()" %%v in ('findstr /C:"AssemblyVersion" "%~dp0src\AssemblyInfo.cs"') do set VER=%%v
echo Built: %~dp0bin\SleepNow.exe  v%VER%
