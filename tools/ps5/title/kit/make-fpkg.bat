@echo off
setlocal
title Silent Hill PC - PS5 fpkg
set "HERE=%~dp0"
set "GAME=%~1"
if "%GAME%"=="" set /p "GAME=Path of the PC game's folder (the one that holds gamedata): "
set "GAME=%GAME:"=%"
if "%GAME:~-1%"=="\" set "GAME=%GAME:~0,-1%"
rem The game's folder, or its gamedata folder itself.
set "DATA=%GAME%\gamedata"
if not exist "%DATA%\version.cfg" if exist "%GAME%\version.cfg" set "DATA=%GAME%"
if not exist "%DATA%\version.cfg" goto nodata

echo.
echo 1/4 Copying the game's data (the PC game's folder is not changed)...
robocopy "%DATA%" "%HERE%PPSA91999\gamedata" /E /XC /XN /XO /XD "%DATA%\cache" /NFL /NDL /NJH /NP
if errorlevel 8 goto copyfailed

rem The mods with their order and which are on (load_order.json), without backups of old versions.
for %%I in ("%DATA%\..") do set "MODS=%%~fI\mods"
echo.
if not exist "%MODS%\" goto nomods
echo 2/4 Copying the mods...
robocopy "%MODS%" "%HERE%PPSA91999\mods" /MIR /XD "avant-*" /XF "*.zip" /NFL /NDL /NJH /NP
if errorlevel 8 goto copyfailed
goto build
:nomods
echo 2/4 No mods folder beside gamedata: the fpkg is made without mods.

:build
echo.
echo 3/4 Making the fpkg. Do not close this window...
if not exist "%HERE%fpkg" mkdir "%HERE%fpkg"
if not exist "%HERE%temp" mkdir "%HERE%temp"
"%HERE%tool\ultrapkg-tool.exe" build "%HERE%PPSA91999" "%HERE%fpkg" --content-id UP9000-PPSA91999_00-SILENTHILLPC0000 --title-id PPSA91999 --title "Silent Hill PC UE" --temp "%HERE%temp" --no-ampr-index > "%HERE%fpkg-log.txt" 2>&1
if errorlevel 1 goto failed

echo.
echo 4/4 Checking the fpkg...
"%HERE%tool\ultrapkg-tool.exe" validate "%HERE%fpkg\UP9000-PPSA91999_00-SILENTHILLPC0000-A0100-V0100.pkg" >> "%HERE%fpkg-log.txt" 2>&1
if errorlevel 1 goto failed
echo.
echo Done: the .pkg file is in the fpkg folder.
goto end

:nodata
echo.
echo No version.cfg in "%DATA%".
echo Start the PC game once and import your disc first, then drop its folder here.
goto end
:copyfailed
echo.
echo The copy failed. Check the free space on the drive.
goto end
:failed
echo.
echo Failed. The reason is in fpkg-log.txt.
:end
echo.
pause
