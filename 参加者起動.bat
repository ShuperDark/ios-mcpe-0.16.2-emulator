@echo off
setlocal
rem The emulator built by the solution (Release), else the one built as a CMake folder (x64-release)
set "EXE=%~dp0out\build\vs-solution\iOS MCPE(v0.16.2) Emulator\Release\iOSMCPE-Emulator.exe"
if not exist "%EXE%" set "EXE=%~dp0out\build\x64-release\iOS MCPE(v0.16.2) Emulator\iOSMCPE-Emulator.exe"
if not exist "%EXE%" goto :noexe
for %%I in ("%EXE%") do set "EXEDIR=%%~dpI"
rem The second emulator (joins the host's LAN game): its own data folder, the host's game files, the game's ports moved
rem (both on one PC would use UDP 19132)
set "DATA=%LOCALAPPDATA%\iOS-MCPE-0.16.2-2"
set "APP=%LOCALAPPDATA%\iOS-MCPE-0.16.2\app\Payload\minecraftpe.app"
set EMU_NET_PORT_OFFSET=10
start "" /D "%EXEDIR%" "%EXE%" --data "%DATA%" --app "%APP%"

exit /b 0
:noexe
echo iOSMCPE-Emulator.exe was not found. Build the emulator first.
pause
exit /b 1
