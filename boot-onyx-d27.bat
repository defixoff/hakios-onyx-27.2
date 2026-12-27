@echo off
setlocal
title Darwin 27.2 (onyx) - 3-min GPU Boot
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0boot-onyx-d27.ps1" -SessionSec 180 %*
echo.
pause
