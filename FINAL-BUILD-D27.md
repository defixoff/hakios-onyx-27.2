# Сборка портативного комплекта `darwin-27.2/final_build` (по образцу iOS 16.5 `D:\onyxios\final_build`)

Цель: создать самодостаточную папку `D:\onyxios\darwin-27.2\final_build\` со структурой, скриптами запуска (`start.bat`, `tools\*.ps1`, `fastboot.exe`) и образами Darwin 27.2 (`24B119`), полностью аналогичную `D:\onyxios\final_build\` для iOS 16.5.

## Ограничения (НЕ трогать)
- НЕ изменять и НЕ удалять файлы в `D:\onyxios\final_build\` (база iOS 16.5 — только читать/копировать).
- НЕ изменять и НЕ перезаписывать штатные образы в `D:\onyxios\darwin-27.2\build\` (`mach.development.bcm2837`, `root26-darwin.apfs`, `system27-prune.apfs`, `onyx-darwin27-boot.img`).
- НЕ запускать `fastboot` на реальное устройство (телефон не подключён).
- НЕ изменять исходный код ядра/драйверов и не запускать пересборку XNU.

## Целевая структура `D:\onyxios\darwin-27.2\final_build\`

```text
D:\onyxios\darwin-27.2\final_build\
├── hakios-kernel            <- копия D:\onyxios\darwin-27.2\build\onyx-p0.SaRugN\mach.development.bcm2837
├── root.apfs                <- копия D:\onyxios\darwin-27.2\build\onyx-metal27.5LDAtS\root26-darwin.apfs
├── system.apfs              <- копия D:\onyxios\darwin-27.2\build\system27-prune.apfs
├── onyx-boot.img            <- копия D:\onyxios\darwin-27.2\build\onyx-darwin27-boot.img
├── start.bat                <- адаптированный лаунчер Darwin 27.2 (UTF-8 без BOM, CRLF)
├── BUILD-INFO.txt           <- манифест версий, исходных путей и SHA256 всех 4 образов
├── logs\                    <- пустая папка для автосохранения логов сессий
├── screenshots\             <- пустая папка для скриншотов по [Enter]
└── tools\
    ├── AdbWinApi.dll        <- копия из D:\onyxios\final_build\tools\
    ├── AdbWinUsbApi.dll     <- копия из D:\onyxios\final_build\tools\
    ├── fastboot.exe         <- копия из D:\onyxios\final_build\tools\
    ├── mkpayload.ps1        <- копия из D:\onyxios\final_build\tools\ с пустым дефолтом $KernelVersion = ""
    ├── screenshot.ps1       <- копия из D:\onyxios\final_build\tools\
    └── session.ps1          <- копия из D:\onyxios\final_build\tools\
```

## Пошаговые инструкции для исполнителя

### Шаг 1. Создать каталоги и скопировать инструменты
Создать папки:
- `D:\onyxios\darwin-27.2\final_build`
- `D:\onyxios\darwin-27.2\final_build\tools`
- `D:\onyxios\darwin-27.2\final_build\logs`
- `D:\onyxios\darwin-27.2\final_build\screenshots`

Скопировать из `D:\onyxios\final_build\tools\` в `D:\onyxios\darwin-27.2\final_build\tools\`:
- `AdbWinApi.dll`
- `AdbWinUsbApi.dll`
- `fastboot.exe`
- `mkpayload.ps1`
- `screenshot.ps1`
- `session.ps1`

В `D:\onyxios\darwin-27.2\final_build\tools\mkpayload.ps1` заменить строку:
```powershell
    [string]$KernelVersion = "2.3.4-hakios-darwin22.5-sm8735-gb24c990c"
```
на:
```powershell
    [string]$KernelVersion = ""
```
(Для Darwin 27.2 `boot-onyx-d27.ps1` не пишет `kernel.ver` в XNUP, а пустой дефолт гарантирует, что старая строка `darwin22.5` не попадёт в payload.)

### Шаг 2. Скопировать 4 бинарных образа Darwin 27.2
Скопировать файлы:
1. `D:\onyxios\darwin-27.2\build\onyx-p0.SaRugN\mach.development.bcm2837` -> `D:\onyxios\darwin-27.2\final_build\hakios-kernel`
2. `D:\onyxios\darwin-27.2\build\onyx-metal27.5LDAtS\root26-darwin.apfs` -> `D:\onyxios\darwin-27.2\final_build\root.apfs`
3. `D:\onyxios\darwin-27.2\build\system27-prune.apfs` -> `D:\onyxios\darwin-27.2\final_build\system.apfs`
4. `D:\onyxios\darwin-27.2\build\onyx-darwin27-boot.img` -> `D:\onyxios\darwin-27.2\final_build\onyx-boot.img`

### Шаг 3. Создать `D:\onyxios\darwin-27.2\final_build\start.bat`
Записать файл в кодировке **UTF-8 (без BOM)** с переводами строк **CRLF** (`\r\n`).
Отличия от `D:\onyxios\final_build\start.bat` (iOS 16.5):
- `title HakiOS iOS 27.2 (Darwin 27.2) - Onyx Fastboot Launcher`
- Отдельные временные файлы, чтобы не конфликтовать с 16.5:
  - `PAYLOAD_FILE=%TEMP%\onyx-d27-hakios-payload.bin`
  - `FB_OUT=%TEMP%\onyx-d27-fb-out.txt`
  - `SYS_STAMP_FILE=%TEMP%\onyx-d27-last-system-apfs.stamp`
- `KVER` не передаётся (или не используется в `mkpayload.ps1`, вызов без `-KernelVersion`).
- Таймаут ожидания `xnuloader` в Stage 4 увеличен до `45` секунд (как в `boot-onyx-d27.ps1`).
- Заголовки и тексты обновлены на `iOS 27.2 (Darwin 27.2, 24B119)`, размер `system.apfs` указан как `3.98 ГБ`.
- `CMDLINE` строго соответствует `D:\onyxios\darwin-27.2\boot-onyx-d27.ps1`:
  - Без таймера (`SESSION_SEC=0`):
    `rd=md0 launchd_unsecure_cache=1 bootcpu=1 cpus=7 cpufreq=1 thermal=2 fast_boot=1 ddr=2 fb_flip=1 fb_scan=0 fb_scanout=0 fb_hz=60 fb_threads=6 buttons=1 touchscreen=1 backlight=2 bl_backend=dcs bl_level=850 wifi=1 wifi_again=1 wifi_irq=1 wifi_mac=02:87:35:0a:77:50 identity=7d89ac101327f80e epoch=%EPOCH% gpu=1 gpu_va=1 adreno_speed=11 gpu_hub_mhz=600 gpu_keep=2 gpu_recover=1 metal=1 metal_m2v=1 tu_autotune_algo=prefer_gmem tu_autotune_flags=big_gmem,tune_small tu_big_gmem=2`
  - С таймером (`SESSION_SEC>0`):
    то же самое + ` loader_return_after=%SESSION_SEC%`
- В меню по умолчанию Enter = `180` секунд (как в `boot-onyx-d27.ps1`; можно ввести `300`, `0` и т.д.).
- В конце Stage 6 добавлено предупреждение: если `xnuloader` был загружен из старой сборки iOS 16.5, нужно перезагрузиться в стоковый fastboot перед запуском Darwin 27.2.

Точное содержимое `D:\onyxios\darwin-27.2\final_build\start.bat`:

```bat
@echo off
setlocal EnableExtensions EnableDelayedExpansion
chcp 65001 >nul
title HakiOS iOS 27.2 (Darwin 27.2) - Onyx Fastboot Launcher

:: Enable ANSI/VT100 colors on Windows 10/11 consoles
powershell -NoProfile -Command "" >nul 2>&1
for /f %%a in ('echo prompt $E ^| cmd') do set "ESC=%%a"

set "C_RST=%ESC%[0m"
set "C_BOLD=%ESC%[1m"
set "C_DIM=%ESC%[90m"
set "C_CYAN=%ESC%[96m"
set "C_BLUE=%ESC%[94m"
set "C_GREEN=%ESC%[92m"
set "C_YELLOW=%ESC%[93m"
set "C_RED=%ESC%[91m"
set "C_WHITE=%ESC%[97m"

set "ROOT_DIR=%~dp0"
set "PAYLOAD_FILE=%TEMP%\onyx-d27-hakios-payload.bin"
set "FB_OUT=%TEMP%\onyx-d27-fb-out.txt"

set "T1=Проверка файлов сборки и fastboot"
set "T2=Сборка XNUP-образа (payload.bin)"
set "T3=Поиск устройства в режиме Fastboot"
set "T4=Загрузка загрузчика xnuloader (onyx-boot.img)"
set "T5=Передача system.apfs (3.98 ГБ) в RAM"
set "T6=Отправка ядра и запуск iOS 27.2"

:MAIN_MENU
cls
call :DRAW_HEADER
echo.
echo   %C_WHITE%Конфигурация:%C_RST% %C_CYAN%Darwin 27.2 (xnu-12377.121.6, 24B119) ^| 7 CPU ^| Adreno 825 (M2V/Turnip) ^| P0 RAMFS + Metal27%C_RST%
echo   %C_WHITE%Режим работы:%C_RST% %C_GREEN%Только RAM (ничего не прошивается, перезагрузка вернет Android)%C_RST%
echo.

:ASK_TIME
set "SESSION_INPUT="
set /p "SESSION_INPUT=  %C_YELLOW%Введите время сессии в секундах (Enter = 180, 0 = без таймера): %C_RST%"
if not defined SESSION_INPUT (
    set "SESSION_SEC=180"
    goto :TIME_OK
)
echo(%SESSION_INPUT%| findstr /r "^[0-9][0-9]*$" >nul
if not errorlevel 1 goto :PARSE_TIME
echo   %C_RED%[Ошибка] Введите целое число секунд, например 180, 300 или 0.%C_RST%
goto :ASK_TIME

:PARSE_TIME
for /f "tokens=* delims=0" %%N in ("%SESSION_INPUT%") do set "SESSION_SEC=%%N"
if not defined SESSION_SEC set "SESSION_SEC=0"

:TIME_OK
if "%SESSION_SEC%"=="0" (
    set "SESSION_LABEL=без таймера"
) else (
    set "SESSION_LABEL=%SESSION_SEC% сек."
)

for /f %%E in ('powershell -NoProfile -Command "[DateTimeOffset]::UtcNow.ToUnixTimeSeconds()"') do set "EPOCH=%%E"
if not defined EPOCH set "EPOCH=1796130000"

set "CMDLINE_BASE=rd=md0 launchd_unsecure_cache=1 bootcpu=1 cpus=7 cpufreq=1 thermal=2 fast_boot=1 ddr=2 fb_flip=1 fb_scan=0 fb_scanout=0 fb_hz=60 fb_threads=6 buttons=1 touchscreen=1 backlight=2 bl_backend=dcs bl_level=850 wifi=1 wifi_again=1 wifi_irq=1 wifi_mac=02:87:35:0a:77:50 identity=7d89ac101327f80e epoch=%EPOCH% gpu=1 gpu_va=1 adreno_speed=11 gpu_hub_mhz=600 gpu_keep=2 gpu_recover=1 metal=1 metal_m2v=1 tu_autotune_algo=prefer_gmem tu_autotune_flags=big_gmem,tune_small tu_big_gmem=2"

if "%SESSION_SEC%"=="0" (
    set "CMDLINE=%CMDLINE_BASE%"
) else (
    set "CMDLINE=%CMDLINE_BASE% loader_return_after=%SESSION_SEC%"
)

for %%i in (1 2 3 4 5 6) do (
    set "S%%i=WAIT"
    set "N%%i="
)
set "DETAIL_MSG=Инициализация запуска..."

:: ============================================================================
:: STAGE 1: Verify build files & locate fastboot
:: ============================================================================
set "S1=RUN"
set "DETAIL_MSG=Проверка наличия образов и fastboot.exe..."
call :RENDER_STAGES

for %%F in (hakios-kernel root.apfs system.apfs onyx-boot.img tools\mkpayload.ps1) do (
    if not exist "%ROOT_DIR%%%F" (
        set "S1=ERR"
        set "N1=не найден файл %%F"
        set "DETAIL_MSG=Отсутствует обязательный файл: %ROOT_DIR%%%F"
        goto :FAIL_EXIT
    )
)

set "FASTBOOT="
if exist "%ROOT_DIR%tools\fastboot.exe" set "FASTBOOT=%ROOT_DIR%tools\fastboot.exe"
if not defined FASTBOOT (
    for /f "delims=" %%P in ('where fastboot.exe 2^>nul') do (
        if not defined FASTBOOT set "FASTBOOT=%%P"
    )
)
if not defined FASTBOOT (
    set "S1=ERR"
    set "N1=fastboot.exe не найден"
    set "DETAIL_MSG=Не найден tools\fastboot.exe и fastboot в PATH."
    goto :FAIL_EXIT
)

set "S1=OK"
set "N1=все файлы на месте"

:: ============================================================================
:: STAGE 2: Pack XNUP payload
:: ============================================================================
set "S2=RUN"
set "DETAIL_MSG=Упаковка ядра, ramdisk и параметров в XNUP-контейнер..."
call :RENDER_STAGES

if exist "%PAYLOAD_FILE%" del /f /q "%PAYLOAD_FILE%" >nul 2>&1
powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT_DIR%tools\mkpayload.ps1" -Output "%PAYLOAD_FILE%" -Kernel "%ROOT_DIR%hakios-kernel" -Ramdisk "%ROOT_DIR%root.apfs" -Cmdline "%CMDLINE%" >"%FB_OUT%" 2>&1
if errorlevel 1 (
    set "S2=ERR"
    set "N2=ошибка упаковки"
    set "DETAIL_MSG=Не удалось собрать payload.bin."
    goto :FAIL_WITH_LOG
)
if not exist "%PAYLOAD_FILE%" (
    set "S2=ERR"
    set "N2=файл не создан"
    set "DETAIL_MSG=Скрипт mkpayload.ps1 не создал %PAYLOAD_FILE%."
    goto :FAIL_EXIT
)

set "S2=OK"
set "N2=готов"

:: ============================================================================
:: STAGE 3: Detect Fastboot device & inspect state
:: ============================================================================
set "S3=RUN"
set "DETAIL_MSG=Подключите телефон в режиме Fastboot по USB..."
call :RENDER_STAGES

:WAIT_FASTBOOT
set "FB_SERIAL="
set "FB_ENUM="
call :FIND_FASTBOOT_DEV
if defined FB_FOUND set "FB_SERIAL=%FB_FOUND%"
if not defined FB_SERIAL (
    timeout /t 1 /nobreak >nul
    goto :WAIT_FASTBOOT
)

set "DETAIL_MSG=Устройство %FB_SERIAL% обнаружено, опрос состояния..."
call :RENDER_STAGES

set "FB_PRODUCT="
set "FB_RESULT="
call :READ_FB_VARS

if /i "%FB_PRODUCT%"=="xnuloader" (
    echo(%FB_RESULT%| findstr /i /c:"running" >nul
    if not errorlevel 1 (
        set "DETAIL_MSG=Обнаружена активная сессия XNU, останавливаем (oem stop)..."
        call :RENDER_STAGES
        "%FASTBOOT%" oem stop >nul 2>&1
        set /a STOP_WAIT=0
        :WAIT_STOP
        timeout /t 1 /nobreak >nul
        set /a STOP_WAIT+=1
        call :READ_FB_VARS
        echo(%FB_RESULT%| findstr /i /c:"running" >nul
        if not errorlevel 1 (
            if !STOP_WAIT! lss 15 goto :WAIT_STOP
        )
    )
)

set "S3=OK"
if defined FB_PRODUCT (
    set "N3=%FB_SERIAL% (%FB_PRODUCT%)"
) else (
    set "N3=%FB_SERIAL%"
)

:: ============================================================================
:: STAGE 4: Boot xnuloader (onyx-boot.img) if not already resident
:: ============================================================================
if /i "%FB_PRODUCT%"=="xnuloader" (
    set "S4=SKIP"
    set "N4=уже активен (если от 16.5 — перезагрузите в fastboot)"
    goto :STAGE_5
)

set "S4=RUN"
set "DETAIL_MSG=Отправка onyx-boot.img в RAM через fastboot boot..."
call :RENDER_STAGES

"%FASTBOOT%" boot "%ROOT_DIR%onyx-boot.img" >"%FB_OUT%" 2>&1
if errorlevel 1 (
    set "S4=ERR"
    set "N4=ошибка fastboot boot"
    set "DETAIL_MSG=Команда fastboot boot onyx-boot.img завершилась с ошибкой."
    goto :FAIL_WITH_LOG
)

set /a BOOT_WAIT=0
:WAIT_XNULOADER
timeout /t 1 /nobreak >nul
set /a BOOT_WAIT+=1
set "FB_PRODUCT="
set "FB_ENUM="
call :FIND_FASTBOOT_DEV
if defined FB_FOUND set "FB_ENUM=%FB_FOUND%"
if defined FB_ENUM call :READ_FB_PRODUCT
if /i "%FB_PRODUCT%"=="xnuloader" (
    set "S4=OK"
    set "N4=загружен за %BOOT_WAIT% с"
    set "FB_RESULT="
    goto :STAGE_5
)
set "N4=ожидание xnuloader (%BOOT_WAIT%/45 с)"
set "DETAIL_MSG=Загрузка U-Boot и Darwin 27.2 xnuloader... (%BOOT_WAIT%/45 с)"
if !BOOT_WAIT! lss 45 (
    call :RENDER_STAGES
    goto :WAIT_XNULOADER
)

set "S4=ERR"
set "N4=таймаут 45 с"
set "DETAIL_MSG=Загрузчик xnuloader не ответил за 45 секунд."
goto :FAIL_EXIT

:: ============================================================================
:: STAGE 5: Stage system.apfs (skip only if resident in RAM AND unchanged on disk)
:: ============================================================================
:STAGE_5
set "SYS_STAMP_FILE=%TEMP%\onyx-d27-last-system-apfs.stamp"
set "CUR_SYS_STAMP="
for /f "delims=" %%Z in ('powershell -NoProfile -Command "$f=Get-Item -LiteralPath '%ROOT_DIR%system.apfs'; Write-Output ($f.Length.ToString() + ':' + $f.LastWriteTimeUtc.Ticks.ToString())"') do set "CUR_SYS_STAMP=%%Z"
set "LAST_SYS_STAMP="
if exist "%SYS_STAMP_FILE%" set /p "LAST_SYS_STAMP="<"%SYS_STAMP_FILE%"

set "SKIP_SYS=0"
if /i "%FB_PRODUCT%"=="xnuloader" (
    echo(%FB_RESULT%| findstr /i /c:"returned" /c:"hung" /c:"checkpoint" /c:"early-exception" >nul
    if not errorlevel 1 (
        if defined CUR_SYS_STAMP if "%CUR_SYS_STAMP%"=="%LAST_SYS_STAMP%" set "SKIP_SYS=1"
    )
)

if "%SKIP_SYS%"=="1" (
    set "S5=SKIP"
    set "N5=уже в RAM (быстрый старт)"
    goto :STAGE_6
)

set "S5=RUN"
set "DETAIL_MSG=Выделение окна памяти (fastboot oem ramdisk)..."
call :RENDER_STAGES

"%FASTBOOT%" oem ramdisk >"%FB_OUT%" 2>&1
if errorlevel 1 (
    set "S5=ERR"
    set "N5=ошибка oem ramdisk"
    set "DETAIL_MSG=Команда fastboot oem ramdisk завершилась с ошибкой."
    goto :FAIL_WITH_LOG
)

set "DETAIL_MSG=Передача system.apfs (3.98 ГБ) в RAM (это займет 25-60 сек)..."
call :RENDER_STAGES
echo.
"%FASTBOOT%" stage "%ROOT_DIR%system.apfs"
if errorlevel 1 (
    set "S5=ERR"
    set "N5=ошибка передачи system.apfs"
    set "DETAIL_MSG=Не удалось передать system.apfs через fastboot stage."
    goto :FAIL_EXIT
)

if defined CUR_SYS_STAMP >"%SYS_STAMP_FILE%" echo(%CUR_SYS_STAMP%
set "S5=OK"
set "N5=передан в RAM"

:: ============================================================================
:: STAGE 6: Stage payload & boot XNU
:: ============================================================================
:STAGE_6
set "S6=RUN"
set "DETAIL_MSG=Отправка payload.bin (ядро + root.apfs + cmdline)..."
call :RENDER_STAGES

"%FASTBOOT%" stage "%PAYLOAD_FILE%" >"%FB_OUT%" 2>&1
if errorlevel 1 (
    set "S6=ERR"
    set "N6=ошибка передачи payload"
    set "DETAIL_MSG=Не удалось передать payload.bin через fastboot stage."
    goto :FAIL_WITH_LOG
)

set "DETAIL_MSG=Запуск ядра Darwin 27.2 XNU (fastboot oem run)..."
call :RENDER_STAGES

"%FASTBOOT%" oem run >"%FB_OUT%" 2>&1
if errorlevel 1 (
    set "S6=ERR"
    set "N6=ошибка oem run"
    set "DETAIL_MSG=Команда fastboot oem run завершилась с ошибкой."
    goto :FAIL_WITH_LOG
)

if exist "%PAYLOAD_FILE%" del /f /q "%PAYLOAD_FILE%" >nul 2>&1
if exist "%FB_OUT%" del /f /q "%FB_OUT%" >nul 2>&1

set "S6=OK"
set "N6=iOS 27.2 запущена"
set "DETAIL_MSG=Все 6 стадий успешно выполнены."
call :RENDER_STAGES

echo.
echo   %C_GREEN%╔══════════════════════════════════════════════════════════════════════════╗%C_RST%
echo   %C_GREEN%║  iOS 27.2 (Darwin 27.2) запущена в RAM на вашем устройстве.             ║%C_RST%
echo   %C_GREEN%║  Холодный старт экрана блокировки (SpringBoard) занимает ~60-180 сек.   ║%C_RST%
echo   %C_GREEN%║  Нажмите Enter в любой момент, чтобы сохранить скриншот в screenshots\  ║%C_RST%
echo   %C_GREEN%║  Лог сессии автоматически сохраняется в папку logs\ после завершения.   ║%C_RST%
echo   %C_GREEN%║  ВАЖНО: не выполняйте reboot-bootloader из xnuloader.                   ║%C_RST%
echo   %C_GREEN%╚══════════════════════════════════════════════════════════════════════════╝%C_RST%
echo.

powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT_DIR%tools\session.ps1" -SessionSec %SESSION_SEC% -Fastboot "%FASTBOOT%" -ScreenshotsDir "%ROOT_DIR%screenshots" -ScreenshotScript "%ROOT_DIR%tools\screenshot.ps1" -LogsDir "%ROOT_DIR%logs"
if errorlevel 10 goto :MAIN_MENU
exit /b 0

:: ============================================================================
:: Subroutines
:: ============================================================================
:DRAW_HEADER
echo   %C_CYAN%╔══════════════════════════════════════════════════════════════════════════╗%C_RST%
echo   %C_CYAN%║%C_RST%  %C_BOLD%%C_WHITE%HakiOS iOS 27.2%C_RST%  %C_DIM%│%C_RST%  %C_CYAN%Xiaomi Redmi Turbo 4 Pro / POCO F7 (onyx, SM8735)%C_RST%  %C_CYAN%║%C_RST%
echo   %C_CYAN%╚══════════════════════════════════════════════════════════════════════════╝%C_RST%
exit /b 0

:RENDER_STAGES
cls
call :DRAW_HEADER
set /a DONE_CNT=0
for %%i in (1 2 3 4 5 6) do (
    if "!S%%i!"=="OK" set /a DONE_CNT+=1
    if "!S%%i!"=="SKIP" set /a DONE_CNT+=1
)
set /a PCT=DONE_CNT*100/6
set /a FILLED=DONE_CNT*4
set "BAR="
for /l %%b in (1,1,24) do (
    if %%b leq !FILLED! (
        set "BAR=!BAR!█"
    ) else (
        set "BAR=!BAR!░"
    )
)
echo.
echo   %C_WHITE%Сессия:%C_RST% %C_YELLOW%!SESSION_LABEL!%C_RST%    %C_WHITE%Прогресс:%C_RST% %C_CYAN%[!BAR!]%C_RST% %C_BOLD%!PCT!%%%C_RST% (%DONE_CNT%/6)
echo   %C_DIM%──────────────────────────────────────────────────────────────────────────%C_RST%
for %%i in (1 2 3 4 5 6) do (
    set "ST=!S%%i!"
    set "TT=!T%%i!"
    set "NN=!N%%i!"
    if "!ST!"=="OK"      set "BADGE=%C_GREEN%[ ГОТОВО   ]%C_RST%"
    if "!ST!"=="RUN"     set "BADGE=%C_YELLOW%[ В РАБОТЕ ]%C_RST%"
    if "!ST!"=="SKIP"    set "BADGE=%C_CYAN%[ ПРОПУСК  ]%C_RST%"
    if "!ST!"=="ERR"     set "BADGE=%C_RED%[ ОШИБКА   ]%C_RST%"
    if "!ST!"=="WAIT"    set "BADGE=%C_DIM%[ ОЖИДАНИЕ ]%C_RST%"
    if defined NN (
        echo   !BADGE!  %%i. !TT!  %C_DIM%— !NN!%C_RST%
    ) else (
        echo   !BADGE!  %%i. !TT!
    )
)
echo   %C_DIM%──────────────────────────────────────────────────────────────────────────%C_RST%
echo   %C_WHITE%Статус:%C_RST% %C_CYAN%!DETAIL_MSG!%C_RST%
exit /b 0

:FIND_FASTBOOT_DEV
set "FB_FOUND="
"%FASTBOOT%" devices >"%FB_OUT%" 2>nul
for /f "usebackq delims=" %%L in ("%FB_OUT%") do (
    if not defined FB_FOUND (
        for /f "tokens=1,*" %%A in ("%%L") do (
            if "%%B"=="" (
                set "FB_FOUND=fastboot"
            ) else if /i "%%A"=="Android" (
                set "FB_FOUND=fastboot"
            ) else (
                set "FB_FOUND=%%A"
            )
        )
    )
)
exit /b 0

:READ_FB_PRODUCT
set "FB_PRODUCT="
"%FASTBOOT%" getvar product >"%FB_OUT%" 2>&1
for /f "usebackq tokens=1,* delims=:" %%A in ("%FB_OUT%") do (
    for /f "tokens=*" %%K in ("%%A") do (
        if /i "%%K"=="product" (
            for /f "tokens=1" %%V in ("%%B") do set "FB_PRODUCT=%%V"
        )
        if /i "%%K"=="(bootloader) product" (
            for /f "tokens=1" %%V in ("%%B") do set "FB_PRODUCT=%%V"
        )
    )
)
if not defined FB_PRODUCT (
    if /i "%FB_SERIAL%"=="xnuloader" set "FB_PRODUCT=xnuloader"
    if /i "%FB_ENUM%"=="xnuloader" set "FB_PRODUCT=xnuloader"
)
exit /b 0

:READ_FB_VARS
call :READ_FB_PRODUCT
set "FB_RESULT="
if /i "%FB_PRODUCT%"=="xnuloader" (
    "%FASTBOOT%" getvar result >"%FB_OUT%" 2>&1
    for /f "usebackq tokens=1,* delims=:" %%A in ("%FB_OUT%") do (
        for /f "tokens=*" %%K in ("%%A") do (
            if /i "%%K"=="result" (
                for /f "tokens=* delims= " %%V in ("%%B") do set "FB_RESULT=%%V"
            )
            if /i "%%K"=="(bootloader) result" (
                for /f "tokens=* delims= " %%V in ("%%B") do set "FB_RESULT=%%V"
            )
        )
    )
)
exit /b 0

:FAIL_WITH_LOG
call :RENDER_STAGES
echo.
echo   %C_RED%Лог ошибки:%C_RST%
if exist "%FB_OUT%" type "%FB_OUT%"
goto :CLEANUP_FAIL

:FAIL_EXIT
call :RENDER_STAGES

:CLEANUP_FAIL
if exist "%PAYLOAD_FILE%" del /f /q "%PAYLOAD_FILE%" >nul 2>&1
if exist "%FB_OUT%" del /f /q "%FB_OUT%" >nul 2>&1
echo.
echo   %C_RED%Запуск прерван.%C_RST% Нажмите любую клавишу для выхода...
pause >nul
exit /b 1
```

### Шаг 4. Создать `D:\onyxios\darwin-27.2\final_build\BUILD-INFO.txt`
Записать манифест с:
- Датой сборки комплекта (`2026-12-20`)
- Исходными путями и SHA256-хешами для `hakios-kernel`, `root.apfs`, `system.apfs`, `onyx-boot.img`
- Примечанием, что `hakios-kernel` — это кандидат P0 (`onyx-p0.SaRugN`), `root.apfs` — кандидат Metal27 (`onyx-metal27.5LDAtS`), и что оба ещё требуют проверки на устройстве (для отката можно скопировать штатные файлы из `..\build\mach.development.bcm2837` и `..\build\root26-darwin.apfs`).

### Шаг 5. Добавить `/final_build/` в `D:\onyxios\darwin-27.2\.gitignore`
В конец `D:\onyxios\darwin-27.2\.gitignore` добавить:
```gitignore

# portable RAM-only launcher kit (contains 4 GiB system.apfs and binaries)
/final_build/
```
чтобы 4 ГБ образов не светились в `git status`.

### Шаг 6. Команды проверки (выполнить исполнителю)
1. Сверить SHA256 всех 4 скопированных образов с исходниками в `build\` (должны совпасть побайтно).
2. Проверить сухую упаковку XNUP через `tools\mkpayload.ps1` во временный файл `%TEMP%\test-d27-final-payload.bin`, проверить заголовок `XNUP` и размер, затем удалить временный файл.
3. Проверить `git -C D:\onyxios\darwin-27.2 status -sb` — убедиться, что `final_build/` игнорируется и не сломан статус репозитория.
4. Вывести итоговый список файлов в `D:\onyxios\darwin-27.2\final_build` и `final_build\tools`.
