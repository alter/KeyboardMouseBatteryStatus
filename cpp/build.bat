@echo off
rem Build the C++ version of battery-monitor (MSVC, x64)
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

if not exist "%~dp0out" mkdir "%~dp0out"

cl /nologo /std:c++20 /O2 /W4 /utf-8 /EHsc /DUNICODE /D_UNICODE ^
   "%~dp0src\main.cpp" "%~dp0src\hid_open.cpp" "%~dp0src\mchose.cpp" "%~dp0src\hidpp.cpp" "%~dp0src\icon.cpp" ^
   /Fo"%~dp0out\\" /Fe"%~dp0out\BatteryMonitor.exe" ^
   /link /SUBSYSTEM:WINDOWS

exit /b %ERRORLEVEL%
