@echo off
setlocal DisableDelayedExpansion
set "game=D:\games\Control"
if defined CSRM_GAME_DIR for %%G in ("%CSRM_GAME_DIR%") do set "game=%%~fG"
if not "%~1"=="" set "game=%~f1"

for %%F in (Control_DX11.exe xinput1_4.dll plugins\ControlMultiplayer.dll) do (
    if not exist "%game%\%%F" (
        echo Missing "%game%\%%F". Pass the Control installation folder as the first argument.
        goto failed
    )
)

set "common=-csrm-windowed -csrm-address=127.0.0.1 -csrm-frame-cap=60"
echo Starting the local Co-op host and waiting for its lobby...
powershell.exe -NoProfile -Command ^
    "$ErrorActionPreference = 'Stop';" ^
    "$exe = Join-Path $env:game 'Control_DX11.exe';" ^
    "$log = Join-Path $env:game 'ControlMultiplayer-host.log';" ^
    "$server = Start-Process $exe -WorkingDirectory $env:game -ArgumentList '%common% -csrm-host -csrm-mode=coop -csrm-start-level' -PassThru -NoNewWindow;" ^
    "$ready = '\[pid ' + $server.Id + '\].*lobby players: 1';" ^
    "for ($i = 0; $i -lt 240 -and -not $server.HasExited; $i++) {" ^
    "    if ((Get-Content -LiteralPath $log -Tail 20 -ErrorAction SilentlyContinue) -match $ready) { exit 0 };" ^
    "    Start-Sleep -Milliseconds 250" ^
    "}; exit 1"
if errorlevel 1 (
    echo Host lobby unavailable. Check "%game%\ControlMultiplayer-host.log".
    goto failed
)

rem At 60 FPS, 90 ms of outgoing client delay gives about 150 ms in-game ping.
start "" /D "%game%" "%game%\Control_DX11.exe" %common% -csrm-latency-ms=90 -csrm-join -csrm-auto-join
if errorlevel 1 goto failed
exit /b 0

:failed
pause
exit /b 1
