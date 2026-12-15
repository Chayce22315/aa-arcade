@echo off
rem spindle relay behind a playit.gg tunnel (docs/ONLINE.md "Hosting on a Windows PC").
rem It listens on this PC only (127.0.0.1): the playit app reaches it, nothing else on the network can.
rem Extra options go through, for example: start-relay-playit.bat --port 47200
title spindle relay (playit.gg)
cd /d "%~dp0"
spindle_relay.exe --bind 127.0.0.1 %*
if errorlevel 1 pause
