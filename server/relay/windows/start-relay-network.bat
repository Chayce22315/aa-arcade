@echo off
rem spindle relay on every network this PC is on: friends on the same Wi-Fi, or players from the
rem internet with UDP port 47100 forwarded on your router (docs/ONLINE.md "Hosting on a Windows PC").
rem Windows asks once whether to let it through the firewall: allow it on private networks, and set
rem your home network to Private (Settings, Network & internet, its properties).
title spindle relay
cd /d "%~dp0"
spindle_relay.exe %*
if errorlevel 1 pause
