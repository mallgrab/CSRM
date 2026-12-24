@echo off
setlocal
set "game=D:\games\Control"
if exist "%~dp0Control_DX11.exe" set "game=%~dp0."
if not "%~1"=="" set "game=%~f1"

for %%F in (Control_DX11.exe xinput1_4.dll plugins\ControlMultiplayer.dll) do (
    if not exist "%game%\%%F" (
        echo Missing "%game%\%%F". Pass the Control installation folder as the first argument.
        goto failed
    )
)
pushd "%game%" || goto failed

rem Each peer delays outgoing packets by 75 ms for 150 ms round trip.
set "common=-csrm-windowed -csrm-address=127.0.0.1 -csrm-latency-ms=75 -csrm-frame-cap=60"
echo Starting the local Co-op host and waiting for its lobby...
powershell.exe -NoProfile -Command ^
    "$server = Start-Process .\Control_DX11.exe -ArgumentList '%common% -csrm-host -csrm-mode=coop -csrm-start-level' -PassThru -NoNewWindow;" ^
    "$ready = '\[pid ' + $server.Id + '\].*lobby players: 1';" ^
    "for ($i = 0; $i -lt 240 -and !$server.HasExited; $i++) {" ^
    "    if ((Get-Content .\ControlMultiplayer-host.log -Tail 20 -ErrorAction SilentlyContinue) -match $ready) { exit 0 };" ^
    "    Start-Sleep -Milliseconds 250" ^
    "}; exit 1"
if errorlevel 1 (
    echo Host lobby unavailable. Check "%game%\ControlMultiplayer-host.log".
    popd
    goto failed
)

start "" "Control_DX11.exe" %common% -csrm-join -csrm-auto-join
popd
exit /b 0

:failed
pause
exit /b 1
