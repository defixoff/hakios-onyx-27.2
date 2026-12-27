# Архив плана до анализа R1 · 21 декабря 2026

Снимок перед разбором 08-03-55. Команды, статусы и порядок действий здесь исторические. Для работы использовать [актуальный план](PERFORMANCE.md). Сохранены ранние P0, диагностика SIGTERM, R2/R3, P1 и таблица образов.

---

# План оптимизации и стабилизации `onyx` на Darwin 27.2 (`xnu-12377.121.6`)

Рабочая директория: `D:\onyxios\darwin-27.2\` (база: `oosexgang/hakios-xnu-kernel`, коммит `e72c3ed`).
Референсный апстрим: `https://github.com/melvincarroz/ios-hyper` (та же кодовая база `hakios-xnu-kernel`, актуальная на `2026-12-20`).
Базовый живой прогон для сравнения: `session-2026-12-20_21-55-53.txt` (`final_build` с ядром `onyx-p0.SaRugN` и root `onyx-metal27.5LDAtS`).

---

## Постоянный порядок обновления ядра и образов в final_build

После каждой успешной сборки обновления для запуска на onyx исполнитель заменяет соответствующие файлы в `D:\onyxios\darwin-27.2\final_build` до передачи комплекта пользователю. Цель — запуск новой версии обычным `final_build\start.bat`. Лаунчер читает файлы из своего каталога (строки 20, 86, 120, 199, 273). Копирование исходников в `sources` исключено из обязательных шагов. Каталог iOS 16.5 `D:\onyxios\final_build` не затрагивать.

| Обновлённый артефакт из каталога сборки | Файл, который заменяет исполнитель |
|---|---|
| `mach.development.bcm2837` | `final_build\hakios-kernel` |
| `root26-darwin.apfs` | `final_build\root.apfs` |
| `system27-prune.apfs` | `final_build\system.apfs` |
| `onyx-darwin27-boot.img` | `final_build\onyx-boot.img` |

1. Использовать конкретные результаты текущей сборки. Обновлять только затронутые файлы. Сохранить предыдущие версии для отката в отдельном каталоге `build` или проверить хеши уже имеющихся копий. Сохранить прежний манифест.
2. Проверить локально итоговую пару ядра и root через `-PackOnly` по команде ниже. Проверить файлы system и boot по результатам их сборки. Не выбирать сборку по времени изменения каталога. Не смешивать альтернативные варианты одного эксперимента.
3. Подготовить копии рядом с целевыми файлами, сверить размер и SHA-256 с оригиналами, заменить штатные файлы под именами из таблицы. Сверить хеши повторно. В `final_build\BUILD-INFO.txt` обновить дату, источник, размер, SHA-256, описание и пути для отката. При ошибке восстановить прежний комплект. Не удалять логи, снимки и инструменты.
4. Аппаратный прогон подтверждает стабильность уже подготовленного комплекта. До прогона указывать, что проверка на устройстве предстоит. Не оставлять готовое обновление только в `build` в ожидании проверки на телефоне.

### Текущий эксперимент P0-R

Пользователь выбрал **R1 для запуска через final_build/start.bat**. В 07-30-32 за 57 с перезапустился интерфейс. Для проверки влияния root оставить ядро P0+P1 и подменить только root целиком. R3 остаётся отдельным экспериментом после R1.

**R1 установлен 21 декабря.** Ядро `9C3A3CD6…`, root `C49430C3…`. Проверена штатная упаковка XNUP на 180 с, 45 941 400 байт. Предыдущий образ и манифест сохранены в `build/onyx-before-r1-7783383f-318b-4409-b053-6f6cff7408a7/`. Повторная установка не требуется.

### Установка R1 · Gemini 4 Neon Medium · выполнено

1. Из `D:\onyxios\darwin-27.2` проверить SHA-256 исходных файлов по таблице в конце. Текущий `final_build/root.apfs` должен совпасть с резервом `build/onyx-metal27-v2.NJ87BQ/root26-darwin.apfs` (2D39B5A1…). Проверить неизменное ядро 9C3A3CD6…. Сохранить `final_build/BUILD-INFO.txt` в новом уникальном каталоге `build/onyx-before-r1-<GUID>`. Использовать полные хеши. Не трогать iOS 16.5, другие образы, скрипты, логи и исходники.
2. Скопировать `build/onyx-metal27.5LDAtS/root26-darwin.apfs` во временный файл рядом с целевым, проверить 25 776 128 байт и C49430C3… по таблице. Проверка PackOnly этой пары уже прошла. Заменить `final_build/root.apfs` через `[IO.File]::Replace($stagedAbsolute,$targetAbsolute,$backupAbsolute)` с уникальным путём резервной копии в созданном каталоге. В манифесте обновить раздел 2, дату установки R1, примечание об активном root и путь отката к предыдущему root. Сохранить сведения об остальных образах, исходную дату сборки и P0 source snapshot. Отметить, что аппаратный прогон предстоит. При ошибке восстановить прежнюю пару root и манифеста.
3. Сверить размеры, SHA-256 и манифест после установки. Проверить локально штатную упаковку по `final_build/start.bat:65–70,120` через `final_build/tools/mkpayload.ps1` с CMDLINE_BASE, подставив текущий epoch и добавив loader_return_after=180. Вывод только в уникальный файл в TEMP, проверить код 0 и XNUP, удалить только собственный временный payload. Не запускать start.bat и команды USB. Сообщить результат и путь резерва.

**Локальные проверки завершены. Следующий шаг — R1 на телефоне.** [Отчёт, контрольные суммы и команды](P0-RESULTS.md). Пройдено 9 из 9 тестов анализатора и 4 из 4 проверок PackOnly. Оба старых лога ожидаемо отклонены. Сверены готовые ядра без пересборки. В проверенном [образе R3](build/onyx-r3.3jgXlv/root26-darwin.apfs) заменён только HakiosMetal, SHA-256 образа `F869F5E4C51AFA95B715AF2CE6F117BB260A6F9EB9A51EBFD41930447D201A56`. Повторно готовить R3 не требуется.

**P0-R открыт.** При проверке fastboot список устройств пуст. R1, R2 и R3 на устройстве не запускались. Не подтверждены стабильность UI, работа live-логов по USB и отсутствие отказов RAMFS за 180 с. После R1 получить полный лог, проверить выходы UI и отказы GPU по разделу ниже. При стабильном R1 перейти к R3, при повторении цикла — к R2. Неполный снимок требует получения итогового лога до выбора ветки.

Этот раздел уточняет порядок работ и заменяет старую команду выпуска ниже. Работать в `D:\onyxios\darwin-27.2`, HEAD `e72c3ed`. Входные хеши всех пяти образов из таблицы §2 сверены. Сохранить рабочие правки пользователя, загрузочные образы и каталог /root/m2v-v2. Не выполнять P1. Сохранить отчёт о фактических проверках в `P0-RESULTS.md`.

### 1. Исправить пропуск выходов UI

В 07-30-32 за 57,37 с шесть SIGTERM и пять SIGKILL. Строки `exec:` не попадают в RE_CRASH. В 21-55-53 одна пара повторяется трижды. Время и очередность выхода совместимы с несколькими причинами. Отправитель SIGTERM неизвестен.

В `tools/onyx_d27_report.py` рядом с RE_CRASH (17–19) добавить

```python
RE_UI_EXIT = re.compile(r"\bexec:\s+(backboardd|SpringBoard)\[(\d+)\]\s+ends by signal\s+(\d+)\b")
LIVE_MARKER = "== KERNEL LOG (the kernel is still running) =="
```

В parse_log_lines перед циклом (49–69) и в цикле до m_crash (86) соответственно добавить

```python
    live_snapshot = False
    ui_seen: set[tuple[str, int, int]] = set()
    ui_signal_exits: list[dict[str, Any]] = []
```

```python
        if LIVE_MARKER in line:
            live_snapshot = True
        m_exit = RE_UI_EXIT.search(line)
        if m_exit:
            proc, pid_s, sig_s = m_exit.groups()
            exit_key = (proc, int(pid_s), int(sig_s))
            if exit_key not in ui_seen:
                ui_seen.add(exit_key)
                ui_signal_exits.append(dict(process=proc, pid=exit_key[1], signal=exit_key[2]))
```

Источник маркера — `arch/arm64/boot/src/othercore.c:433`, compose_live_log. Учитывать отдельный файл за сессию. Не объединять итоговый лог и снимок. В вызов evaluate_strict и словарь результата (162–199) передать оба поля с теми же именами. В сигнатуре (202–218) добавить одноимённые keyword-only параметры тех же типов. Перед проверкой panic добавить

```python
    if ui_signal_exits:
        reasons.append(f"ui_signal_exits={len(ui_signal_exits)}")
    if live_snapshot:
        reasons.append("live_snapshot")
```

В format_text (255–272) вывести live_snapshot, число выходов отдельно по процессам и PID/сигнал. Сохранить crashes, старые проверки, CLI и отсутствие счётчика RAMFS как None. В `tools/test_onyx_d27_report.py:30–109` добавить к VALID_LOG проверки пустого результата, префикса времени, дублей kept lines, одинакового PID с разными сигналами и процессами, другого процесса, строки SIGKILL to, независимости от crash, снимка с маркерами завершения, обычного неполного файла, вывода текста и JSON, изоляции двух файлов. Выполнить обе команды шага 3 ниже. unittest должен вернуть 0, --strict по историческим логам 1. Проверить отдельно 1/1 и 6/5 в порядке backboardd/SpringBoard, live_snapshot False/True, обе пары crashes пустые. Проверить причины FAIL.

### 2. Сверить уже внесённые P0-1…4 и подготовить сравнение

* P0-1. Проверить `fs/ramfs/ramfs.c:265,353–365,381–420,480` по блокам ниже. Не увеличивать 256u повторно.
* P0-2 и P0-3. Проверить diff к HEAD для `0002-platform-arm64.patch:236–362,464–502,591–668`, `0004-mach.patch` (в т. ч. 551–605), `0005-vm.patch:142–165`, README, NOTICE и лицензии. У 0002 уже есть штатный rtclock.c, сверять именно добавления. Сверить SHA256SUMS и kernel.log из обоих build/onyx-perf-p0* в таблице внизу, проверить FAILED, fuzz и финальную линковку. Не дублировать патчи и сборку при подтверждённых готовых ядрах.
* P0-4. Сравнить SHA256 двух livelog.ps1, проверить fallback (30–35), разобрать каждый через `$tokens=$null; $errs=$null; [void][System.Management.Automation.Language.Parser]::ParseFile((Resolve-Path $path).Path,[ref]$tokens,[ref]$errs); if ($errs) { throw $errs }`. Не запускать бесконечный опрос.
* Подготовить R3 офлайн по шагу 2 ниже в новых каталогах. Это только подготовка, запуск R3 зависит от R1. При несовпадении содержимого остановить эту ветку. Сверить единственную разницу с новым root, модуль, Turnip, права и ссылки. Указать полный путь и хеш. Для R1, R2, R3 и ядра только P0 с rOld проверить сухую упаковку. Взять переменные из шага 1, для каждой пары задать $kernel и $rootImage и запустить

```powershell
$pack = Join-Path $env:TEMP ("onyx-p0-" + [guid]::NewGuid().ToString() + ".bin")
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\boot-onyx-d27.ps1 -KernelPath $kernel -RootPath $rootImage -SessionSec 180 -Cpus 7 -ForceSystem -PackOnly $pack
if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $pack)) { throw "PackOnly failed" }
Get-FileHash -LiteralPath $pack
Remove-Item -LiteralPath $pack
```

### 3. Аппаратная проверка

При отсутствии устройства записать блокировку и точную команду R1. Загрузки только после подтверждения готовности оператора, по одной, согласно дереву решений ниже. Без flash, reboot и oem stop. Не собирать диагностическое ядро и не менять обработку сигналов до результатов R1/R2. Для условного диагностического frontend в шаге 3 ниже использовать копию скрипта с REPO_ROOT, указывающим на исходный darwin-27.2, и SRC_HM (строка 37), указывающим на отдельную копию. В ней перед фильтром в цикле fgets (3154–3167) вставить `if (strncmp(line, "metal2vulkan: render-loss ", sizeof("metal2vulkan: render-loss ") - 1) == 0) { hm_print("stderr: %s", line); continue; }`. Не менять исходный модуль. Если скрипт повторно собрал соседние dylib, брать только проверенный HakiosMetal и упаковывать как R3 из копии текущего дерева. Выпуск возможен только по критериям P0-R. Отсутствие свежего лога не считать PASS.

## P0-R • 21 декабря 2026 • цикл перезапусков интерфейса

**Приоритет выше прежнего P0 и P1.** Сохранить исходную пару в build для воспроизведения. До изоляции сбоя не менять тайминги GPU, PLL, число ядер, частоту дисплея, RAMFS или обработку сигналов. Сборка 20 декабря с 21:55 — контроль для сравнения, у неё тоже был сбой.

### Что видно в журналах

[07-30-32](final_build/logs/session-2026-12-21_07-30-32.txt) совпадает с присланным файлом по SHA256. Номера строк соответствуют выводу rg -n. Сравнение с [21-55-53](final_build/logs/session-2026-12-20_21-55-53.txt) учитывает повторные секции kept lines. В обоих cmdline одинаковые параметры, кроме epoch. Размеры XNUP в hex согласуются с локальными сборками. Сам лог не содержит хешей отправленных образов.

| Признак | 20 декабря | 21 декабря |
|---|---|---|
| Ядро / ramdisk, строки 2–3 | 13354e8 / 1895000 | 133b028 / 154c000 |
| Доступный интервал по tl: h at | 179,45 с | 57,37 с, строки 527–2605 |
| backboardd, уникальные SIGTERM | 1, PID 34, строка 4104 | 6, PID 34, 96, 135, 162, 169, 200, строки 971, 1917, 2105, 2319, 2409, 2596 |
| SpringBoard, уникальные SIGKILL | 1, PID 30, строки 4155, 4172 | 5 от runningboardd[29], строки 1834, 2029, 2211, 2348, 2477 |
| Конец сессии | expired и END OF LOG, строки 6282, 8020 | Строка 19 указывает на снимок работающего ядра. Нет итогового буфера и маркера конца |

Adreno 825 создаётся у всех шести экземпляров backboardd, впервые в строке 897. После начала прогрева (901) первый процесс заканчивается по сигналу 15 (971). При следующем старте backboardd (1827) runningboardd завершает SpringBoard (1834–1835), далее стартует новый SpringBoard (1837). Время между первыми и последними завершениями backboardd около 50 с, по ближайшим отсчётам tl. Финальная строка про Bluetooth появилась уже после шестого SIGTERM. Ошибки replicatord и pivtoken требуют отдельного разбора. Из этого снимка нельзя сделать вывод о возврате по таймеру, перезагрузке, отсутствии проблем RAMFS на 180 с или количестве swap по полному kernel message buffer. См. arch/arm64/boot/src/othercore.c:425–445, compose_live_log и final_build/tools/session.ps1:96–139,163–215.

### Основная гипотеза и способ отличить её от внешнего SIGTERM

* В /root/m2v-v2/AdrenoMetal/NativeRenderServer.h для iOS выбран backboardd. В NativeBridgeMetalFrontend.mm:5363–5367 путь refuse при MadeBeforeRecovery вызывает endRenderServerAfterGpuLoss. На 5963–5970 его также вызывают после completed handlers при !self.failedLocally и коде 11. В bridge/NativeMetalObjects.rs:2890–2899 это CommandBufferError::DeviceLost. На 745–751 первый вызов планирует kill(getpid(), SIGTERM) через 500 мс. В прежнем frontend тоже есть такой механизм. Даже подтверждённый код 11 ещё не указывает, почему потерян контекст.
* Поле from 0xffff... в сообщении ends by signal — адрес возврата в ядре, не PID. В kernel/patches/0006-bsd-process.patch:1355–1365,1492–1508 psignal_internal пишет отправителя только для SIGKILL. Прямого сообщения о DeviceLost, MadeBeforeRecovery или инициаторе SIGTERM в этом снимке нет. Источник сигнала пока неизвестен.
* Периодический опрос статуса Metal в components/metal/plugin/plugin/HakiosMetalCA.m:3231 начинается после sleep(5). Процессы завершаются раньше. NBLOG зависит от NMB_LOG_STDERR, а перенаправление stderr на 3140–3172 фильтрует сообщения. Отсутствие такой строки не исключает потерю контекста.
* В сравнении содержимого APFS 107 → 109 путей. Изменились lib/HakiosMetal.bundle/HakiosMetal (26 869 312 → 17 970 480 байт), lib/libhakios-sb.dylib и etc/inject.conf. Добавлены libhakios-heicpng и libhakios-storage. Сам libvulkan_freedreno.dylib идентичен. Оба SHA256SUMS показывают прежние HakiosMetalCA.m и libhakios-metal.a, разные frontend.o и libadreno_metal_bridge.a. Вместе с root поменялось ядро, поэтому виновник не установлен.

### Проверяемая причина отказа GPU в контрольной сессии

В [полном логе 21-55-53](final_build/logs/session-2026-12-20_21-55-53.txt#L7553) в 566,753502 с есть отказ `HakiosGPU: a submission of 135 command buffers in 671 buffers: not taken`. В `drivers/iokit/BoardGPU.cpp:2147–2149` kMsmGemSubmit вызывает HakiosGPUUserClient::submit. Проверка на 1694–1698 возвращает kIOReturnBadArgument, так как 135 > GPU_SUBMIT_CMDS (128, строка 229), тогда как 671 укладывается в GPU_SUBMIT_BOS (8192, строка 243). Отказ происходит до copyin, gGPULock, вызова hakios_gpu_submit (1847) и пути восстановления при нулевом fence. Драйвер не передал эту заявку на GPU. Увеличение лимита меняет размер двух массивов на стеке ядра (1689–1690). Не менять их, разбиение команд, барьеры и fence. До ветки A8xx в `drivers/board/adreno.c:3852–3858` и проверки места в кольце в `drivers/board/adreno_a8xx.c:2967–2987` эта заявка не дошла.

По строкам 3639, 4104–4105 SIGTERM PID 34 находится между отметками 566,486214 и 567,487450 с. Единица `tl: h at` — микросекунда по `drivers/board/thermal.c:195–196`. При немедленном вызове обработчика потери контекста расчётное время сигнала 567,253502 с укладывается в это окно. Порядок событий внутри окна, клиент запроса и преобразование ошибки в DeviceLost не установлены. Лимит в 128 объясняет конкретный отказ. Связь с перезапусками ещё проверяется.

В 07-30-32 строки 1894, 2089, 2309, 2404, 2546 показывают для последних поверхностей номера GPU submission 2, 3, 4, 5, 6. В 21-55-53 до первого SIGTERM номера достигли 342 (3752). Это выборочные записи для поверхностей. Не трактовать их как число кадров или число отказов. В полном логе запись об отказе находится только после начала kernel message buffer (7065), в утреннем снимке этой секции нет. Отсутствие такой записи в снимке не исключает ранние отказы.

Для **каждого полного** R1/R2/R3 дополнительно выполнить в PowerShell, где $log — путь к итоговому файлу

```powershell
rg -an 'kernel message buffer|HakiosGPU: a submission of|gpu-submit-reject|render-loss|exec: (SIGTERM to backboardd|backboardd\[[0-9]+\] ends|SpringBoard\[[0-9]+\] ends)|loader_return_after expired|END OF LOG' $log
python -B tools/onyx_d27_report.py --strict $log
```

Если по дереву решений шага 1 потребуется диагностическое ядро, в отдельной копии `drivers/iokit/BoardGPU.cpp` внутри существующего `if (gpuRefusalSaid())` на 1695 перед IOLog добавить только этот блок. Оставить один вызов ограничителя (233–242), исходный IOLog и return. fPid и fName характеризуют клиента при открытии (812–814).

```cpp
uint64_t reject_ns;
absolutetime_to_nanoseconds(mach_absolute_time(), &reject_ns);
hakios_tl("gpu-submit-reject client=%s[%d] cmds=%u bos=%u at_us=%llu\n",
    fName, fPid, request->nr_cmds, request->nr_bos, reject_ns / 1000);
```

Сопоставить для одного PID отказ → render-loss с причиной → SIGTERM с контекстом отправителя → выход. Проверять порядок в основной секции, исключить повторные kept lines. Если PID другой или цепочка неполна, не приписывать отказ backboardd. Не выпускать изменение лимита на основании одной корреляции.

### Шаг 1. Контрольная загрузка без замены файлов

После установки R1 пользователь запускает `final_build/start.bat` из штатного fastboot на одном onyx после окончания активной сессии. Нажать Enter для 180 с и дождаться итогового лога в `final_build/logs`. При обнаружении активной сессии лаунчер вызывает oem stop (164–166). Команды ниже предназначены для отдельного воспроизведения через PowerShell, по одной. Повторять R1 через PowerShell после запуска BAT не требуется.

```powershell
Set-Location D:\onyxios\darwin-27.2
$kOld = '.\build\onyx-p0.SaRugN\mach.development.bcm2837'
$rOld = '.\build\onyx-metal27.5LDAtS\root26-darwin.apfs'
$kNew = '.\build\onyx-perf-p0p1.20261220-2210\mach.development.bcm2837'
$rNew = '.\build\onyx-metal27-v2.NJ87BQ\root26-darwin.apfs'
Get-FileHash $kOld,$rOld,$kNew,$rNew
# R1. Текущее ядро, предыдущий root. Единственное изменение относительно 07-30-32.
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\boot-onyx-d27.ps1 -KernelPath $kNew -RootPath $rOld -SessionSec 180 -Cpus 7 -ForceSystem
# R2. Предыдущая пара для контроля при сохранении цикла в R1.
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\boot-onyx-d27.ps1 -KernelPath $kOld -RootPath $rOld -SessionSec 180 -Cpus 7 -ForceSystem
```

Контроль SHA256 по порядку выше — префиксы 5FDB62D8, C49430C3, 9C3A3CD6, 2D39B5A1. Не использовать вместо rOld файл build/root26-darwin.apfs от 7 декабря. При running скрипт с явным KernelPath откажется останавливать чужую сессию. Не обходить проверку. Логи скрипта находятся в logs/darwin27-*.log. При устойчивом R1 выполнить шаг 2, при сбое R1 и устойчивом R2 исследовать изменения ядра, начиная с сравнения с ядром без P1. Если цикл повторился на обеих парах, собрать диагностику сигнала до смены других параметров.

### Шаг 2. Заменить только модуль Metal в копии нового root

Для Gemini 4 Neon Medium после подтверждения. Не перезаписывать каталоги сборок. Использовать готовый модуль с SHA256 0228252c6f9ca2f16b57783c6ad12bfdfb957f09fc41c1a1f048ad33dccdea70. Не пересобирать мост из движущейся рабочей копии. В WSL под root

```bash
set -euo pipefail
cd /mnt/d/onyxios/darwin-27.2
umask 077
W=$(mktemp -d /root/onyx-r3.XXXXXX)
OUT=$(mktemp -d "$PWD/build/onyx-r3.XXXXXX")
BASE=build/onyx-metal27.5LDAtS/HakiosMetal
MOD=lib/HakiosMetal.bundle/HakiosMetal
echo "0228252c6f9ca2f16b57783c6ad12bfdfb957f09fc41c1a1f048ad33dccdea70  $BASE" | sha256sum -c -
cp -a /root/onyx-metal27-v2.3F4WLj/tree "$W/tree"
test ! -e "$W/tree/fw/network"
test ! -e "$W/tree/etc/ssh/dropbear_ed25519_host_key"
7z x -y "-o$W/current" build/onyx-metal27-v2.NJ87BQ/root26-darwin.apfs >/dev/null
diff -qr --no-dereference "$W/current" "$W/tree"
install -m 0755 "$BASE" "$W/tree/$MOD"
python3 -B tools/apfs/mkapfs.py -z --plain fw -o "$OUT/root26-darwin.apfs" "hakios=$W/tree"
7z x -y "-o$W/check" "$OUT/root26-darwin.apfs" >/dev/null
diff -qr --no-dereference "$W/tree" "$W/check"
cmp "$BASE" "$W/check/$MOD"
sha256sum "$OUT/root26-darwin.apfs"
```

Прервать при любом несовпадении. Для R3 взять команду R1, изменить только RootPath на фактический файл из OUT. R3 сравнивать с 07-30-32 на новом ядре. Если R3 убирает цикл, подозрение на новый мост усиливается. Если R1 устойчив, а R3 нет, проверить отдельно libhakios-sb.dylib, затем изменения inject.conf. Сопоставлять одинаковые окна в первые 60 с и отдельно полные сессии.

### Шаг 3. Телеметрия и критерии приёмки

1. В tools/onyx_d27_report.py:17,49–86,162–231 добавить независимый от RE_CRASH сбор `exec: (backboardd|SpringBoard)\[(\d+)\] ends by signal (\d+)` через search. Ключ в пределах файла — имя, PID и сигнал. Сохранить прежние поля crashes. Возвращать ui_signal_exits и live_snapshot, добавлять причину отказа strict при любом таком выходе и при незавершённом снимке. Вывести поля в format_text. Проверить tools/test_onyx_d27_report.py на дублях основной секции и kept lines. Ожидание для вчерашнего лога 1/1, для утреннего 6/5 даже если crashes пусты.
2. Если потребуется диагностическое ядро, в kernel/patches/0006-bsd-process.patch:1492–1508 расширить условие печати до `p != PROC_NULL && (signum == SIGKILL || (signum == SIGTERM && strcmp(proc_best_name(p), "backboardd") == 0))`. В snprintf заменить литерал SIGKILL на %s и передать первым аргументом формата `signum == SIGTERM ? "SIGTERM" : "SIGKILL"`. Не менять доставку сигнала и логику завершения. Сохранить число строк hunk либо пересчитать заголовки. Собрать в отдельный OUT по разделу сборки ниже, сверить результат в bsd/kern/kern_sig.c:2075. current_proc — контекст вызова, при отложенной доставке не всегда исходный отправитель.
3. В диагностическом варианте frontend различить вызовы на 5366 и 5970. Внести в отдельную копию /root/m2v-v2/AdrenoMetal/NativeBridgeMetalFrontend.mm параметр `const char *cause` для endRenderServerAfterGpuLoss, передавать литералы MadeBeforeRecovery и DeviceLost-11 соответственно. Один раз после ending.exchange и до dispatch_after записать в stderr `fprintf(stderr, "metal2vulkan: render-loss pid=%d cause=%s\n", getpid(), cause);`. В HakiosMetalCA.m:3167 для строки с префиксом metal2vulkan: render-loss сделать отдельную ветку hm_print до отсева по числу строк. Не отключать kill, не продлевать ожидание, не подавлять ошибки. Сохранить исходные компоненты и тайминги. Для сборки использовать команду clang++ external/metal2vulkan/build.sh:84–86 с копией A и отдельным out/frontend.o, копию неизменного /root/m2v-v2/out/libadreno_metal_bridge.a и `M2V_OUT="$W/out" bash tools/onyx-metal27-v2-candidate.sh`. Проверить состав итогового root по шагу 2. Положительное подтверждение пути — строка render-loss и последующий SIGTERM того же PID. Если инициатор другой, проверять его журнал.
4. Проверки из darwin-27.2

```powershell
python -B -m unittest discover -s tools -p test_onyx_d27_report.py
python -B tools/onyx_d27_report.py --json --strict final_build/logs/session-2026-12-20_21-55-53.txt final_build/logs/session-2026-12-21_07-30-32.txt
```

Оба исторических лога должны дать отказ. Для закрытия P0-R нужны полные сессии, видимый стабильный интерфейс с вводом и блокировкой/разблокировкой, отсутствие повторных выходов системных процессов, паник, отказов RAMFS и SQLite full. Отдельно проверить таймер и END OF LOG. Ранний живой снимок не заменяет финальный лог.

---

## 0. Исторический уровень (живой лог `2026-12-20_21-55-53`)

| Метрика | Результат | Комментарий |
|---|---|---|
| Длительность сессии | `180 с`, `expired=True`, `panic=False` | Чистый возврат в `xnuloader` по таймеру |
| Строки hakios: crash, SpringBoard / backboardd | 0 / 0, nil_url=False | Было по одному завершению по сигналу. Устранение сбоя PosterUI этим прогоном не доказано |
| `Adreno 825` + `Metal2Vulkan` | `OK`, `m2v_denied=False`, `flip_buffers=3`, `swap5=True` | Приватный кэш шейдеров работает, экран блокировки достигнут |
| SQLite | `sqlite_full=False` (`0` ошибок) | Было `32–782` до P0 |
| Термоконтроль / Тач / Wi-Fi | `thermal=75.8°C`, `NT38771 THP`, `wifi_radio=True` | Все базовые подсистемы активны |
| **RAMFS** | **`failures_min=64`**, `primary=128`, `shared-ok=32`, `shared-fail` не отмечен | Прежний анализатор пропускал завершения по SIGTERM и SIGKILL |

### Жёсткие ограничения (НЕ трогать)
- **НЕ** менять `D:\onyxios\final_build\` (рабочая база iOS 16.5).
- **НЕ** перезаписывать штатные резервные копии `build\mach.development.bcm2837` и `build\root26-darwin.apfs`. Новые сборки складывать в отдельные каталоги. Обновлять соответствующие файлы в `final_build\` после локальных проверок.
- **НЕ** переносить из `ios-hyper` файлы `drivers/board/PeachRsn.c`, `PeachRx.c`, `pk.c` — это драйвер WCN7850 («Peach») для Xiaomi 17 Pro Max; на `onyx` (SM8735) используется WCN6750 (`drivers/board/wifi.c` + `drivers/iokit/BoardWLAN.cpp`).
- **НЕ** переносить коммит `824fac39` (`ramfs_mark`) — он относится к flash-backed `/private/var` с дельта-коммитом, которого нет в нашем RAM-only `fs/ramfs/ramfs.c`.
- **НЕ** включать `rtclock.c`-часть из `arm64-hotpath-cache-idle` (в `ios-hyper` `68d7f49a` она намеренно исключена, т.к. ядра ждут в retention-состоянии прошивки).

---

# ПРИОРИТЕТ P0 (Немедленно: 0 ошибок RAMFS + ускорение XNU + защита VM + live-логи)

## P0-1. Обнуление последних 64 отказов RAMFS (`fs/ramfs/ramfs.c`)

### Причина бага
В логе `session-2026-12-20_21-55-53.txt`:
- Первичный kmem_alloc вернул kr=3 (KERN_NO_SPACE). fs/ramfs/ramfs.c:381 использует KMA_PAGEABLE без KMA_DATA. Не добавлять KMA_DATA, это вызывает assert на arm64.
- В 618.211 с shared-ok достиг 32. Это накопительный счётчик успешных повторов. Текущее число занятых резервных slabs не выведено. Исчерпание лимита вероятно, но не доказано.
- С 618.212 до 649.197 с отмечено минимум 64 отказа. В сборке 21 декабря уже установлен предел 256. Короткий снимок не позволяет принять новую настройку.

### Целевой файл и строки
- `D:\onyxios\darwin-27.2\fs\ramfs\ramfs.c`: строки `264`, `275`, `387–392`.

### Пошаговое изменение (было -> стало)
1. Рядом с `#define RAMFS_SLAB_PAGES 128u` (строка `264`) добавить константу:
```c
#define RAMFS_SLAB_PAGES        128u    /* 2 MB a slab */
#define RAMFS_SHARED_RETRY_MAX  256u    /* up to 512 MB fallback in KMA_DATA_SHARED (still bounded by ramfs quota) */
```
2. В `ramfs_page_alloc` (строка `388`) заменить `32u` на `RAMFS_SHARED_RETRY_MAX`:
```c
		if (kr == KERN_NO_SPACE) {
			lck_mtx_lock(&ramfs_slab_lock);
			if (ramfs_shared_retries < RAMFS_SHARED_RETRY_MAX) {
				ramfs_shared_retries++;
				slab->shared_retry = true;
			}
			lck_mtx_unlock(&ramfs_slab_lock);
```
3. **Не трогать:** счётчик `ramfs_shared_retries`, функцию `ramfs_release_retry()`, телеметрию `ramfs_alloc_event()` и логику `ramfs_zeros()`.

---

## P0-2. Патчи производительности ядра XNU из `ios-hyper` (`68d7f49a`)

### Что даёт
Коммит `68d7f49a` (`kernel: the interface first, and less cache and unmapping work`) переносит в Darwin 27.2 три проверенных патча UniXNU:
1. **`arm64-ui-critical-tg-ageout`** (`0004-mach.patch`): thread groups `backboardd`, `SpringBoard` и work intervals рендер-сервера удерживают максимальный interactivity score планировщика, а ожидающие потоки равномерно стареют (меньше микрофризов UI при фоновой нагрузке).
2. **`arm64-hotpath-cache-idle`** (`0002-platform-arm64.patch`, без `rtclock.c`): инвалидация I-cache по линиям на PIPT и пропуск лишнего flush для non-cacheable отображений.
3. **`arm64-pmap-remove-batch`** (`0002-platform-arm64.patch`): пакетное снятие отображений `pmap` по 128 страниц за проход (сильно снижает накладные расходы при завершении/запуске процессов и работе `ReportCrashService`).

### Целевые файлы
- `D:\onyxios\darwin-27.2\kernel\patches\0002-platform-arm64.patch`
- `D:\onyxios\darwin-27.2\kernel\patches\0004-mach.patch`
- `D:\onyxios\darwin-27.2\kernel\patches\README.md`
- `D:\onyxios\darwin-27.2\NOTICE.md` + `LICENSES/other/BSD-2-Clause-Patent` (для лицензионной чистоты)

### Пошаговые действия для исполнителя
1. Выгрузить diff коммита `68d7f49a` из `https://github.com/melvincarroz/ios-hyper/commit/68d7f49a.patch`.
2. Применить изменения к `kernel/patches/0002-platform-arm64.patch` и `kernel/patches/0004-mach.patch` (проверить `git apply --check`; при смещении контекста в `.patch`-файлах — перенести соответствующие hunks вручную, **не удаляя** существующие hunks `onyx`).
3. Убедиться, что при сборке в `/root/xnu-12377-darwin27` (`kernel/build.sh`) все патчи `kernel/patches/000*.patch` применяются без `FAILED` и без `fuzz > 2`.
4. **Не трогать:** `kernel/patches/0001-build.patch` (там подключены драйверы `onyx`, включая `nt38771.c` и `adreno_a8xx.c`).

---

## P0-3. Защита VM от паники при копировании пустой части shared region (`1ab3bd35`)

### Причина
На `DEVELOPMENT`-ядре `vm_remap()` с копированием записи shared region без объекта паникует на ассерте `!src_map->mapped_in_other_pmaps` в `vm_map.c` (проявляется при запуске тяжёлых сторонних приложений).

### Целевой файл
- `D:\onyxios\darwin-27.2\kernel\patches\0005-vm.patch` (`+26` строк)

### Пошаговые действия для исполнителя
1. Выгрузить `https://github.com/melvincarroz/ios-hyper/commit/1ab3bd35.patch`.
2. Перенести hunk для `osfmk/vm/vm_map.c` в `D:\onyxios\darwin-27.2\kernel\patches\0005-vm.patch`.
3. Проверить чистое применение патча на `/root/xnu-12377-darwin27` при сборке ядра.

---

## P0-4. Живой просмотр лога ядра на Windows во время работы iOS (`b0b9bb46`)

### Что даёт
Скрипт `tools/ios-hyper/windows/livelog.ps1` из `ios-hyper` (`113` строк) позволяет видеть лог ядра в реальном времени на Windows по USB, не дожидаясь окончания таймера `loader_return_after`.

### Целевые файлы
- `D:\onyxios\darwin-27.2\tools\livelog.ps1`
- `D:\onyxios\darwin-27.2\final_build\tools\livelog.ps1`

### Пошаговые действия для исполнителя
1. Скачать `https://raw.githubusercontent.com/melvincarroz/ios-hyper/main/tools/ios-hyper/windows/livelog.ps1` в `D:\onyxios\darwin-27.2\tools\livelog.ps1` и скопировать в `D:\onyxios\darwin-27.2\final_build\tools\livelog.ps1`.
2. Проверить синтаксис PowerShell (`[System.Management.Automation.Language.Parser]::ParseFile(...)` без ошибок) и убедиться, что скрипт умеет находить `fastboot.exe` рядом в `tools\fastboot.exe` (при необходимости добавить fallback-поиск `$PSScriptRoot\fastboot.exe`).

---

## Проверка и выпуск P0 (обязательные команды для исполнителя)

```bash
# В WSL (Ubuntu, /mnt/d/onyxios/darwin-27.2):
OUT="build/onyx-perf-p0.$(date +%Y%m%d-%H%M)"
mkdir -p "$OUT"
XNU_SRC=/root/xnu-12377-darwin27 \
XNUDEPS=/root/xnu-12377-hakios-deps \
THEOS=/root/theos \
kernel/build.sh 2>&1 | tee "$OUT/kernel.log"

cp /root/xnu-12377-darwin27/BUILD/obj/mach.development.bcm2837 "$OUT/mach.development.bcm2837"
sha256sum "$OUT/mach.development.bcm2837" > "$OUT/SHA256SUMS"
```

```powershell
# В Windows PowerShell (D:\onyxios\darwin-27.2):
# 1. Проверить сухой упаковкой XNUP через boot-onyx-d27.ps1:
powershell -NoProfile -ExecutionPolicy Bypass -File .\boot-onyx-d27.ps1 `
  -KernelPath ".\build\<OUT>\mach.development.bcm2837" `
  -RootPath ".\final_build\root.apfs" `
  -PackOnly "$env:TEMP\test-p0-perf.bin"
Remove-Item "$env:TEMP\test-p0-perf.bin" -Force

# 2. Заменить обновлённые файлы в final_build и обновить BUILD-INFO.txt по разделу в начале плана.

# 3. После прогона на телефоне проверить лог строгим анализатором:
python .\tools\onyx_d27_report.py --strict .\final_build\logs\<новый-лог>.txt
```

**Критерий приёмки P0 на телефоне:**
- `onyx_d27_report.py --strict` возвращает **`PASS`** (`ramfs_failures_min=0`, `SpringBoard=0`, `backboardd=0`, `sqlite_full=False`, `m2v_denied=False`, `panic=False`).

---

# ПРИОРИТЕТ P1 (Графика без фризов, 8 ядер CPU, userland-фичи iOS 27)

## P1-1. Обновление графического стека: `metal2vulkan 13d88d6e` + `AdrenoMetal bfb49d4`

### Что даёт (коммиты `ios-hyper`: `b6cd1ea1`, `d97c8e71`, `b06c7441`, `bf37120e`, `1c4c0157`)
- Новый движок `metal2vulkan 13d88d6e` + `AdrenoMetal bfb49d4`: **устраняет заикания/фризы первого запуска** (first-use stutter) и ускоряет холодный старт SpringBoard.
- Кэширование отклонённых драйвером пайплайнов (`d97c8e71`) — Turnip больше не тратит время на повторную компиляцию заведомо неподдерживаемых шейдеров.
- Поддержка `[[stitchable]]` + `CIKernelMetalLib.h` (`b06c7441`, `bf37120e`) — чинит Core Image и фото-обои.
- Поддержка старых сэмплеров Metal 1.x (`1c4c0157`).

### Важное предостережение
- Наша сборка `HakiosMetal.bundle` использует `tools/onyx-metal27-candidate.sh` (см. [ONYX-METAL27.md](ONYX-METAL27.md)) с сохранением текущего Turnip (`libvulkan_freedreno.dylib`, `a8xx`) и приватным кэшем `/private/var/tmp/m2v/<uid>`.
- При переносе `external/metal2vulkan/` из `ios-hyper` **обязательно сохранить**:
  1. Исправление пути кэша шейдеров (чтобы `iconservicesagent` и другие демоны не получали `PermissionDenied` на `/private/var/tmp/m2v`).
  2. Совместимость ABI с нашим `libvulkan_freedreno.dylib` (`a8xx`, `0x44030000`) и `drivers/iokit/BoardGPU.cpp` (селектор `0x7d` и отказ на `MSM_PARAM_EN_VM_BIND`).
- Собирать строго в отдельный кандидат `build/onyx-metal27-v2.*/root26-darwin.apfs` с контрольной сверкой 107 файлов APFS через `7z`, как в `tools/onyx-metal27-candidate.sh`.

---

## P1-2. Проверка и оптимизация `fb_hz` / 120 Гц и FPS на Adreno 825

### Текущее состояние
Сейчас в `final_build/start.bat` и `boot-onyx-d27.ps1` стоит `fb_hz=60`, `fb_flip=1`, `fb_threads=6` (3 буфера `0xfc800000`, `0xfd600000`, `0xfe400000`).

### План
1. После прохождения P0 (с `68d7f49a` и `0` ошибок RAMFS) и P1-1 (новый M2V) снять замер времени холодного старта SpringBoard и стабильности кадров на `fb_hz=60`.
2. Отдельным тестом проверить `fb_hz=120` (как на iOS 16.5 `v60`) с контролем температуры (`thermal=2`, `trip 70.0 C`) и отсутствием пропусков VSYNC в `MiniIOMobileFramebuffer`.
3. **Не трогать** параметры `fb_scan=0 fb_scanout=0` без отдельной проверки DPU v10 `VIG0`/`CTL0`.

---

## P1-3. Режим энергосбережения (`72e8c440` — Low Power Mode)

### Что даёт
Переключатель Low Power Mode в iOS ограничивает частоты CPU (EPSS) и GPU (Adreno), снижая нагрев ниже `70°C` при длительных сессиях.

### Целевые области
- Проверить дифф коммита `72e8c440` в `ios-hyper` на совместимость с нашим `drivers/board/cpufreq.c` и `drivers/board/adreno_a8xx.c` перед переносом.

---

## P1-4. Поддержка всех 8 ядер CPU (`cpus=8`)

### Текущее состояние
Сейчас `onyx` работает с `bootcpu=1 cpus=7` (1 ядро зарезервировано под `xnuloader` / USB-обслуживание).

### Предостережение
- Коммит `3315ca9d` в `ios-hyper` (`arch/arm64/boot/src/run.c`) добавляет чтение блока UFS для режима нативного UFS (`block_enabled`, `ufshc.c`) без `bootcpu=`.
- В нашем RAM-only режиме (`rd=md0`, возврат в `xnuloader` по `loader_return_after` и снятие скриншотов/логов по USB) **нельзя** отключать `bootcpu=1`, не проверив заранее, сохраняется ли работа `fastboot oem log` / `oem screenshot` / `oem stop`.
- Поэтому переход на `cpus=8` выполнять **только после** проверки, нужен ли он при RAM-only или только при переходе на UFS/dual-boot.

---

## P1-5. Userland-фиксы и функции iOS 27 из `ios-hyper`

Выполняются пакетом при следующей пересборке `root26-darwin.apfs` (после P1-1):
1. **Обои:** `9692d35d` (превью Home Screen в настройках обоев) + `03f786e8` (сохранение фото-обоев: HEIC -> PNG).
2. **Настройки / Фото / App Store:**
   - `09473e12` — страница «Хранилище iPhone» в Настройках.
   - `47da1369` — заглушка `AppleCredentialManager` (открываются альбомы «Скрытые» и «Недавно удалённые» в Фото).
   - `75823d12` — загрузка вкладки Arcade в App Store.
3. **Видео (VideoToolbox через FFmpeg):** коммиты `01abb76b`, `efd0b9f5`, `0b3371a4`, `870dd63a`, `c82e0017` (`video/vtparavirt.c`) — воспроизведение видео в приложениях и Safari.
4. **AirPlay / Control Center / Твики:**
   - `56c56c4c` (`airplayd` — поиск приёмников AirPlay в сети).
   - `0b1d1789` (статус Bluetooth в Пункте управления).
   - `6cebc7cb`..`c3cf3360` (ElleKit / Choicy / Sileo — опционально, отдельным образом).

---

## Порядок выполнения (дорожная карта)

1. **Этап A (P0)** — проверить уже внесённые P0-1…4, выполнить P0-R с отдельными кандидатами, поставить выбранное обновление в final_build и подтвердить на телефоне полный прогон 180 с и `onyx_d27_report.py --strict` = `PASS`.
2. **Этап B (P1-1 + P1-2):** Сборка нового `metal2vulkan 13d88d6e` + `AdrenoMetal bfb49d4` в отдельный `root26-darwin.apfs` → тест на телефоне (холодный старт + плавность + `fb_hz=120`).
3. **Этап C (P1-3 + P1-5):** `Low Power Mode` (`72e8c440`), `VideoToolbox` (`vtparavirt.c`), фиксы обоев/Настроек/Фото/AirPlay.
4. **Этап D (P1-4, опционально):** `cpus=8` (при переходе на нативное хранилище / без потери USB-логов).

---

## Текущий статус реализации P0 / P1 и состав сборки (на 2026-12-21)

> **Важно:** после прогона `2026-12-21_07-30-32` выявлена регрессия `P0-R` (цикл перезапусков `backboardd`/`SpringBoard`, см. раздел выше). Ниже зафиксировано, что именно уже изменено в репозитории и какие образы сейчас лежат в `final_build\` и `build\`.

### 1. Сводка изменений по пунктам плана

| Пункт | Статус | Что сделано / какие файлы изменены | Примечание |
|---|---|---|---|
| **P0-1** (RAMFS fallback cap) | **В коде и ядре** | `fs/ramfs/ramfs.c`: добавлен `RAMFS_SHARED_RETRY_MAX 256u` (вместо `32u`), `ramfs_release_retry()` и телеметрия не трогались | Требует подтверждения полной 180 с сессией (в `07-30-32` только ранний 57 с снимок) |
| **P0-2** (XNU perf `68d7f49a`) | **В коде и ядре** | `kernel/patches/0002-platform-arm64.patch` (`arm64-hotpath-cache-idle` без `rtclock.c`, `arm64-pmap-remove-batch`), `kernel/patches/0004-mach.patch` (`arm64-ui-critical-tg-ageout`), `kernel/patches/README.md`, `NOTICE.md`, `LICENSES/other/BSD-2-Clause-Patent` | Применилось и собралось чисто в XNU |
| **P0-3** (VM guard `1ab3bd35`) | **В коде и ядре** | `kernel/patches/0005-vm.patch` (`osfmk/vm/vm_map.c`: сняты dev-ассерты `!src_map->mapped_in_other_pmaps`), `kernel/patches/README.md` | Применилось и собралось чисто в XNU |
| **P0-4** (Live USB-логи `b0b9bb46`) | **Готово** | `tools/livelog.ps1`, `final_build/tools/livelog.ps1` (добавлен fallback-поиск `fastboot.exe` рядом со скриптом) | Синтаксис PowerShell проверен (`0` ошибок) |
| **P1-1** (`metal2vulkan 13d88d6e` + `AdrenoMetal bfb49d4`) | **В коде и rootfs** | `external/metal2vulkan/{build.sh,metal2vulkan-13d88d6e.patch,adrenometal-bfb49d4.patch,Cargo.lock,ios16-compat.h}`, `tools/onyx-metal27-v2-candidate.sh`; собраны `/root/m2v-v2/out/{frontend.o,libadreno_metal_bridge.a}` и новый `HakiosMetal` (приватный кэш в `HakiosMetalCA.m` и `libvulkan_freedreno.dylib` `a8xx` сохранены) | **Подозревается в `P0-R`** — требуется изоляция шагами R1/R3 из `P0-R` |
| **P1-2** (`fb_hz` 60/120 Гц) | **Готово в скрипте** | `boot-onyx-d27.ps1`: добавлен параметр `-FbHz` (дефолт `60`, `PackOnly` с `-FbHz 120` прошёл, `fb_scan=0 fb_scanout=0` не трогались) | Замер на телефоне после закрытия `P0-R` |
| **P1-3** (Low Power Mode `72e8c440`) | **В коде, ядре и rootfs** | Ядро: `drivers/board/thermal.c` (`sysctl kern.hakios.low_power`, `low_power_steps=5`). Userland: `components/power/sb_lowpower.c`, `darwin/userland/inj26.sh` → вшит в `libhakios-sb.dylib` | Работает поверх `hakios_thermal_step()` |
| **P1-4** (`cpus=8`, `3315ca9d`) | **Отложено** | Без изменений — оставлено `bootcpu=1 cpus=7` | `3315ca9d` только для UFS-режима загрузчика; отключение `bootcpu=1` сломает USB `oem log` / `livelog.ps1` |
| **P1-5a** (Фото: Hidden / Recently Deleted `47da1369`) | **В коде и ядре** | `drivers/iokit/MiniAppleCredentialManager.cpp`, `drivers/iokit/GenericARMPE.cpp`, `drivers/iokit/MiniDrivers.h`, `kernel/patches/0001-build.patch` | Скомпилирован и влинкован в ядро `P0+P1` |
| **P1-5b** (Обои HEIC→PNG `03f786e8`) | **В коде и rootfs** | `components/wallpaper/inject_heicpng.c`, `darwin/userland/inj26.sh` → `libhakios-heicpng.dylib` (`etc/inject.conf`: `PosterBoard PhotosPosterProvider`) | Собран в `onyx-metal27-v2.NJ87BQ` |
| **P1-5c** (Хранилище iPhone `09473e12`) | **В коде и rootfs** | `components/storage/storage_sizes.c`, `darwin/userland/inj26.sh` → `libhakios-storage.dylib` (`etc/inject.conf`: `spaceattributiond`) | Собран в `onyx-metal27-v2.NJ87BQ` |
| **P1-5d** (Bluetooth в Control Center `0b1d1789`) | **В коде и rootfs** | `components/bluetooth/sb_bluetooth.c`, `darwin/userland/inj26.sh` → вшит в `libhakios-sb.dylib` | Собран в `onyx-metal27-v2.NJ87BQ` |
| **P1-5e** (Arcade `75823d12`, VideoToolbox `01abb76b`..`c82e0017`, AirPlay `56c56c4c`) | **Пропущено** | Не переносилось | В текущей ветке/WSL отсутствуют базовые зависимости (`components/store/hakios_get.m`, `components/video/` + `libavcodec.a`, `AirPlayHalogen`) |

### 2. Какие образы сейчас лежат на диске (`final_build\` и `build\`)

| Назначение | Файл | Размер (байт) | SHA256 | Содержимое |
|---|---|---:|---|---|
| **Активное ядро (`final_build`)** | `final_build\hakios-kernel` (копия `build\onyx-perf-p0p1.20261220-2210\mach.development.bcm2837`) | `20 164 648` | `9C3A3CD6044F6ACDD024C0C4BB3B9E5169E6F8E5AD9C8020E157BDE940F70F15` | `P0-1..3` + `P1-3` (Low Power Mode) + `P1-5a` (`MiniAppleCredentialManager`) |
| **Резерв до R1 (07-30-32)** | `build\onyx-metal27-v2.NJ87BQ\root26-darwin.apfs` | `22 331 392` | `2D39B5A1A296C859BA746397477DE50E7C855EEEC02768812269D147E90724CC` | `M2V 13d88d6e` + `AdrenoMetal bfb49d4` + `libhakios-sb.dylib` (Low Power + BT) + `libhakios-heicpng.dylib` + `libhakios-storage.dylib` + штатный Turnip `a8xx` |
| **Резерв: ядро только P0** | `build\onyx-perf-p0.20261220-2205\mach.development.bcm2837` | `20 141 352` | `E8FBFF72D5339E5B2D89ADB4FBC6C6AFC9F6567102F77E5F013AC104CCDD8566` | Только `P0-1..3` (без `P1-3` и `MiniAppleCredentialManager`) |
| **Предыдущее ядро (20 дек 21:55)** | `build\onyx-p0.SaRugN\mach.development.bcm2837` | `20 141 288` | `5FDB62D88713C7FFFB7F742F930EA7F2C1856EF9092DB02B6624911667FA23CE` | Базовый P0 до `68d7f49a` / `1ab3bd35` / `256u` |
| **Root R1 для final_build** | `final_build\root.apfs` из `build\onyx-metal27.5LDAtS\root26-darwin.apfs` | `25 776 128` | `C49430C32B313CE4BFA9B60A3E1376F2DB86149AC7568C4B9CB5B889924FC0E8` | Прежний `M2V 624bab3` + приватный кэш `HakiosMetalCA.m` |
| **Штатный baseline (7 дек)** | `build\mach.development.bcm2837`, `build\root26-darwin.apfs` | — | `de196c97...` (root) | Не изменялись |

Также обновлён манифест `final_build\BUILD-INFO.txt`. Штатная папка iOS 16.5 (`D:\onyxios\final_build\`) не изменялась.
