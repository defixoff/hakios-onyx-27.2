# P0 · 18-12-51 · единый кандидат (`ramfs_submap=1 rb_order=1 park_small=0`)

**[Сессия 18-12-51](final_build/logs/session-2026-12-22_18-12-51.txt) почти прошла строгий P0 — единственный отказ `ui_signal_exits=2` после таймера.** Файл `746 091` байт, SHA-256 `73337E9D2010AADA563161F5115CCB484FE1FAAB7754034C8E4EE80D2536EFCE`. В строке 2–4 размеры `0x133b198` (`20 165 016` Б, ядро `451DD9BB…`), `0x1895000` (`25 776 128` Б, root `9503D30D…`), `0x21f`. В cmdline подтверждены `ramfs_submap=1 rb_order=1 park_small=0 loader_return_after=180`. `onyx_d27_report.py --json --p0` вернул код `1` с единственной причиной `strict_failures: ["ui_signal_exits=2"]`.

### Что подтверждено в 18-12-51

- **P0-1 · RAMFS (исправлено на железе):** `ramfs_events: {"submap-ok": 64, "meta-reserve": 1}`, `ramfs_failures_min: null`. Ноль `submap-miss`, `primary`, `shared-fail`, `shared-cap`, `meta`, `page allocation failed`, `SQLite FULL`, `StorageFull`. На 294,25 с: `wired 4921 (10 surfaces 24, ramfs 183) MB; available 2002 MB`.
- **P0-3 / P0-6/7/9/10/12/13 (чисто):** `panic=false`, `service_crashes=[]`, `watchdog_events=[]`, `springboard_crashes=[]`, `backboardd_crashes=[]`, `gpu_submit_rejections=[]`, `nil_url=false`, `sqlite_full=false`, `m2v_denied=false`. У `iconservicesagent[58]` два нефатальных simulated fault (`exec: abort by iconservicesagent[58], namespace 18 code 0x5`, `Lightweight corpse enqueued`) до `expired`, процесс остался жив с тем же PID 58.
- **P0-R · температура и FPS (`park_small=0`):** 180 отсчётов `tl` за `179,700 с`, пик температуры снизился с `78,5 °C` (троттлинг 6/17) до **`58,4 °C` (0 троттлинга)**. В активном движении `229,5–231,5 с`: **53,7 / 57,2 / 56,5 FPS** (`170 frames in 5452 ms`, 95% < 28 мс, `driver_us=11847`). В последних 6 окнах `302` кадра за `30 167 мс` (`10,01` кадр/с, 274 паузы ≥90 мс, `driver_us=13107–16457`).
- **P0-14 (`rb_order=1`):** подтверждено `metal2vulkan: TU_DEBUG=sysmem,rast_order (rb_order)` у `iconservicesagent[58]` и `WidgetRenderer_Default[146]`, 0 падений.
- **P0-11 (единственный блокер `--p0`):** в `arch/arm64/kernel/loader_return.c:750-751` `hakios_adreno_stop()` вызван **до** `hakios_wifi_stop()`. На `304,236 с` GPU остановился (`GMU accepted slumber`, `hits=997`), затем `304,247 с` `ath12k: QMI TX WLAN_MODE (0x22) mode=4` завис на 10 с до `314,248 с` (`err = -60`). В это 10-секундное окно без GPU упал `backboardd[34]` (`signal 15`), `runningboardd[29]` убил `SpringBoard[30]` (`signal 9`, `namespace 15 code 0`) и 20 расширений, `backboardd[202]` перезапустился с `HakiosGPU would not open: error -536870201`.

### P0-1 · исправление KASLR-зависимой ранней паники `ramfs_init` (`18-48-16`, `KMEM_RANGE_REGISTER_DYNAMIC`) — ПК-проверка пройдена, аппаратный прогон предстоит

- **Причина паники в [сессии 18-48-16](final_build/logs/session-2026-12-22_18-48-16.txt) (`44 261` Б, SHA-256 `F8760BBA001D9078C2A5419E7318121E5080F8AD84FAA8834ACBC16984B4726E`):** ранняя паника `vm_map_delete(0,0x0,0xffffffffffffc000): failed unexpected with 1 @vm_map.c:8055` (`_bsd_init -> _vfsinit -> _ramfs_init -> _kmem_suballoc -> _vm_map_destroy_options`). `kmem_add_extra_claims()` делит свободное VA `kernel_map` (~825 МиБ) на 3 диапазона по 275 МиБ (`kmem_ptr_range_0`, `kmem_data_private_range`, `kmem_data_shared_range`). Прежний `ramfs_init()` запрашивал 384 МиБ через `kmem_suballoc(..., KMS_DATA_SHARED, ...)`, что превышало 275 МиБ `kmem_data_shared_range`; когда `kmem_scramble_ranges()` размещал этот диапазон у вершины `kernel_map` (`0xfffffffbe81a0000–0xfffffffbf94fc000`), `vm_map_enter` возвращал `KERN_NO_SPACE`, а ветка очистки ошибки в `kmem_suballoc` вызывала панику в `vm_map_delete`.
- **Изменение `fs/ramfs/ramfs.c` (`110 618` Б, SHA-256 `5DDEE2E771BDBCF692B477E3E1EA9B2DA9161751148AE3CAB39E1C846691DDDF`; до правки `D05CA17A…`):** `RAMFS_SUBMAP_SIZE` уменьшен с `384 MiB` до `256 MiB`, зарегистрирован выделенный стартовый диапазон `KMEM_RANGE_REGISTER_DYNAMIC(ramfs_slab, &ramfs_slab_range, ...)` (0 байт при `ramfs_use_submap != 1`), а `ramfs_init()` переведён на `kmem_suballoc(kernel_map, &addr, RAMFS_SUBMAP_SIZE, VM_MAP_CREATE_DEFAULT, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, KMS_NOFAIL, VM_KERN_MEMORY_FILE)` по `ramfs_slab_range.min_address`.
- **Сборка, проверки и установка:** `build/onyx-ramfs-range.ATFZra/mach.development.bcm2837` → `final_build/hakios-kernel` (`20 165 344` Б, SHA-256 `151CC235D2459B526E0A1EE51961D4B6637F820CA9713C2E9C8BF66C0BEFBE86`). Подтверждены `CC ramfs.o`, линковка Wi-Fi, 0 `FAILED`/`fuzz`, символы `___startup_kmem_range_spec_ramfs_slab` / `_ramfs_slab_range`, строки `ramfs_slab`, `ramfs: submap mb=%u active=%d kr=%d range=%#llx-%#llx`, `meta-reserve`, `submap-ok`, `submap-miss`, `wifi: stop timing:`, `test-onyx-d27-pack.ps1` (PASS до и после) и `boot-onyx-d27.ps1 -PackOnly -ExtraArgs 'ramfs_submap=1 rb_order=1 park_small=0'` (`45 942 120` Б, `cmdline` `542` Б; PRE `B30F2283…`, POST `8B63EA52…`). Неизменны `root.apfs` (`09B158E2…`), `system.apfs` (`8B1AC0A7…`), `onyx-boot.img` (`93D3F60B…`), `start.bat` (`B4F8DAE4…`), `final_build\tools\*`, `%TEMP%\onyx-d27-last-system-apfs.stamp`. Архив и откат: `build/onyx-ramfs-range-cadf2098-21a6-4c21-910c-af54ae63bfb1`.

### Stage 1.5 диагностика FPS (6 слоёв, `HakiosMetal` + `root.apfs`) — ПК-проверка пройдена, аппаратный прогон предстоит

- **Статус:** 22 декабря 2026 поверх установленного комплекта закрытия стадии 1 (`hakios-kernel` `D652F512…`, `onyx_d27_report.py` `B6A3CB20…`) собраны и атомарно установлены в `final_build\` обновлённый `root.apfs` и `BUILD-INFO.txt`. Аппаратный прогон (`final_build\start.bat` → `Enter`, 180 с) ещё не выполнялся; реальный BAT, `fastboot`, USB и телефон не запускались.
- **Изменение `components/metal/plugin/plugin/HakiosMetalCA.m` (`562 292` Б, SHA-256 `C79D0B951670BDBC94D9D0B4732CD8F604198F3E12C57D46E40A5182F4F9CFAC`):** добавлены `weak_import` объявления `native_bridge_metal_timing_delta` и `native_bridge_metal_xray_delta`, пропуск периодических строк `turnip: rp_mode` без дедупликации в фильтре `stderr` (с сохранением дедупликации для остальных строк и `hm_m2v_last_stderr`) и вывод `metal2vulkan: timing %s\n` / `metal2vulkan: xray %s\n` в 5-секундном цикле `dispatch_async`.
- **Сборка и проверки:** `build/onyx-metal27.Pq0u9R/` (лог `build/onyx-fps-diag-metal.sfEuvh`, `EE4DE4F8…`): `HakiosMetal` (`26 869 312` Б, `43BF86569BA0DF9A3C947014F4F8A65EB32CFBF6B205BF9615D5450435216F95`), `root26-darwin.apfs` (`25 776 128` Б, `09B158E2B8D5B8E6C127EA65BDF77786EE37510C436B86E482FCAA09DBFA42A0`). Пройдены `DONE`, `fixed-private-cache`, `arm64e (caps: PAC00)`, 5 символов M2V + `_native_bridge_metal_timing_delta` и `_native_bridge_metal_xray_delta`, `LC_DYLD_CHAINED_FIXUPS`, `LC_CODE_SIGNATURE`, идентичный список dylib vs `bc0BaK`, строки `metal2vulkan: timing `, `metal2vulkan: xray `, `turnip: rp_mode`, `rb_order`, `7z t`, `7z l -slt` (`0` отличий метаданных vs `9503D30D…`), побайтовая дельта vs `9503D30D…` строго `lib/HakiosMetal.bundle/HakiosMetal`, а также `test-onyx-d27-pack.ps1` (PASS до и после) и `boot-onyx-d27.ps1 -PackOnly -ExtraArgs 'ramfs_submap=1 rb_order=1 park_small=0'` (`45 941 800` Б, `cmdline` `542` Б; PRE `E35DD600…`, POST `DA09A3AB…`).
- **Активный комплект `final_build\` и резерв:**
  - `root.apfs`: `25 776 128` Б, SHA-256 `09B158E2B8D5B8E6C127EA65BDF77786EE37510C436B86E482FCAA09DBFA42A0` (обновлён через `[IO.File]::Replace`).
  - `BUILD-INFO.txt`: `31 539` Б, SHA-256 `51517129A2BB90FE9AA0EF46EAC36616CBBDD2E5A1C2E3B6AA56BCDE97BBE03E` (обновлён последним через `[IO.File]::Replace`).
  - Неизменны: `hakios-kernel` (`D652F512…`), `system.apfs` (`8B1AC0A7…`), `onyx-boot.img` (`93D3F60B…`), `start.bat` (`B4F8DAE4…`), `final_build\tools\` (`B6A3CB20…` / `9FA33DC8…`), `%TEMP%\onyx-d27-last-system-apfs.stamp` (`4277018624:639334732858124212`).
  - Архив и откат (`before/`, `after/`, `patches/HakiosMetalCA.m.patch`, `SHA256SUMS.txt`): `build/onyx-fps-diag-70f8a39f-9419-4b06-855e-2dc070eb4b05`.

### Подготовка кандидата закрытия стадии 1 (`P0-11` / `P0-5 FPS 1.5` / `P0-8`) — ПК-проверка пройдена, аппаратный прогон предстоит

- **Статус:** 22 декабря 2026 выполнены все ПК-шаги, обновлённый комплект установлен в `final_build\` через `[IO.File]::Replace`. Аппаратный прогон (`final_build\start.bat` → `Enter`, 180 с) ещё не выполнялся; закрытие P0 по стендам ПК не заявляется. Реальный BAT, `fastboot`, USB и телефон не запускались.
- **Прогон обновлённого анализатора (`B6A3CB20…`, `40/40` тестов PASS в `tools\` и `final_build\tools\`) по `18-12-51` (`73337E9D…`):** единственный отказ `--p0` остался `ui_signal_exits=2`; новая секция `fps_summary`: `window_count=36`, `total_frames=593`, `moving_frames=376`, `moving_ms=12044`, `weighted_moving_fps=31.22` (`31.218864`), `longest_ms_max=89` мс, `over_20_total=230` (`61,2%`), `over_34_total=102` (`27,1%`). Проверены все 11 журналов (`--json --p0` возвращает `1`).
- **Установленные файлы `final_build\`:**
  - `hakios-kernel` ← `build/onyx-p011-stop.GiIeam/mach.development.bcm2837`: `20 165 016` Б, SHA-256 `D652F5123C2A3B7A78A6600868BA0E2B53DC4C24451FC56C56692F7D5078E4E9` (`CC loader_return.o`, `CC wifi.o`, Wi-Fi влинкован, 0 `FAILED`/`fuzz`, подтверждены строки `meta-reserve`, `submap-ok`, `submap-miss`, `ramfs_submap`, `wifi: stop timing:`; `test-onyx-d27-pack.ps1` PASS и `boot-onyx-d27.ps1 -PackOnly` `45 941 800` Б до и после установки).
  - `root.apfs`: `25 776 128` Б, SHA-256 `9503D30DEEFCE5C234BBE40631BCEDAD5C7B5FD2299264E6C2ECDB3E02C7CEF6` (не изменялся).
  - `system.apfs`: `4 277 018 624` Б, SHA-256 `8B1AC0A7665760797656A34F0D683F6C14C8C68971D0EBAE231CAD12EBC98754` (не изменялся; `%TEMP%\onyx-d27-last-system-apfs.stamp` = `4277018624:639334732858124212` не изменялся).
  - `onyx-boot.img`: `1 585 152` Б, SHA-256 `93D3F60B3E701DE4952447BD0E731619E7046FC1B2B0F0D4F935CC43A606DBB2` (не изменялся).
  - `start.bat`: `17 928` Б, SHA-256 `B4F8DAE442568F273A0ADCF429E7734F495C8DC578370947E27C17E5D450B09D` (не изменялся).
  - `tools\onyx_d27_report.py` (`38 171` Б, `B6A3CB20F4F4807D55E16760B825B7A00FB28EF36E0AF9424471FFC52A38692D`) и `tools\test_onyx_d27_report.py` (`56 097` Б, `9FA33DC8B80401320A47CC9C693FBC0C17B816BE0F031501F543691050313E9B`).
  - `BUILD-INFO.txt`: `28 816` Б, SHA-256 `03C0AFB65E45DF97E58F49F9CA8B7831BC647C50998F0C1DC1D3AED4F6404D82` (исправлена верхняя таблица `Images` для п. 1–2, добавлен 11-й лог `18-12-51`, хеши и пути отката).
- **Исходники и резерв (`P0-Repo`):** `arch/arm64/kernel/loader_return.c` `604B346FD7B9BF2232C6FDFADEEC34E91163D8F75CAB302F798E31309FBC9C26` (`45 904` Б), `drivers/board/wifi.c` `B49C8E544B456A9A149A8D6D199C7A3B4C9930FA6FF6ABE9CFC4849ABDCC9E8B` (`194 065` Б). Архив и откат: `build/onyx-p0-stage1-39269b2c-94ae-4ea7-8f68-701b6843b8d6` (`before/`, `after/`, `patches/`, `SHA256SUMS.txt`).

## Архив · 16-57-17 · отказы памяти, иконки и отклик

**[Сессия G](final_build/logs/session-2026-12-22_16-57-17.txt) отклонена.** Вложение и файл ПК совпали, 880 476 байт, SHA-256 `9C46E2BB7BE269EEA13FA90C89C4AAB226BA9113F3E80494B578DF1BBC4C0F72`. Локально BAT 9C3D712F…, манифест 121EF8CF…, четвёрка 0A696879… / C49430C3… / 8B1AC0A7… / 93D3F60B… как в C. Отличие G от C по графике — tu_debug=noubwc, передача параметра в backboardd и iconservicesagent подтверждена на 1424 и 2713. Возврат по таймеру виден на 7094, GMU slumber подтверждён, END на 8700. Паники и watchdog не зарегистрированы. Отчёт --p0 вернул 1.

### P0-1 и P0-3 · хронология

| Время ядра, с | Строки | Событие |
|---|---|---|
| 173,200141 | 7962–7964 | Первая ошибка primary kr=3, shared-ok через 13 мкс. Через 104 мс доступно 2486 МБ |
| 206,210053 | 3598, 8182 | Первый зарегистрированный SIGBUS у PosterBoard и время регистрации его corpse |
| 212,616505 | 3830, 3847, 8230 | SpringBoard[30] завершился с SIGBUS, kernel buffer зафиксировал corpse |
| 220,680721 | 8290–8291 | Первый shared-fail kr=3, 111 блоков, 41 общий при лимите 256, 13766 занятых страниц. Запись inode 17314 не получила страницу, квота 15403/253920, quota=0 |
| 224,267630 | 8314–8319 | Все 111 × 128 = 14208 страниц заняты, отказы при wait=0 и при wait=1 |
| 233,310192 | 8385 | Доступно 1326 МБ, wired 5037 МБ, RAMFS 222 МБ |
| 266,165550 и 270,148552 | 8511, 8540 | Минимум 4096 shared-fail и 4096 отказов выделения страницы. Пик shared 42 |

В [ramfs.c](fs/ramfs/ramfs.c) на 443–472 обе попытки выделить 2 МиБ идут через kernel_map. В XNU 12377 `osfmk/vm/vm_kern.c` на 740–764, 799 и 1035–1044 KMA_DATA_SHARED выбирает другой диапазон, kmem_find_space вызывает vm_map_locate_space_anywhere. На 2548–2579, 2687–2736 `osfmk/vm/vm_map.c` проверяются допустимость размера и свободный диапазон. Код 3 означает KERN_NO_SPACE. Точный источник нехватки адресного пространства и связь с ранними SIGBUS не установлены. Лимит 256 не достигнут, файловая квота не исчерпана. Резерв восьми описателей сам по себе этот отказ не покрывает.

Отчёт обнаружил один выход UI и 19 аварий служб, среди них 13 SIGBUS и шесть SIGABRT AegirPoster. Повторные строки после kept не суммировать. У всех шести AegirPoster зарегистрирован ShaderCache StorageFull (5139, 5328, 5378, 5436, 5928, 6175). На 5140–5147 после отказа M2V запасной драйвер не принимает Adreno 825 и не выделяются IOSurface. Ошибки MiniIOSurface есть уже на 4767. Есть SQLite FULL. Отдельно проверять устранение ошибок записи и первых SIGBUS, которые начались до shared-fail. Не считать отказ записи доказанной причиной всех аварий.

### P0-14 · снимок экрана

В присланном screenshot5.png фон, подписи и внешние контуры значков ровные. На Photos отсутствует большая часть лепестков, у Settings, App Store, Messages и Mail искажены отдельные участки рисунка. Два виджета белые, в доке одна стандартная заглушка. Ошибки рисунка, отсутствие данных виджетов и заглушку учитывать отдельно. На 2788–2797 создана поверхность RGhA 82×82, шаг 704, снова есть selector 17 и ошибка SetSurfaceNotify. На 2853 и 3013 отрисовка продолжается. Выключение UBWC симптом не устранило.

В [HakiosMetalCA.m](components/metal/plugin/plugin/HakiosMetalCA.m) на 2982–3005 и 7717–7724 описана потеря строк при неупорядоченном доступе к пикселям RenderBox. Это аналогичный симптом в другом графическом пути. В текущем M2V см. локальный metal2vulkan-runtime/src/framebuffer_fetch.rs:1–27 и render_target.rs:2046. В доступной версии Turnip tu_pipeline.cc:3835–3851,4485–4505 и tu_cmd_buffer.cc:1463–1466 есть принудительные rast_order и sysmem. В активной библиотеке R1 обе строки присутствуют. Совпадение ревизий с деревом Mesa от 17 декабря не установлено. Проверяем локальную настройку клиентов RenderBox без смены dylib.

### P0-R · нагрузка

26 окон, 1640 обновлений за 168978 мс с загрузкой и простоем. Последние шесть дают 324 за 30146 мс (10,75 в секунду, в C 10,97), в пяти из шести сохранились сведения о паузах, всего 177 интервалов ≥90 мс. Это не FPS непрерывной прокрутки. На 8557 и 8565 среднее время обслуживания кэша 6,267 и 8,976 мс, работа GPU 2,887 и 2,667 мс на отправку. Не отключать синхронизацию буферов. В 16 из 17 сообщений tl: k счётчик парковки показывает 80–97 переключений в каждом направлении за интервал, например 2274, 2466 и 6872. В [cpufreq.c](drivers/board/cpufreq.c) на 535–539 thermal=2 отключает отдельный governor, поэтому «0 while the interface moved» не означает отсутствие движений. На 649–713 и 750–758 видна смена рекомендованных ядер. Проверить работу без этой смены, сохранять тепловую защиту. Пик 78,5 °C, предел 6/17, Wi-Fi без подключения, Power=3. Допуск 40 FPS пока не достигнут.

### Подготовка единого кандидата P0-1 / P0-14 / P0-R / P0-8 — ПК-проверка пройдена, аппаратный прогон предстоит

- **Статус:** 22 декабря 2026 все ПК-шаги выполнены и проверенный комплект установлен в `final_build\` через `[IO.File]::Replace`. Аппаратная приёмка на телефоне ещё не проводилась (запускает пользователь через `final_build\start.bat` → `Enter`, 180 с). Достижение 40 FPS, устранение SIGBUS и дефектов иконок по стендам ПК не заявляются; открыты ранние SIGBUS до `shared-fail`, влияние `rb_order=1` на иконки/виджеты и `park_small=0` на плавность. Реальный BAT, USB, fastboot и телефон не запускались.
- **Установленная четвёрка и файлы `final_build\`:**
  - `hakios-kernel` ← `build/onyx-ramfs-map.llVShw/mach.development.bcm2837`: `20 165 016` Б, SHA-256 `451DD9BB4A93E6E84C72AC4673F4FCBE0938B7002ED580FB3329EC2E0F3F5CED` (`ramfs_submap=1` 384 МиБ поверх `EC339F42` `meta-reserve`; `submap_test` 8/8 PASS, `CC ramfs.o`, Wi-Fi влинкован, 0 `FAILED`/`fuzz`, маркеры `meta-reserve`/`submap-ok`/`submap-miss`/`ramfs_submap`).
  - `root.apfs` ← `build/onyx-metal27.bc0BaK/root26-darwin.apfs`: `25 776 128` Б, SHA-256 `9503D30DEEFCE5C234BBE40631BCEDAD5C7B5FD2299264E6C2ECDB3E02C7CEF6` (`HakiosMetal` `26 869 312` Б, `60B2AACCED546066338F67BC92C78735C6BD5DE5AE89B505B9225DACB8ECAF50`; `rb_order=1` строго для `iconservicesagent` и `WidgetRenderer_Default`; `rb_test` 9/9 PASS, `DONE`, `fixed-private-cache`, PAC00, 5 символов M2V, `LC_DYLD_CHAINED_FIXUPS`, `LC_CODE_SIGNATURE`, dylibs = R1 `5LDAtS`, `7z t`, `7z l -slt` 0 отличий метаданных, побайтовая дельта против `C49430C3…` — только `lib/HakiosMetal.bundle/HakiosMetal`).
  - `system.apfs`: `4 277 018 624` Б, SHA-256 `8B1AC0A7665760797656A34F0D683F6C14C8C68971D0EBAE231CAD12EBC98754` (не изменялся; `%TEMP%\onyx-d27-last-system-apfs.stamp` = `4277018624:639334732858124212` не изменялся).
  - `onyx-boot.img`: `1 585 152` Б, SHA-256 `93D3F60B3E701DE4952447BD0E731619E7046FC1B2B0F0D4F935CC43A606DBB2` (не изменялся).
  - `start.bat`: `17 928` Б, UTF-8 без BOM, CRLF, SHA-256 `B4F8DAE442568F273A0ADCF429E7734F495C8DC578370947E27C17E5D450B09D` (`ramfs_submap=1 rb_order=1 park_small=0`, без G-токенов; стенд меню `-7/+3`, `12/12` отказов, `4/4` переходов; `mkpayload.ps1` `45 941 800`/`45 941 784` Б; `test-onyx-d27-pack.ps1` PASS и `boot-onyx-d27.ps1 -PackOnly` `45 941 800` Б до и после установки).
  - `BUILD-INFO.txt`: `24 073` Б, SHA-256 `0EDF156F34B161C9F55309B84D0AB35A9E253D3BB93406EB4AAF69E9729174E9` (обновлён последним, все 10 логов и пути отката).
- **Исходники и резерв (`P0-Repo`):** `fs/ramfs/ramfs.c` `D05CA17A41F1B51D1F9A667DF1328DCAEECA312CC22560727A839D25C0A7F206` (`110 139` Б), `components/metal/plugin/plugin/HakiosMetalCA.m` `EE4B8CAE85BD8E60F3ABCDAF09C9D044418D28F3B2B0034C7ED2F3389E605A73` (`561 440` Б). Полный резерв и дельты итерации: `build/onyx-p0-rc-84aa188a-1dfa-4c32-ae02-375b18d355d9` (`before/`, `after/`, `patches/`, `SHA256SUMS.txt`).

## Архив · режим C, повреждённые иконки и задержки · 22 декабря 2026

**[Сессия 16-16-51](final_build/logs/session-2026-12-22_16-16-51.txt) отклонена.** Пользователь дошёл до интерфейса, но видит цветные блоки, полосы или шум внутри иконок и оценивает отклик как 1–2 FPS. Управлять устройством практически невозможно. Автоматический отчёт вернул 1 из-за `ramfs_failures_min=1` и `ramfs_event:meta=1`. Визуальный дефект и отзывчивость остаются отдельными причинами отказа независимо от отчёта.

### Какой комплект запускался

Вложение и файл в logs совпали, 819 297 байт, SHA-256 `1662C4C036AA8F05186DC7B06C87E3C39200383FB7C9148FADE6F32234F6DF21`. Размеры в строках 2–4 — 0x133b090, 0x1895000, 0x25a. В строке 14 есть все шесть параметров C, без P. На ПК сверены BAT 696461FF…, манифест 45B2147D… и stamp 4277018624:639334732858124212. Хеши образов сверены на ПК, телефон их не передаёт.

| Файл прогона C | SHA-256 |
|---|---|
| hakios-kernel | `0A696879F4B6374FF95E016F11903A66895D5900A8DE9A44CC2ED8E317FB13B7` |
| root.apfs | `C49430C32B313CE4BFA9B60A3E1376F2DB86149AC7568C4B9CB5B889924FC0E8` |
| system.apfs | `8B1AC0A7665760797656A34F0D683F6C14C8C68971D0EBAE231CAD12EBC98754` |
| onyx-boot.img | `93D3F60B3E701DE4952447BD0E731619E7046FC1B2B0F0D4F935CC43A606DBB2` |

### P0-R · видимый отклик и работа драйвера

- 180 с, 7 CPU, 60 Гц, 180 tl за 179,459359 с, до 76,4 °C (2590), максимум ограничения 6/17 (4575). THP активен, Power=0. Нет зарегистрированных panic, выходов UI, аварий служб, watchdog, отказов submit, flush timeout и underrun. Таймер 5335, GMU slumber 5340, Wi-Fi без подключения, штатное отключение за 0,132044 с (6381–6406), END 6408.
- 25 окон, 1389 кадров за 165 999 мс, включая загрузку и возможную статику. Только у 20 окон сохранился отчёт пауз, суммарно 639 интервалов ≥90 мс. По `IOMobileFramebuffer::show` в [MiniIOMobileFramebuffer.cpp](drivers/iokit/MiniIOMobileFramebuffer.cpp) на 2428–2459 строки while moving исключают эти интервалы.
- На 4682–4686 всего 13 кадров за 5223 мс (**2,49 кадра/с**), из них 11 интервалов ≥90 мс. В шести последних окнах 332 кадра за 30 253 мс, **10,97 кадра/с**, 261 длинный интервал. Последнее окно 5305–5309 — 51 кадр за 5019 мс, 47 длинных интервалов. Обновление буфера не гарантирует новую полезную картинку или реакцию на жест.
- В этом последнем окне на кадр приходится около 98 мс по общему времени, драйвер сообщает 15,805 мс работы и 4,631 мс ожидания GPU. На 6325 в соседнем отчёте 52 отправки за 5093 мс, средняя работа GPU 2,801 мс на отправку. Окна и единицы учёта различаются. По этим средним нельзя приписать всю задержку GPU или определить время от пальца до показа. В конце по 0 прямых scanout. Не менять одновременно копирование, GPU и число CPU.

### P0-13 · Chrono в этом запуске

У chronod[49] четыре уникальных снимка на 2768, 4080, 4332, 4699 (176,217330 / 206,218322 / 236,218807 / 266,219771 с, 16/19/17/14 потоков). После вычитания slide 0x15034000 локальная таблица `/root/darwin27-24B119/dyld/dyld_shared_cache_arm64e.symbols` для потока 0x170 во всех четырёх случаях показывает `__CFRunLoopServiceMachPort`, `__CFRunLoopRun` и `_CFRunLoopRunSpecificWithOptions`. Та же часть цикла обработки событий у SpringBoard на 5230 и backboardd на 5263. В этом снимке нет прежнего ожидания списка расширений на главном потоке SpringBoard. Это не доказывает исправление редкого зависания или вину профилировщика. Сохранить C, вернуться при повторе.

### P0-14 · цветные блоки внутри иконок

1. На 2791 iconservicesagent[69] получил Adreno 825, на 2793–2797 появился клиент MiniIOSurface, необработанный selector 17 с 24 байтами входа, поверхность 82×82 RGhA с шагом строки 704 и ошибка `IOSurfaceClientSetSurfaceNotify failed e00002c7`. Поверхности с разной шириной и шагом продолжают создаваться на 2800–2814. На 3194 такая ошибка и у WidgetRenderer_Default. В [MiniIOSurface.cpp](drivers/iokit/MiniIOSurface.cpp) на 2390–2517 есть обработчики событий и общий возврат kIOReturnUnsupported. Соседство сообщений не доказывает, что selector 17 породил именно эту ошибку. Не подменять возврат успехом.
2. На 2870 и 5327 есть отказ binary archive в RenderBox и отсутствующий ответ supportsConditionalLoadStore. К концу у iconservicesagent c487/0 d487. У backboardd на 5326 c1423/0 d1423, есть сообщение о линейной раскладке блочного формата 204 и отказе архива QuartzCore. Ошибка архива и уведомления встречалась и до этого прогона. Это не доказывает ни отсутствия файлов, ни ошибки декодирования конкретной иконки. Поддержку UBWC и формат блочной текстуры различать.
3. Следующая проверка меняет один параметр Turnip относительно C. Из `final_build/root.apfs` через 7z x -so в памяти проверены `lib/HakiosMetal.bundle/HakiosMetal` (26 869 312 байт, строки tu_debug= и metal2vulkan: TU_DEBUG=%s) и `lib/libvulkan_freedreno.dylib` (10 559 600 байт, строки TU_DEBUG и noubwc). В [HakiosMetalCA.m](components/metal/plugin/plugin/HakiosMetalCA.m) на 3127–3137 плагин передаёт параметр в окружение перед открытием устройства. Эффект на железе пока неизвестен.

### P0-1 · повторный отказ метаданных

В 163,911103 с на 5660 `kind=meta wait=0 kr=6 count=1 slabs=60 room=64 shared=0 shared_peak=0 pages_in_use=7463`. Через 12 мкс на 5661 inode 12170 offset 0 spare 0 pages 8807/253920 quota=0. Счётчики относятся к разным величинам, не вычитать их друг из друга. В [ramfs.c](fs/ramfs/ramfs.c) на 393–397 падает выделение описателя через Z_NOWAIT до выделения самих страниц. Код kr=6 здесь выставляет сам диагностический вызов. Ветвь pageout на 2656 не может ждать память. Этот вид отказа отличается от shared-fail в 21-33-25. Нет доказательства, что данный inode относится к иконкам. Отдельный кандидат должен сохранить неблокирующее выделение и исходный возврат при исчерпании резерва.

### Подготовка упрощённого запуска G (P0-14 / P0-8) и офлайн-кандидата RAMFS (P0-1) — ПК-проверка пройдена, аппаратный прогон предстоит

- **Готовность комплекта G (установлено в `final_build\`, запуск по Enter):** активная четвёрка образов (`hakios-kernel` `0A696879…`, `root.apfs` `C49430C3…`, `system.apfs` `8B1AC0A7…`, `onyx-boot.img` `93D3F60B…`) и анализатор/тесты (`A524B868…`, `217D6D1A…`) не изменялись; `%TEMP%\onyx-d27-last-system-apfs.stamp` отсутствовал и не изменялся. Обновлены только `final_build\start.bat` (`18 092` Б, UTF-8 без BOM, CRLF, SHA-256 `9C3D712F1998AA2AE56C62855B05EE66BE861CA1A7C750EBD831CC3EA733D614`) и `final_build\BUILD-INFO.txt` (`19 704` Б, SHA-256 `121EF8CF94F6BC7E346DB25ED1981D19722AE60004C3FFA14CE6358F7CE4DBBE`, все 9 логов и пути отката). Убраны буквы `P`/`C`/`G`, ветки `PROFILE_*` и сырая подстановка `%SESSION_INPUT%`; параметры эксперимента G (`ustacks=chronod … ustacks_tname=* tu_debug=noubwc`) применяются автоматически. Безопасный стенд меню подтвердил совпадение `Enter`/`180`/`00180` с архивным G (`66FB2084…`), дельту против C (`696461FF…`) ровно в `+tu_debug=noubwc`, корректность `300`/`600`/`0`/`000`, отклонение `12/12` неверных вводов (`P`/`C`/`G`/`p`/`c`/`g`/`abc`/`12a`/инъекции/пробел) с повтором `→300` и переходы `0 → Enter → 600 → 0` в одном процессе. Изолированный `mkpayload.ps1` подтвердил XNUP (`Enter_180`/`Sec_300`/`Sec_600`: `45 941 608` Б / cmdline `618` Б; `Sec_0`: `45 941 592` Б / `594` Б; `C_ref`: `45 941 592` Б / `602` Б; `<1024` Б, NUL, буквальный `ustacks_tname=*`).
- **Офлайн-кандидат RAMFS (НЕ установлен в `final_build\`):** `fs/ramfs/ramfs.c` (`108 934` Б, SHA-256 `D2C4DC8117A64687BE22E38C3CCC0E93158BFAADBA766DAF489E2318F88D32E9`, резерв 8 описателей `RAMFS_META_RESERVE` + `meta-reserve`). Пройдены `reserve_test` в WSL (`cc -std=c11 -Wall -Wextra -Werror`, `RESERVE_TEST: PASS`) и проверка `onyx_d27_report.py --json --p0` на копии `16-16-51` (`ramfs_events={"meta-reserve":1}`, без `ramfs_event:meta`, `ramfs_failures_min=1` сохранён). Собран офлайн-кандидат `build/onyx-ramfs-reserve.eV9Gky/mach.development.bcm2837` (`20 164 720` Б, SHA-256 `EC339F4254554A7A4E5DF8CC1B2E6AABD347F33B651E963DD8CD453EFB3AA1B8`; `before.kernel` `0A696879…`, `kernel.log` `C8C2ADBB…`, Wi-Fi влинкован, `meta-reserve` подтверждён, 0 `FAILED`/`fuzz`). Пройдены `test-onyx-d27-pack.ps1` (`ALL PACK-ONLY TESTS PASSED`) и `boot-onyx-d27.ps1 -PackOnly` (`45 941 464` Б, SHA-256 `6AF97EA8…`). P0-1 остаётся открытой до отдельного аппаратного прогона.
- **Резервы и откат (`P0-Repo`):** прежний резерв C сохранён в `build/onyx-p014-739056b3-4008-48a2-af8f-e81755217a46/before/` (`start.bat` `696461FF…`, `BUILD-INFO.txt` `45B2147D…`, `ramfs.c` `84F47C85…`); архив текущей итерации — `build/onyx-p014-a57c276a-ccc5-4720-8f54-2f8cb4dd9b38` (`before/`, `after/`, `patches/`, `SHA256SUMS.txt`). Реальный BAT, USB, fastboot и телефон не запускались.
- **Следующий аппаратный прогон:** пользователь запускает `final_build\start.bat` (закрыв старое окно `16-16-51`, если оно ещё открыто) и нажимает `Enter` (180 с) на исходном ядре `0A696879…` для проверки эффекта `tu_debug=noubwc` на иконки и частоту кадров. P0 не закрыт.

## Предыдущий прогон 22-40-45 · зависание на логотипе Apple в режиме P

**[Сессия 22-40-45](final_build/logs/session-2026-12-21_22-40-45.txt) отклонена. Пользователь подтвердил зависание на логотипе Apple.** Первичный отчёт 2A21F42F вернул 0 и strict_ok=true, поскольку распознал swap 5 и штатный выход без зарегистрированных аварий. До рабочего экрана телефон не дошёл. Задача P0-R остаётся первой.

Вложение и локальный файл совпали, 410 151 байт, SHA-256 `501EBE418C7EF00A137B103AC0D0C041BCECD47C77C4A3016260CA80483EBABC`. В строках 2–4 размеры 0x133b090, 0x1895000 и 0x223. На 14 подтверждены `hakios_prof=backboardd hakios_prof_secs=15`, таймер 180 с. На ПК сверены та же четвёрка, что в таблице 22-12-44 ниже (0A696879 / C49430C3 / 8B1AC0A7 / 93D3F60B), манифест 8418F2FE…, BAT 0E046FE7… и stamp 4277018624:639334732858124212. Это привязка по ПК и логу без аппаратного чтения SHA.

### Что происходило при загрузке

| Время ядра, с | Строки | Наблюдение |
|---|---|---|
| 113,210953…292,447863 | 529–3389 | 180 tl за 179,236910 с, пик 79,3 °C на 2717, ограничение до 6/17, перед выходом 62,8 °C. Power=0, живая THP на 4084 |
| 119,367406 и 119,374169 | 4188, 4202 | Первые два swap. Backboardd получил Adreno 825 (1431) |
| 158,922773 и 158,925945 | 4544, 4546 | Swap 3 и 4 с нулевыми поверхностями. Единственный отчёт драйвера на 2812–2815 содержит 3 кадра за 39 557 мс и два flip |
| 160,850979 | 4559–4561 | Swap 5 с поверхностью 1. В первых восьми показах драйвер печатает номер, записей swap 6–8 нет. Далее до остановки около 132 с |
| 161,610271…174,577545 | 4563–4564, 4703 | primary kr=3 с успешным резервом, опубликованы primary=16 и shared-ok=16, shared_peak=16. Нет shared-fail, shared-cap, meta, page allocation failed, SQLite FULL или SIGBUS |
| 222,986270 и 282,991137 | 4739, 4759 | По 3 поверхности, RAMFS 155 МБ, wired 4545 МБ, available 2562 и 2556 МБ |
| 292,977776…293,117467 | 3391, 4763–4767, 4828–4832 | Таймер, 7 IRQ GPU, ожидание завершения GPU 0 мкс, GMU slumber. Wi-Fi без подключения, штатное отключение за 0,127536 с, END |

Одна строка framebuffer охватывает часть загрузки. Выводить по ней средний FPS за 180 с нельзя. В [IOMobileFramebuffer::show](drivers/iokit/MiniIOMobileFramebuffer.cpp) на 2461–2465, 2677 и 2691–2714 различаются ранние swap и отчёты по окнам. Наблюдение подтверждается неизменными счётчиками Metal `c4/0 d4 p3 x7 R28 D11` с 2867 по 3361 и отсутствием очереди на выходе. Не доказаны ни поломка GPU, ни проблема сенсора. Из 462 выборок backboardd в 10 отчётах 380 пришлись на первый (2498), в остальных девяти всего 82 (2766–3385). Профилировщик [prof_thread](arch/arm64/kernel/prof.c) видит работающие потоки на других CPU. Низкое число выборок не раскрывает причину ожидания. Совпадение зависания с первым режимом P само по себе не доказывает влияния профилировщика.

### P0-13 · ожидание Chrono при создании экрана блокировки

Снимок на 3286–3351. Для адресов shared cache вычтен slide `0x1a6c000` и прочитаны локальные nlist из `/root/darwin27-24B119/dyld/dyld_shared_cache_arm64e.symbols`. Ниже адреса возврата без slide. Воспроизводить с тем же 24B119 и slide конкретного процесса. Метки ближайших символов в заглушках objc и системных вызовах не использованы для выводов.

- SpringBoard[30], поток 0x106 (262, тот же номер в сообщениях 2832/2845), строка 3291. `CSCoverSheetViewController viewDidLoad` (0x226dc6330) → `CSComplicationManager initWithApplicationInformer:urlHandler:` (0x226da63c4) → `CHSWidgetDescriptorProvider initIncludingIntents:relevanceBacked:` (0x18bf9ec44) → `CHSChronoServicesConnection cachedExtensionsWithOptions:` (0x18bfb9bc8) → `_dispatch_event_loop_wait_for_ownership` (0x1af3f0058).
- SpringBoard, поток 0x158 на 3293. Блок `CHSChronoServicesConnection _subscribeToExtensions` (0x18bf91f50) → `BSXPCServiceConnectionMessage sendSynchronouslyWithError:` (0x18fe8c568) → `_dispatch_mach_send_and_wait_for_reply` (0x1af3e789c).
- Backboardd, поток 0x118 на 3331. `CFRunLoopRunSpecificWithOptions` → `__CFRunLoopRun` → `__CFRunLoopServiceMachPort`. В снимке нет признака занятого отрисовкой главного потока.
- В 22-12-44 на 2872 видна инициализация HakiosMetal в chronod[49]. В новом логе такой метки нет. Это не доказывает отсутствия процесса. Снимок [hk_stack_snapshot](arch/arm64/kernel/loader_return.c) по умолчанию включает только SpringBoard и backboardd. Стека сервера пока нет. Комментарий [var_store.c](init/var_store.c) на 96–99 касается восстановления сохранённого состояния. Переносить его вывод на этот RAM-запуск без доказательств нельзя.

Зафиксирована точка ожидания клиента в одном снимке. Для установления причины нужен повторный стек сервера либо явное сообщение об отсутствии процесса. Сохранить обычную пару снимков SpringBoard/backboardd. Не скрывать виджеты и не увеличивать таймауты.

### Подготовка режима C (P0-13) и обновление анализатора (P0-5 / P0-8) — ПК-проверка пройдена, аппаратный прогон предстоит

- **Статус:** ПК-правки и проверки выполнены 22 декабря 2026; аппаратный прогон ещё не выполнялся. Четыре образа комплекта (`hakios-kernel` `0A696879…`, `root.apfs` `C49430C3…`, `system.apfs` `8B1AC0A7…`, `onyx-boot.img` `93D3F60B…`) и метка `%TEMP%\onyx-d27-last-system-apfs.stamp` (`4277018624:639334732858124212`) не изменялись. Реальный `start.bat`, USB, fastboot и телефон не запускались.
- **Лаунчер и упаковщик (`P0-13` / `P0-8`):** `final_build\start.bat` (`18 563` Б, UTF-8 без BOM, CRLF, SHA-256 `696461FF655AAF8E347996AFD73C71EFA1AB2354D337F28FCA39646BBB9D5FE6`) дополнен необязательным режимом `C`/`c` (180 с, диагностика `chronod`, 6 аргументов `ustacks` с буквальным `ustacks_tname=*` и единственным `loader_return_after=180`, без `hakios_prof`/`touch_lat`/`stacks`) со сбросом `PROFILE_CHRONO` в `:ASK_TIME`. Безопасный стенд подмножества меню подтвердил побайтовое совпадение `Enter`, `0`, `P`, `p`, `180`, `600` и повторного ввода после ошибки (`abc` → `300`) с прежним `start.bat`, корректность `C`/`c` и переходов `P→C`, `C→P`, `C→Enter`, `C→0`, `xyz→C`. Изолированный прогон `final_build\tools\mkpayload.ps1` подтвердил формат XNUP, NUL-терминатор, буквальный `ustacks_tname=*` и длину `cmdline` `<1024` Б (`C`: `45 941 592` Б / `602` Б; `Enter`: `45 941 496` Б / `504` Б; `P`: `45 941 544` Б / `547` Б; `0`: `45 941 464` Б / `480` Б).
- **Анализатор и тесты (`P0-5`):** `tools\onyx_d27_report.py` (`34 830` Б, SHA-256 `A524B868EED27995B32712A6DDEA21186B74F6548B82B17E58BD7AD007A56EC4`) и `tools\test_onyx_d27_report.py` (`49 571` Б, SHA-256 `217D6D1A17518C5B0AEE8F7CADBE6F6A09625D29472F19082BA27A856322A854`) синхронизированы с `final_build\tools\` (хеши совпадают). Пройдены `36/36` тестов в обеих папках. Повторный прогон 8 исторических логов (`--json --p0` возвращает `1`, без утечки идентификаторов): `service_crashes` 29/4/28/22/5/63/0/0, `ui_signal_exits` 2/11/0/2/0/3/0/0, `watchdog_events` 1/0/0/0/0/0/20/0. На `22-40-45` единственный отказ `--p0` — `insufficient_fb_progress` (1 окно `3/39557`, `fb_shown_max=2`, `dprof 10/462`); на `22-12-44` по-прежнему только `watchdog_events=20`.
- **Резерв и откат (`P0-Repo`):** `build/onyx-p013-p05-p08-ab862c2f-beb2-469a-a96f-9ada371b45c8` (`before/`, `after/`, `patches/`, `SHA256SUMS.txt`). Исходные версии: `start.bat` `0E046FE7…`, `BUILD-INFO.txt` `8418F2FE…`, `onyx_d27_report.py` `2A21F42F…`, `test_onyx_d27_report.py` `095CCD96…`.
- **Следующий аппаратный прогон:** пользователь запускает `final_build\start.bat`, вводит латинскую `C` и нажимает Enter (180 с). Ничего открывать не надо, даже при яблоке дождаться возврата и прислать новый файл `final_build\logs\session-*.txt`.

## Предыдущий прогон 22-12-44 · диагностическое ядро на RB+SA+CI

**[Прогон 22-12-44](final_build/logs/session-2026-12-21_22-12-44.txt) не принят. Пользователь сообщил, что почти не мог управлять телефоном из-за редких обновлений экрана.** Исходный анализатор E699BE14 вернул 0 и strict_ok=true. Он исключал signal 9 из service_crashes и не различал причины SIGKILL. Обновлённый анализатор `2A21F42F…` отклоняет этот прогон (`watchdog_events=20`). По журналу нет повторения массовых SIGBUS и окончательных отказов RAMFS. Ядро добавило диагностику, поведение аллокатора осталось прежним. Одного прогона для закрытия P0-1 недостаточно.

### Подготовка режима P (P0-R) и обновление анализатора (P0-5 / P0-12 / P0-8) — ПК-проверка пройдена, аппаратный прогон предстоит

- **Статус:** ПК-правки и проверки выполнены 21 декабря 2026; аппаратный прогон ещё не выполнялся. Четыре образа комплекта (`hakios-kernel` `0A696879…`, `root.apfs` `C49430C3…`, `system.apfs` `8B1AC0A7…`, `onyx-boot.img` `93D3F60B…`) и метка `%TEMP%\onyx-d27-last-system-apfs.stamp` (`4277018624:639334732858124212`) не изменялись. Реальный `start.bat`, USB, fastboot и телефон не запускались. Автоматическая проверка отчёта отделена от подтверждения отзывчивости UI пользователем (P0-R закрывается только после подтверждения управления).
- **Лаунчер и упаковщик (`P0-R` / `P0-8`):** `final_build\start.bat` (`18 137` Б, UTF-8 без BOM, CRLF, SHA-256 `0E046FE7FAA24905F4FB5465FEE129B26E841ACB0B0513F3BB9DD5B378F29F28`) дополнен необязательным режимом `P`/`p` (180 с, профиль `backboardd`, два дополнительных токена и один `loader_return_after=180`) со сбросом `PROFILE_UI` и `SESSION_SEC` при каждом входе в `:ASK_TIME`. Безопасный стенд подмножества меню подтвердил тождественность режимов `Enter`, `0`, `180`, `600` и повторного ввода после ошибки (`abc` → `300`) прежнему `start.bat`, корректность `P`/`p` и отсутствие утечки состояния в одном процессе (`P` → `Enter`, `P` → `0`). Изолированный прогон `final_build\tools\mkpayload.ps1` подтвердил формат XNUP и длину `cmdline` `<1024` Б (`Enter`: `45 941 496` Б / `504` Б; `P`: `45 941 544` Б / `547` Б; `0`: `45 941 464` Б / `480` Б; `600`: `45 941 496` Б / `504` Б).
- **Анализатор и тесты (`P0-5` / `P0-12`):** `tools\onyx_d27_report.py` (`32 801` Б, SHA-256 `2A21F42FE3ACBDE614063637E0F69986E60BB8707C349C46E86F4E9B6C831766`) и `tools\test_onyx_d27_report.py` (`39 416` Б, SHA-256 `095CCD96455E2EF6CAA510BB7091B569DABA42DBF8248411F8A43DE64C2704B3`) синхронизированы с `final_build\tools\` (хеши совпадают). Пройдены `32/32` тестов в обеих папках. Повторный прогон 7 исторических логов (`--json --p0` возвращает `1`, без утечки идентификаторов): `service_crashes` 29/4/28/22/5/63/0, `ui_signal_exits` 2/11/0/2/0/3/0, `watchdog_events` 1/0/0/0/0/0/20. На `22-12-44`: `watchdog_events=20` (19 подтверждены `exit`), `service_sigkills=26`, `fb_windows=26` (последние 6: `339` кадров / `30 211` мс, `243` паузы ≥90 мс), единственная причина автоматического отказа — `watchdog_events=20`. На `21-55-53`: 1 watchdog (`AegirPoster[424]`).
- **Резерв и откат (`P0-Repo`):** `build/onyx-p0r-p05-p012-bab1e641-d01e-4de9-83f7-2bfa24a3cb8e` (`before/`, `after/`, `patches/`, `SHA256SUMS.txt`). Исходные версии: `start.bat` `3F78316B…`, `BUILD-INFO.txt` `BEFD65BD…`, `onyx_d27_report.py` `E699BE14…`, `test_onyx_d27_report.py` `6C998288…`.
- **Следующий аппаратный прогон:** пользователь запускает `final_build\start.bat`, вводит латинскую `P` и нажимает Enter (180 с). При появлении экрана — один короткий свайп и повтор через 10–15 с, если получится; разблокировка и открытие обоев не требуются. Даже при неработающем UI достаточно итогового лога `final_build\logs\session-*.txt` и описания реакции.

### Привязка и наблюдения

Вложение и файл в logs совпали, 829 947 байт, SHA-256 `A8773C9E3F807DA64055CE5AC50A9EC6D58F44BBCF5EE731F246A2D95A40F258`. Строки 2–3 дают размеры 0x133b090 и 0x1895000. Сверены сохранённый манифест BEFD65BD…, хеши на ПК, метка CI `4277018624:639334732858124212` и новые поля диагностики в самом логе. Хеши с телефона не считывались.

| Файл прогона 22-12-44 | SHA-256 |
|---|---|
| hakios-kernel | `0A696879F4B6374FF95E016F11903A66895D5900A8DE9A44CC2ED8E317FB13B7` |
| root.apfs | `C49430C32B313CE4BFA9B60A3E1376F2DB86149AC7568C4B9CB5B889924FC0E8` |
| system.apfs | `8B1AC0A7665760797656A34F0D683F6C14C8C68971D0EBAE231CAD12EBC98754` |
| onyx-boot.img | `93D3F60B3E701DE4952447BD0E731619E7046FC1B2B0F0D4F935CC43A606DBB2` |

- Один запуск, 180 с, bootcpu=1, cpus=7, fb_hz=60, thermal=2. 180 отсчётов tl за 179,452770 с. Пик 74,6 °C (3472), предел до 3/17 (5261). Нет panic, выходов UI, зарегистрированных аварий служб по сигналам кроме SIGKILL, отказов GPU submit и SQLite FULL. Power=0. Жесты и пробуждение требуют отдельного подтверждения.
- THP активен (1318), Adreno 825 у backboardd, iconservicesagent и WidgetRenderer_Default (1468, 2754, 2936). Swap 5 есть (5808), три буфера, 26 сообщений о показе без flush timeout/underrun. 74 уникальных окна fps до expired, 559 интервалов за 21 119 мс движения, около **26,5 FPS**, 239 интервалов свыше 34 мс. Паузы от 90 мс исключены самим счётчиком. Сценарий отличается от предыдущего, этот результат не доказывает ускорение.
- Таймер истёк на 5319, GMU slumber на 5324. Радио поднялось (1380), подключения нет (6467). На 6468–6475 от WLAN_MODE 4 в 293,491848 с до штатного отключения в 293,626451 с прошло 0,134603 с. END на 6477. Прежний таймаут -60 в этом прогоне не повторился.

### P0-R · интерфейс практически не реагировал

По наблюдению пользователя взаимодействие с экраном было почти невозможно. Выбор обоев не подтверждён. Автоматический запуск расширений не доказывает осознанное открытие галереи. Оценивать зависание в первую очередь по [MiniIOMobileFramebuffer.cpp](drivers/iokit/MiniIOMobileFramebuffer.cpp), IOMobileFramebuffer::show (2428–2459, 2691–2714), FRAME_PAUSE=90 (92), отчёт интервалов (2185–2190). Показатель while moving отбрасывает длинные паузы и пропускает окна с менее чем двумя короткими интервалами.

- В 13 последних отчётах с 4383 по 5302 записано 697 кадров за 65 599 мс, **10,63 кадра/с** с учётом времени между кадрами. Это темп обработки кадров драйвером. Число полезных обновлений картинки и задержка от касания неизвестны.
- В последних шести окнах (4926–5306) 339 кадров за 30 211 мс, 243 интервала ≥90 мс. В одном окне (5066–5070) 47 таких интервалов при 52 кадрах за 5015 мс, среднее в драйвере 4167 мкс и ожидание GPU 2059 мкс. Интервалы в статике тоже попадают в pauses. Нельзя считать каждый из них зависанием.
- В окнах 4076/4105 до первой группы Poster уже только 40/42 кадра примерно за 5 с. Обои не объясняют начало проблемы. В последнем окне (5302) 55 кадров за 5053 мс, 7550 мкс в драйвере, 876 мкс ожидания GPU. Проверить темп поступления кадров, работу backboardd, обработку ввода и ожидания. Средние значения не исключают редких задержек GPU. Отдельно исключить постоянную статичную картинку при продолжающемся выводе.

### P0-1 и P0-3 · что показал резерв RAMFS

| Строки | Время ядра, с | Результат |
|---|---|---|
| 6405–6406 | 290,063132 → 290,063144 | primary kr=3 wait=0, shared-ok через 12 мкс между записями, slabs=153 room=256 pages_in_use=19392, shared 0→1 |
| 6412–6413 | 293,428147 → 293,428161 | primary kr=3 wait=0, shared-ok через 14 мкс между записями, slabs=154 room=256 pages_in_use=19494, shared 1→2 |

Максимальный опубликованный shared_peak=2 при лимите 256, slab_pages=128. Отсутствуют записи shared-cap, shared-fail, meta и page allocation failed. В отчёте ramfs_failures_min=null. Публикация по степеням двойки даёт нижнюю границу, время между сообщениями включает стоимость вывода. Нет оснований увеличивать лимит. Повторить нагрузку 21-33-25 на обычном профиле без профилировщика.

### P0-12 · таймауты при запуске расширений обоев

| Процесс | PID с началом перенаправления stderr Metal | PID с device: Adreno | SIGKILL с 0x8badf00d от runningboardd | Выход с этим кодом |
|---|---:|---:|---:|---:|
| AegirPoster | 6 | 0 | 5 | 5 |
| MercuryPosterExtension | 18 | 1 | 15 | 14 |

Дедупликация по имени и PID внутри файла. На 4321–4364 начинается первая группа. На 4413–4436 видны первые принудительные завершения, на 5085 заканчивается пятая группа. У PID 368 запрос watchdog на 5015, итог namespace 15 code 0 на 5019. У PID 327 две строки выхода с разными причинами (4421–4422). Поэтому отдельно учитываются 20 PID с запросом и 19 с подтверждением этой причины в строке выхода. Всего 26 уникальных service_sigkills, шесть остальных не относятся к этой группе. Поздние PID 389/393/395/396 на 5252–5259 не успели дать сопоставимый результат до таймера. В [старом логе 21-55-53](final_build/logs/session-2026-12-20_21-55-53.txt) тот же код у AegirPoster[424] на 6227–6228.

Для AegirPoster[329] видны unnest в 224,943209 с и corpse в 236,287696 с (6198, 6242). Следующие события для 346/358/370/381 в 247,421361 / 259,055923 / 270,659063 / 282,232332 с (6270, 6311, 6341, 6378). Это повторение с интервалом примерно 11–12 с. Последнее событие предшествует первому primary на 7,83 с. Временная связь с отказом RAMFS не установлена.

В [HakiosMetalCA.m](components/metal/plugin/plugin/HakiosMetalCA.m) между строками 3144 и 3206 расположены перенаправление stderr, подготовка кэша, вызов native_bridge_metal_open и получение имени устройства. Для Mercury[376] метка device появилась (5074), затем процесс также завершён (5084). По отсутствию сообщения у остальных нельзя определить конкретную точку ожидания. Соответствие исходника бинарнику R1 при будущей правке проверить отдельно. Прежний assert pipelineState в NUNICalliope не воспроизведён. Следующий шаг — снять профиль backboardd и проверить реакцию на ввод по [плану](PERFORMANCE.md), не менять содержимое CI.

## Предыдущий прогон RB+SA+CI · 21-33-25

**[Прогон 21-33-25](final_build/logs/session-2026-12-21_21-33-25.txt) отклонён.** Прежние ошибки загрузки CoreImage и SIGSEGV исчезли из этого лога. Появились массовые SIGBUS, ошибки выделения памяти и записи. Для следующего сравнения сохраняем тот же system, добавляем диагностику RAMFS по [плану](PERFORMANCE.md).

### Подготовка комплекта с диагностическим ядром P0-1 на CI (ПК-проверка пройдена, аппаратный прогон предстоит)

- **Статус:** ПК-установка и проверки по P0-8 завершены 21 декабря 2026; аппаратный прогон на телефоне ещё не выполнялся (запускает пользователь через `final_build\start.bat`, Enter, 180 с; `SKIP` этапа 5 для неизменного `system.apfs` ожидаем). Диагностическое ядро само по себе P0-1 не закрывает.
- **Кандидат и бинарная проверка:** `build/onyx-ramfs-shared.hp7LOH/mach.development.bcm2837` (`20 164 752` Б, SHA-256 `0A696879F4B6374FF95E016F11903A66895D5900A8DE9A44CC2ED8E317FB13B7`), `SHA256SUMS` совпал (`before.kernel` `D8A4E0A40C773A1602C1CCACC0FD4BD4B34FB2E9ED4E2205C6792EC478220A45`, `kernel.log` `5DFF5C6C7B5DF359F1AAD030FF71D2CDC18AB515DB014A2F930095E32D7CF9B4`). Локально через `python -B` подтверждены строки `shared-cap`, `pages_in_use=%llu slab_pages=%u`, `shared_peak=%u` (по 1 вхождению).
- **Установленный комплект `final_build\` (сверено после `[IO.File]::Replace`):**

| Активный файл комплекта | Размер, Б | SHA-256 |
|---|---:|---|
| `final_build\hakios-kernel` | 20 164 752 | `0A696879F4B6374FF95E016F11903A66895D5900A8DE9A44CC2ED8E317FB13B7` |
| `final_build\root.apfs` | 25 776 128 | `C49430C32B313CE4BFA9B60A3E1376F2DB86149AC7568C4B9CB5B889924FC0E8` |
| `final_build\system.apfs` | 4 277 018 624 | `8B1AC0A7665760797656A34F0D683F6C14C8C68971D0EBAE231CAD12EBC98754` |
| `final_build\onyx-boot.img` | 1 585 152 | `93D3F60B3E701DE4952447BD0E731619E7046FC1B2B0F0D4F935CC43A606DBB2` |
| `final_build\BUILD-INFO.txt` | 9 239 | `BEFD65BDB5A462E79E1CE432129DE53160D180D1266D1149BB0B15EA25188201` |

- **PackOnly и инструменты:** `test-onyx-d27-pack.ps1` (`ALL PACK-ONLY TESTS PASSED`) и `boot-onyx-d27.ps1 -PackOnly` (`45 941 496` Б, SHA-256 `670A4CDAAB4634A046F3C2DAA9EC65E7FBA1659E4354208895B7863751EC121C` до замены и `93D8E6C8D0A53104B1C09E64D07E19CC9B510A6602D75A7605C3D53B312AB1B9` после замены; отличие хешей обусловлено полем `epoch=` в cmdline). Анализатор `tools/onyx_d27_report.py` (`E699BE145E5FF51FFFC948E392BBB7C9DDF0C5B243AF77003E8F9073211FB052`) и `tools/test_onyx_d27_report.py` (`6C9982888CA0EDDD97C4A081DC55498D100CD99A57715808512232A8CC952FA6`) синхронизированы с `final_build/tools/`, пройдены `25/25` тестов. Метка `%TEMP%\onyx-d27-last-system-apfs.stamp` (`4277018624:639334732858124212`), `start.bat`, `root.apfs`, `system.apfs` и `onyx-boot.img` не изменялись.
- **Резерв отката:** `build/onyx-before-kernel-76c97f3f-d7ae-4eed-be05-51faa27172d4` (`hakios-kernel` `20 164 648` Б, SHA-256 `9C3A3CD6044F6ACDD024C0C4BB3B9E5169E6F8E5AD9C8020E157BDE940F70F15`; `BUILD-INFO.txt` `7 729` Б, SHA-256 `6B3808C5BAAC8E344999E4DF3E532B147FBF7A21A37310F14D6D07B57696BFCB`).
- **Архив итерации:** `build/onyx-p0-shared-p05-b66515e6-e7f6-4358-98db-c50c00156550` (`before/`, `after/`, `patches/p0-1-ramfs-shared-cap.patch`, `patches/p0-5-onyx_d27_report.patch`, `patches/p0-5-test_onyx_d27_report.patch`, `SHA256SUMS.txt`).

### Привязка CI

Вложение и файл в logs совпадают, 1 287 406 байт, SHA-256 `C54E6F19B86734F95D0C4639EBCC8B55ABC7C41E4382F59A39E78FBF96EE5144`. Этап 5 записал `4277018624:639334732858124212` в 21:30:13. Метка соответствует CI. В строках 2–3 размеры 0x133b028 и 0x1895000. Сверены манифест и SHA-256 файлов на ПК. Сам телефон хеши в журнал не передаёт.

| Файл прогона CI | SHA-256 |
|---|---|
| hakios-kernel | `9C3A3CD6044F6ACDD024C0C4BB3B9E5169E6F8E5AD9C8020E157BDE940F70F15` |
| root.apfs | `C49430C32B313CE4BFA9B60A3E1376F2DB86149AC7568C4B9CB5B889924FC0E8` |
| system.apfs | `8B1AC0A7665760797656A34F0D683F6C14C8C68971D0EBAE231CAD12EBC98754` |
| onyx-boot.img | `93D3F60B3E701DE4952447BD0E731619E7046FC1B2B0F0D4F935CC43A606DBB2` |

### События CI по времени ядра

В конце журнала повторяются сохранённые фрагменты и отдельно выгружен кольцевой буфер ядра (13123–13124, начало обрезано). Порядок строк разных секций не задаёт порядок событий.

| Время, с | Строки | Событие |
|---|---|---|
| 126,611288…306,074268 | 529–10859 | 180 разных tl за 179,462980 с. Таймер 180 с, 7 CPU, bootcpu 1, fb_hz 60, thermal 2 |
| 176,298…198,761 | 13196–13198, 13380–13381 | Уже видны primary kr=3 и успешный резервный путь. shared-ok достиг 32. В 176,382 с free/available/wired 435/2506/4597 МБ |
| 218,440977 | 4111–4145, 13456 | Первый SIGBUS у assetsd[241], метка создания corpse за 0,370708 с до первого shared-fail |
| 218,811685…218,811696 | 13457–13459 | shared-fail wait=1 kr=3 count=1, inode 17480 off 704512 spare=0 pages=16123/253920 quota=0 |
| 236,387 | 13523 | free/available/wired 31/1278/5128 МБ, RAMFS 220 МБ |
| 283,366090…285,746695 | 13753–13764 | primary и shared-fail достигли 4096. page allocation failed (4096 total), inode 20461 off 6291456 pages=16600/253920 wait=0 quota=0 |
| 296,392 | 13802 | free/available/wired 95/1479/4987 МБ, RAMFS 226 МБ |
| 306,378862…316,392170 | 10861–10866, 13846, 13895–13896, 14151–14155 | После expired GPU завершился, GMU slumber. Wi-Fi без подключения, WLAN_MODE 4 с 306,391182 до -60 за 10,000988 с. DSP не подтвердил остановку, далее TrustZone off и END |

Счётчики публикуются по степеням двойки и перекрываются. Минимум 4096 отказов, складывать числа нельзя. При первом отказе занято около 6,35% квоты. В `fs/ramfs/ramfs.c:390–425` shared-fail означает реальную неудачу повторного kmem_alloc с KMA_DATA_SHARED после KERN_NO_SPACE. В `ramfs_store:998–1009` нехватка spare также приводит к ENOSPC. В этом логе нет meta из двух прошлых запусков. В `drivers/iokit/MiniIOSurface.cpp:888–900` при невозможности получить surfaceMemory возвращается kIOReturnNoMemory (лог 4385–4394, 8685 даже для 65536 байт). CoreData SQLite 13 на 4720–4723, ShaderCache storageFull OS error 28 в /var/tmp//m2v на 4846 и 10550. Совпадение симптомов требует проверить давление на память. Утечка, конкретная причина KERN_NO_SPACE, связь всех SIGBUS с RAMFS и влияние шести библиотек не доказаны.

### Аварии и допуск

- Исходный `--json --p0` вернул 1. Среди 90 записей служб вручную проверено 27 пар короткого имени hakios и полного exec (например, ReportCrashServi[283], 4210). Совпадают PID, сигнал и первые 16 символов. После объединения **63 аварии служб, все SIGBUS**, 56 впервые замечены до expired и 7 после. Повторы сохранённых секций не учитывались. Остальные причины отказа — ui_signal_exits=3, springboard_crashes=1, backboardd_crashes=1, ramfs_failures_min=4096, ramfs_event:shared-fail=4096, sqlite_full, missing_swap5.
- После expired два падения UI входят в три выхода. SpringBoard[30] и backboardd[34] получили SIGBUS (10951/10980, 11097/11125, метки 13909/13943), затем runningboardd[29] завершил SpringBoard[487] сигналом 9 (11180–11181). Это окно ожидания Wi-Fi. Причинная связь с Wi-Fi не установлена.
- iconservicesagent[68] получил Adreno (2772), затем SIGBUS у [68] и [327] (4680/4708, 10516/10543). PC 0x1bfaf5ec8 совпадает с SpringBoard, FAR различны. В RB+SA было пять SIGSEGV. Отсутствие прежнего сообщения Failed to load ci_* не доказывает полноценную работу CoreImage. safetyalertsd[221] присутствует (13574), прежний abort не повторился. WidgetRenderer_Default[211] получил SIGBUS (11051). AegirPoster[245] виден при SIGKILL после таймера (11183/11207), выполнение прежнего пути рендера не подтверждено.
- THP 1329, backboardd и Adreno 825 на 1429. Три буфера, 28 отчётов flip без flush/underrun. В доступной части журнала нет panic и отказов GPU submit. На 13232–13238 есть swap 6 (#5), 7 и 8. Буквальный swap 5 не сохранился, строгая проверка остаётся отрицательной. Пик 75,0 °C, предел до 8/17, перед таймером 66,8 °C. Power count=0 (13784). Разблокировка, жесты, выбор обоев и пробуждение требуют наблюдения пользователя.

## Предыдущий прогон RB+SA

**RB+SA не прошёл P0.** В [журнале 20-46-15](final_build/logs/session-2026-12-21_20-46-15.txt) остались пять аварий iconservicesagent и один зарегистрированный отказ RAMFS. Прежних аварий safetyalertsd нет, процесс присутствовал. Подробный план следующего сравнения — [P0-9](PERFORMANCE.md#p0-9--coreimage-у-iconservicesagent).

### Привязка прогона RB+SA

Вложение и локальный файл совпали, 834 135 байт, SHA-256 `C099D6FD1C01304ECAFAE30C88A74310AD96C5FD40B42203B8FF115D18738B1D`. В 20:43:13 записана метка этапа 5 `4274270208:639334680387588977`, журнал сохранён в 20:46:15. В строках 2–3 размеры 0x133b028 и 0x1895000. Привязка основана на манифесте, метке передачи, размерах и повторной сверке SHA-256 на ПК. Хешей в журнале нет.

| Файл прогона RB+SA | SHA-256 |
|---|---|
| hakios-kernel | `9C3A3CD6044F6ACDD024C0C4BB3B9E5169E6F8E5AD9C8020E157BDE940F70F15` |
| root.apfs | `C49430C32B313CE4BFA9B60A3E1376F2DB86149AC7568C4B9CB5B889924FC0E8` |
| system.apfs | `8D2EA8808AC5E1BA8D7A6C5DEE5A32DE928B2994E0C70F93B4EBCCE4CF7DB5E2` |
| onyx-boot.img | `93D3F60B3E701DE4952447BD0E731619E7046FC1B2B0F0D4F935CC43A606DBB2` |

`python -B tools/onyx_d27_report.py --json --p0 final_build/logs/session-2026-12-21_20-46-15.txt` вернул 1. Причины `service_crashes=5`, `ramfs_failures_min=1`, `ramfs_event:meta=1`. Последние две описывают один эпизод. Нумерация строк по `rg -an`.

| Проверка | RB 20-15-56 | RB+SA 20-46-15 | Наблюдения RB+SA |
|---|---:|---:|---|
| safetyalertsd | 12 SIGABRT | 0 | На 6363 memorystatus переводит PID 231 в idle band в 243,940038 с. Это подтверждает наличие процесса. Нет прежнего nil и признаков аварийного перезапуска. Доставка уведомлений не проверялась |
| iconservicesagent | 4 SIGSEGV | 5 SIGSEGV | PID 68, 346, 350, 357, 361. Все до таймера, одинаковые PC/LR и FAR |
| WidgetRenderer_Default | 0 SIGABRT | 0 SIGABRT | PID 201, Adreno и поверхности на 2962–2972 и 5126–5130 |
| AegirPoster | 6 SIGABRT | запуск не подтверждён | В 2406, 2646, 2824, 4174 имя только в перечне клиентов Metal. Проверить астрономические обои отдельно |
| backboardd / SpringBoard | 1 / 1 после таймера | 0 / 0 | Нет выходов до или после expired |
| RAMFS meta / page allocation failed | 1 / 1 | 1 / 1 | В обоих случаях wait=0, kr=6, spare=0, offset=16384, quota=0 |
| Wi-Fi, запрос mode=4 → выключение | 10,001 с до ошибки -60 | 0,130769 с до подтверждения | 6648 → 6670, DSP подтвердил остановку. Сеть не подключена, строка 6647 |

**CoreImage.** Строки 4828–4878, 4896–4916, 4948–4969, 5034–5069, 5363–5377. Для первых четырёх PID всего 24 сообщения о шести ci_*. У 357 строки загрузки перемежаются со сбоями. Для 361 записан только тот же тип сбоя без этих шести сообщений. Повторы с разными SP у 68 и 357 и секции kept lines на 5139 и 5492 не считать отдельными процессами. PC/LR 0x1b6f6682c/0x1b6f66814 минус slide 0x111dc000 дают 0x1a5d8a82c/0x1a5d8a814. Они совпадают с RB и лежат в ранее сверенном диапазоне CoreImage, FAR 0x28. Проверяем гипотезу о недостающих ресурсах отдельно от изменения ядра.

**RAMFS.** На 6381–6382 в 246,839958 с отказ выделения метаданных, через 11 мкс отказ страницы inode 16788 при 21686/253920 страницах. Это раньше первого SIGSEGV (строка 4826 даёт 258,480701 с). Направление причинной связи не установлено. На 6378–6379 счётчики primary/shared-ok достигли 128, на 6388–6389 уже 256, на 6455–6456 минимум 1024. Текущая занятость общего резерва неизвестна. SQLite full не зарегистрирован.

**Время, экран и нагрев.** Один полный запуск, 180 с, 7 CPU, bootcpu=1, thermal=2, 60 Гц. Между 180 уникальными tl на 529 и 5428 прошло 179,428401 с. Первый видимый swap 3 через 42,369 с (5904), swap 5 через 43,791 с (5922). Три буфера, 26 отчётов без flush timeout и underrun. На 1429 Adreno 825 у backboardd[34]. Нет отмеченных panic, render-loss и отклонённых submit. Пик 84,0 °C на 4763–4764 при critical 95 °C. Максимальное ограничение 10/17 на 5075, последний tl 62,8 °C. Условия простоя не установлены. THP активен (1329), последний счётчик питания 0 (5071). Жесты, блокировка и визуальное качество требуют наблюдения. Таймер истёк на 5430, GPU завершил работу без ожидания на 5432, GMU slumber на 5435, финальный буфер на 5650, END на 6672.

## Предыдущий прогон RB

**RB завершил 180-секундный прогон и не прошёл P0.** [Журнал 20-15-56](final_build/logs/session-2026-12-21_20-15-56.txt) совпал с вложением, 938 597 байт, SHA-256 `163845E6B0471F515685B800F58C85E2024580C2F8986B8A16D5D10379F7F00D`. Перенос драйверов отложен. Следующее сравнение по [плану](PERFORMANCE.md) проверяет только пакет Safety Alerts.

### Привязка прогона и сравнение с R1

В 20:12:44 обновлена метка передачи `4273373184:639334673142575819`, соответствующая RB. Лаунчер пишет её после успешного stage (`final_build/start.bat:273–281`). Журнал записан в 20:15:56. Строки 2–3 дают размеры ядра и root. В 2840 есть попытка загрузки RenderBox/archive.metallib. Перед сменой образа на ПК повторно сверены SHA-256. В самом журнале хешей нет.

| Файл прогона RB | SHA-256 |
|---|---|
| hakios-kernel | `9C3A3CD6044F6ACDD024C0C4BB3B9E5169E6F8E5AD9C8020E157BDE940F70F15` |
| root.apfs | `C49430C32B313CE4BFA9B60A3E1376F2DB86149AC7568C4B9CB5B889924FC0E8` |
| system.apfs | `0AF07E103FB9F3DE89915E18EDA5AC71F6351BCA3A3101DE72DAF729FB900E17` |
| onyx-boot.img | `93D3F60B3E701DE4952447BD0E731619E7046FC1B2B0F0D4F935CC43A606DBB2` |

| Событие | R1 | RB | Строки RB по rg -an |
|---|---:|---:|---|
| iconservicesagent | 11 SIGABRT | 4 SIGSEGV | 5445–5451, 5532–5538, 5575–5581, 6277–6283. PID 69, 388, 398, 405 |
| WidgetRenderer_Default | 5 SIGABRT | 0 SIGABRT | 2955–2960 Adreno у PID 207. SIGKILL 6456 после таймера |
| safetyalertsd | 12 SIGABRT | 12 SIGABRT | 3253–3257, 6560–6564. 11 до expired, последний PID 413 после него. userabort 7833–8336 |
| AegirPoster | 0 SIGABRT | 6 SIGABRT | 4513, 4670, 4789, 5070, 5132, 5212. PID 332, 340, 351, 356, 360, 367 |
| backboardd / SpringBoard | 0 / 0 | 1 / 1 | Оба выхода после expired. Строки 6363, 6391, 6410, новые PID 410 и 412 на 6553, 6664 |

`python -B tools/onyx_d27_report.py --json --p0 final_build/logs/session-2026-12-21_20-15-56.txt` вернул 1. Причины `ui_signal_exits=2`, `service_crashes=22`, `ramfs_failures_min=1`, `ramfs_event:meta=1`. Из 22 аварий 21 до таймера и одна после. UI считается отдельно. Дубли kept lines и финального буфера исключены. Одинаковая нагрузка на R1 и RB не установлена.

* **Графика.** У всех четырёх PID перед SIGSEGV шесть отказов загрузки ci_*. С учётом slide 0x1fa4000 PC/LR равны 0x1a5d8a82c и 0x1a5d8a814, FAR 0x28. По таблице 4759 images локального dyld-strip это диапазон CoreImage [0x1a5d70000, 0x1a6322000). У шести AegirPoster одинаковые первые семь адресов userabort (7960, 7978, 7995, 8013, 8035, 8050). Два адреса без slide 0x29a1b81f4 и 0x29a187ddc внутри NanoUniverse [0x29a175000, 0x29a1e0000). В 5069 зафиксирован assert pipelineState != nil. Причинность проверять раздельными вариантами.
* **Время и экран.** Один запуск, 7 CPU, bootcpu=1, thermal=2, 60 Гц. 180 уникальных tl от 122905030 до 302304716 мкс, 179,399686 с (529, 6302). Первый видимый swap 3 через 42,637 с, swap 5 через 44,008 с (7533, 7550). Это не время готовности UI. Три буфера, 26 отчётов с нулевыми flush timeout и underrun. Нет отметок panic, render-loss или отказа submit. Пик 78,5 °C (5573), максимум 6/17 (5604), перед expired 72,6 °C, при завершении 60,4 °C и 0/17 (8377). THP активен (1328), последний отчёт кнопок 0 (5492). Жесты, блокировка, разблокировка и фактический возврат в fastboot требуют наблюдения.
* **RAMFS.** На 8076–8077, 272,371932 с, отказ метаданных wait=0 kr=6. Через 11 мкс нет spare, inode 16366, offset 16384, 23470/253920 страниц, quota=0. На 8161–8162 primary/shared-ok достигли 1024 событий каждого типа. Это накопленные нижние границы. SQLite full не зарегистрирован. Повторная запись конкретной страницы не подтверждена.
* **Завершение.** expired 6305, GPU вернулся без ожидания, GMU slumber 6310 и 8214. В 8287 WLAN_MODE=4 в 302,684915 с, в 8379 ошибка -60 в 312,685961 с, разница 10,001046 с. В 8381 DSP не подтвердил остановку, TrustZone завершил выключение, END 8383. У R1 запрос → сообщение об отключении заняли 0,134774 с (7537–7542). Во время задержки RB завершились backboardd[34] SIGTERM и SpringBoard[30] SIGKILL от runningboardd[29]. Отправитель SIGTERM не установлен. Нельзя приписывать перезапуск активной части прогона или считать Wi-Fi доказанной причиной. Сеть не подключена (6359).

### Контрольная сессия R1 до установки RB

| Проверка | Результат R1 |
|---|---|
| Файл | [08-03-55](final_build/logs/session-2026-12-21_08-03-55.txt), 855 809 байт, SHA-256 `C3FD1A7921174560FBA30CCBB729F034EBCDD414F8141771A5028293B060CCED` совпадает с вложением |
| Пара | Ядро P0+P1 `9C3A3CD6…`, root R1 `C49430C3…`. Размеры в строках 2–3 согласуются с парой. Текущий system `ABA2B050…` |
| Возврат | 180 с по cmdline, 179,577 с между отсчётами tl. expired 5879, GMU slumber 5884, kernel message buffer 6606, END 7544 |
| UI / графика | 0 выходов backboardd, 0 SpringBoard. Adreno 825, swap 5 и 3 буфера. В 24 отчётах нет underrun и flush timeout |
| RAMFS / SQLite | primary и shared-ok до отметки 32. Нет строки page allocation failed, shared-fail или SQLite full. Отсутствие счётчика не позволяет утверждать точный ноль |
| Температура и ввод | 82,1 °C на 2850–2851, ограничение 7/17 на 7273. THP активен, два нажатия питания. Успех жестов и разблокировки по этому логу не подтверждён |
| Wi-Fi | Radio up, перед завершением сеть не подключена. Трафик не проверен |
| Повторный разбор | Обновлённый `--p0` отклоняет R1 по 28 авариям служб |

### Реестр SIGABRT

| Процесс | PID без повторов | Интервал userabort, с по часам ядра |
|---|---|---|
| iconservicesagent | 68, 198, 236, 267, 289, 306, 322, 343, 363, 377, 392 | 170,246–285,529 |
| WidgetRenderer_Default | 220, 275, 307, 348, 380 | 198,565–288,098 |
| safetyalertsd | 205, 239, 268, 288, 302, 316, 333, 353, 371, 388, 394, 411 | 186,087–291,746 |

Проверено по сырому логу. После нормализации обрезанных имён множества PID по crash, exec и userabort совпадают. Во всех 16 случаях первых двух служб одинаковые пять кадров RenderBox. 12 исключений создания словаря согласуются с падениями safetyalertsd. В APFS подтверждено отсутствие двух metallib RenderBox и пакета com.apple.safetyalerts.gen.bundle. В распакованном 24B119 они есть. В [предыдущем полном логе](final_build/logs/session-2026-12-20_21-55-53.txt) у тех же служб было 10, 8 и 11 аварий. Требуется контроль на исправленном system.

## Проверки до аппаратного запуска

Далее приведены исторические результаты подготовки. После них [R1 установлен в final_build](final_build/BUILD-INFO.txt), исходный root v2 сохранён в `build/onyx-before-r1-7783383f-318b-4409-b053-6f6cff7408a7`. Для R1 штатная упаковка через mkpayload.ps1 дала 45 941 400 байт. Аппаратные результаты выше приоритетнее старых статусов.

## 1. Исправление анализатора логов (`tools/onyx_d27_report.py` и `tools/test_onyx_d27_report.py`)

### Внесённые изменения
- `D:\onyxios\darwin-27.2\tools\onyx_d27_report.py`:
  - Добавлены `RE_UI_EXIT = re.compile(r"\bexec:\s+(backboardd|SpringBoard)\[(\d+)\]\s+ends by signal\s+(\d+)\b")` и `LIVE_MARKER = "== KERNEL LOG (the kernel is still running) =="`.
  - В `parse_log_lines()` добавлены `live_snapshot: bool`, `ui_seen: set[tuple[str, int, int]]`, `ui_signal_exits: list[dict[str, Any]]` (дедупликация по `(process, pid, signal)` в пределах одного файла; сбор независим от `RE_CRASH`).
  - В `evaluate_strict()` добавлены keyword-only параметры `live_snapshot: bool` и `ui_signal_exits: list[dict[str, Any]]`; перед проверкой `panic` добавляются причины отказа `ui_signal_exits=<N>` и `live_snapshot`.
  - В `format_text()` добавлен вывод `live_snapshot`, счётчиков `ui_signal_exits` отдельно по `backboardd` и `SpringBoard` и списка `process[pid]/signal`. Поля `crashes`, старые проверки, CLI и `ramfs_failures_min=None` при отсутствии счётчика сохранены.
- `D:\onyxios\darwin-27.2\tools\test_onyx_d27_report.py`:
  - Расширены проверки `VALID_LOG` (пустой `ui_signal_exits`, `live_snapshot=False`) и неполного файла (`live_snapshot=False`, нет причины `live_snapshot`).
  - Добавлены тесты на префикс времени, дубли `kept lines`, одинаковый PID с разными сигналами и процессами, игнорирование другого процесса (`replicatord`) и строки `SIGKILL to`, независимость от `crashes`, снимок с маркерами завершения (`expired=True`, `end_marker=True`, `live_snapshot=True` → `FAIL`), вывод текста (`format_text`), `--json` и изоляцию двух файлов в одном вызове CLI.

### Фактические результаты тестов
1. `python -B -m unittest discover -s tools -p test_onyx_d27_report.py -v`
   - Результат: **9 tests OK** (`0.006s`), код возврата **`0`**.
2. `python -B tools/onyx_d27_report.py --json --strict final_build/logs/session-2026-12-20_21-55-53.txt final_build/logs/session-2026-12-21_07-30-32.txt`
   - Код возврата: **`1`** (оба исторических лога дают `FAIL`).

| Лог | `strict_ok` | `live_snapshot` | `crashes` (SB / BB) | `ui_signal_exits` (BB / SB) | `ramfs_failures_min` | `strict_failures` |
|---|---|---|---|---|---|---|
| `final_build\logs\session-2026-12-20_21-55-53.txt` | `False` | `False` | `0 / 0` | `1 / 1` (`backboardd[34]/15`, `SpringBoard[30]/9`) | `64` | `ui_signal_exits=2`, `ramfs_failures_min=64` |
| `final_build\logs\session-2026-12-21_07-30-32.txt` | `False` | `True` | `0 / 0` | `6 / 5` (`backboardd`: PID 34, 96, 135, 162, 169, 200 / sig 15; `SpringBoard`: PID 30, 100, 140, 164, 171 / sig 9) | `None` (`null`) | `ui_signal_exits=11`, `live_snapshot`, `not_expired`, `missing_end_marker`, `missing_swap5` |

---

## 2. Сверка уже внесённых P0-1…P0-4

### P0-1 (`fs/ramfs/ramfs.c`)
- Строка `265`: `#define RAMFS_SHARED_RETRY_MAX  256u` (повторно не увеличивалось).
- Строки `353–365`: `ramfs_release_retry()` без изменений.
- Строки `381–420`: `kma_flags_t flags = KMA_PAGEABLE | (wait ? KMA_NONE : KMA_NOPAGEWAIT);` (без `KMA_DATA`), лимит `ramfs_shared_retries < RAMFS_SHARED_RETRY_MAX`, fallback с `flags | KMA_DATA_SHARED`, телеметрия `ramfs_alloc_event()` (`primary`, `shared-ok`, `shared-fail`) сохранена.
- Строка `480`: `ramfs_release_retry(gone);` в `ramfs_page_free()` на месте.

### P0-2 и P0-3 (патчи ядра и готовые сборки)
- `git diff --stat HEAD`:
  - `kernel/patches/0002-platform-arm64.patch` (`+240/-7` в диффе): добавления в `osfmk/arm/arm_init.c`, `osfmk/arm/caches.c`, `osfmk/arm/caches_internal.h`, `osfmk/arm/pmap/pmap.c`, `osfmk/arm64/caches_asm.s`. Штатный `rtclock.c` не модифицирован (единственное совпадение `rtclock` в диффе — заголовок контекста перед новым блоком `caches_asm.s`).
  - `kernel/patches/0004-mach.patch` (`+427`): добавления в `osfmk/kern/sched_clutch.c`, `osfmk/kern/thread_group.c`, `osfmk/kern/thread_group.h`, `osfmk/kern/work_interval.c`.
  - `kernel/patches/0005-vm.patch` (`+26`): добавлен hunk для `osfmk/vm/vm_map.c`.
  - `kernel/patches/README.md` (`+8`), `NOTICE.md` (`+4`).
  - `LICENSES/other/BSD-2-Clause-Patent`: присутствует, SHA256 `41213C2388A26E76B0EF40A34A90E5A68861E7A62A2826A58D5F33ACC0CBF75A`.
- Готовые ядра и `kernel.log` подтверждены (повторное применение патчей и пересборка не выполнялись):
  - `build\onyx-perf-p0.20261220-2205\mach.development.bcm2837`: `20 141 352` байт, SHA256 `E8FBFF72D5339E5B2D89ADB4FBC6C6AFC9F6567102F77E5F013AC104CCDD8566` (совпадает с `SHA256SUMS`); `kernel.log`: `FAILED` = 0, `fuzz` = 0, финальная линковка `LD`/`STRIP`/`LIBTOOL`/`fake signature` + `with the Wi-Fi driver, linked with cctools's tools` чистая.
  - `build\onyx-perf-p0p1.20261220-2210\mach.development.bcm2837`: `20 164 648` байт, SHA256 `9C3A3CD6044F6ACDD024C0C4BB3B9E5169E6F8E5AD9C8020E157BDE940F70F15` (совпадает с `SHA256SUMS` и с `final_build\hakios-kernel`); `kernel.log`: `FAILED` = 0, `fuzz` = 0, финальная линковка чистая.

### P0-4 (`livelog.ps1`)
- `tools\livelog.ps1`: SHA256 `BAB04CC7FA1A80EE5DFF454225195AE9EDFA09043C32C96ECC086CDDD47CDCC3`, PowerShell AST Parser: `0` ошибок (`956` токенов).
- `final_build\tools\livelog.ps1`: SHA256 `BAB04CC7FA1A80EE5DFF454225195AE9EDFA09043C32C96ECC086CDDD47CDCC3` (идентичен), PowerShell AST Parser: `0` ошибок (`956` токенов).
- Fallback-поиск `fastboot.exe` на строках `29–35` (`$PSScriptRoot\fastboot.exe` и `$PSScriptRoot\..\final_build\tools\fastboot.exe`) проверен. Бесконечный опрос не запускался.

---

## 3. Офлайн-подготовка и проверка R3

- Временный каталог в WSL: `/root/onyx-r3.SDhD8z`
- Итоговый кандидат R3: `D:\onyxios\darwin-27.2\build\onyx-r3.3jgXlv\root26-darwin.apfs`
  - Размер: `25 784 320` байт (`6295` блоков по `4096` байт, `256` свободно)
  - SHA256: `F869F5E4C51AFA95B715AF2CE6F117BB260A6F9EB9A51EBFD41930447D201A56`
- Проверки целостности:
  - Исходный модуль `build/onyx-metal27.5LDAtS/HakiosMetal`: SHA256 `0228252c6f9ca2f16b57783c6ad12bfdfb957f09fc41c1a1f048ad33dccdea70` (`OK`).
  - Отсутствие `fw/network` и `etc/ssh/dropbear_ed25519_host_key` в копии дерева подтверждено.
  - `diff -qr --no-dereference "$W/current" "$W/tree"` до замены: расхождений нет (`PRE_DIFF_OK=1`).
  - `diff -qr --no-dereference "$W/tree" "$W/check"` после `mkapfs.py`: расхождений нет (`POST_DIFF_OK=1`).
  - `cmp "$BASE" "$W/check/lib/HakiosMetal.bundle/HakiosMetal"`: побайтово идентичен (`MOD_CMP_OK=1`, режим в дереве `0755`, размер `26 869 312` байт).
  - Сравнивали R3 с root v2 до установки R1. Проверка `diff -qr --no-dereference "$W/current" "$W/check"` показала единственное отличие в `lib/HakiosMetal.bundle/HakiosMetal`. Копия v2 сохранена в `build/onyx-metal27-v2.NJ87BQ/root26-darwin.apfs`.
  - Turnip (`lib/libvulkan_freedreno.dylib`) совпал с версией из root v2. Размер `10 559 600` байт, режим `0755`, SHA256 `4cc7d2a2efcefb756faf990c90ba7b4685c498747b89a0925d9c2095e782dfd6`.
  - Число записей: `109` (`89` файлов, `20` каталогов, `0` симлинков — `SYMLINKS_MATCH=1`). Права всех остальных `108` записей совпадают (`PERMS_MATCH=1`).

---

## 4. Сверка входных образов и сухая упаковка (`PackOnly`)

### Входные образы
| Переменная | Путь | Размер (байт) | SHA256 |
|---|---|---:|---|
| `$kOld` | `.\build\onyx-p0.SaRugN\mach.development.bcm2837` | `20 141 288` | `5FDB62D88713C7FFFB7F742F930EA7F2C1856EF9092DB02B6624911667FA23CE` |
| `$rOld` | `.\build\onyx-metal27.5LDAtS\root26-darwin.apfs` | `25 776 128` | `C49430C32B313CE4BFA9B60A3E1376F2DB86149AC7568C4B9CB5B889924FC0E8` |
| `$kNew` | `.\final_build\hakios-kernel` | `20 164 648` | `9C3A3CD6044F6ACDD024C0C4BB3B9E5169E6F8E5AD9C8020E157BDE940F70F15` |
| `$rNew` | `.\build\onyx-metal27-v2.NJ87BQ\root26-darwin.apfs` | `22 331 392` | `2D39B5A1A296C859BA746397477DE50E7C855EEEC02768812269D147E90724CC` |
| `$kP0` | `.\build\onyx-perf-p0.20261220-2205\mach.development.bcm2837` | `20 141 352` | `E8FBFF72D5339E5B2D89ADB4FBC6C6AFC9F6567102F77E5F013AC104CCDD8566` |
| `$rR3` | `.\build\onyx-r3.3jgXlv\root26-darwin.apfs` | `25 784 320` | `F869F5E4C51AFA95B715AF2CE6F117BB260A6F9EB9A51EBFD41930447D201A56` |

### Результаты `boot-onyx-d27.ps1 -SessionSec 180 -Cpus 7 -ForceSystem -PackOnly`
Все 4 упаковки завершились с кодом `0`, временные `.bin` удалены:

| Конфигурация | Пара | Размер XNUP (байт) | SHA256 (с текущим `epoch=...`) |
|---|---|---:|---|
| **R1** | `$kNew` + `$rOld` | `45 941 400` | `841CFEC81263BB317B763FF7A7D7675A2234171B3266885892111C7A078BDF7B` |
| **R2** | `$kOld` + `$rOld` | `45 918 040` | `A652E23C2E07051C7CAC6476F4707212CB669263B160439C034FD9D55153E9B5` |
| **R3** | `$kNew` + `$rR3` | `45 949 592` | `C0E35774E9EC79432EF92E6052140408535CBE4A7BA1953A4D6362D6DD8CB710` |
| **P0-only + rOld** | `$kP0` + `$rOld` | `45 918 104` | `6590A79091ED0415F6A996397EDBBE6264DBC4355F21E10DFE2E4AC4404CC68C` |

---

## 5. ПК-этап P0 завершён · сборка RB установлена в `final_build` (21 декабря 2026)

### P0-Repo
- HEAD: `e72c3edd61e1fde30a1588fabdfb6c00b97b861e` (`origin/common`, shallow).
- Пакет платы подтверждён: `arch/arm64/boot/dts/onyx/board.dts` (`A829DD99C090229AEEA25E852F7148D920DB053B0F2D7DD84DD9FF079C59083F`), `arch/arm64/boot/dts/onyx/soc.dtsi` (`E7F987835B59805F242C74EC6C52CE41D5906A3EB2A9AF44CE0EE77541A2C20C`).
- Снимок до правок сохранён в `build/onyx-p0-repo-snapshot-42f3e0e3`.
- Независимый архив итоговых изменений P0 (`p0-tracked.patch`, точные копии файлов, `SHA256SUMS.txt`) сохранён в `build/onyx-p0-changes-22d310b3-c8e8-4885-82b0-21722e23d28e`.

### P0-5 (`tools/onyx_d27_report.py` и `tools/test_onyx_d27_report.py`)
- Закрыты все замечания раздела возобновления: фильтрация `cmdline_tokens` по `P0_REQUIRED_CMDLINE_TOKENS` (устранена утечка `identity=`/`wifi_mac=` в JSON), проверка `cmdline_timer_sec` на строке `cmdline:` без подмены из `boot-args`, `run_count += line.count(RUN_MARKER)`, сбор `tl`-сэмплов только между `first_kernel_log_line` и `expired`, учёт буквального маркера `gpu-submit-reject` (`gpu_submit_reject_marker`), `missing_thermal_critical` в `evaluate_p0_extra`.
- Обе копии синхронизированы и проверены:
  - `tools/onyx_d27_report.py` и `final_build/tools/onyx_d27_report.py`: SHA-256 `19D6AECD7DF140921ABAA44D1300770B26024ED29370EF6F14955B2224A62698`
  - `tools/test_onyx_d27_report.py` и `final_build/tools/test_onyx_d27_report.py`: SHA-256 `F6BD0F2A83BF4838B6BC587C90CA64DFF5952C3ED1ED1933A71CF353C9BDD55B`
  - `python -B -m unittest discover -s tools -p test_onyx_d27_report.py -v`: **21 tests OK**.
  - `python -B -m unittest discover -s final_build/tools -p test_onyx_d27_report.py -v`: **21 tests OK**.
- Прогон `--json --p0` по трём историческим журналам (код возврата **`1`**, `identity=`/`wifi_mac=` в JSON отсутствуют):
  - `session-2026-12-20_21-55-53.txt`: `strict_ok=False`, `ui_exits=2`, `service_crashes=29`, `ramfs_failures_min=64`, `gpu_submit_rejections=[{135, 671}]`, `tl=180 / 179451605 мкс / peak 758`, `limit=4/17`, `power=0`, `wifi_joined=False`.
  - `session-2026-12-21_07-30-32.txt`: `strict_ok=False`, `live_snapshot=True`, `ui_exits=11`, `service_crashes=4`.
  - `session-2026-12-21_08-03-55.txt`: `strict_ok=False`, `live_snapshot=False`, `ui_exits=0`, `service_crashes=28` (включая `safetyalertsd[302]` с `["exec","hakios","userabort"]`), `tl=180 / 179577140 мкс / peak 821`, `limit=7/17`, `power=2`, `wifi_joined=False`, `strict_failures=['service_crashes=28']`.

### P0-4 (`tools/livelog.ps1` и `final_build/tools/livelog.ps1`)
- Обе копии идентичны: SHA-256 `D45D30558E4031378D179854022FE082B2C5A6A56822B700FDA9D63E64497510`, PowerShell AST Parser: `0` ошибок (`1011` токенов). Аппаратная проверка `-Once` на устройстве ожидает отдельного прогона.

### P0-6 и P0-7 (`darwin/tools/mkimage26.py`, сборки `control`, `rb`, `rb-sa`)
- При проверке прежнего контрольного дерева `/root/onyx-system-p0.tirIQ5/control` выявлено расхождение режимов доступа из-за `umask 077` (25 449 каталогов `0700` вместо `0755`, 4 файла `0600` вместо `0644`; в активном `final_build/system.apfs` каталоги `0755`, а все 4 контрольных rel побайтно совпали с `$IOS/image-tree-prune`). Предыдущие каталоги `build/onyx-system-p0.atnBEb` и `/root/onyx-system-p0.tirIQ5` сохранены без удаления.
- Выполнена чистая пересборка в новых каталогах (`W=/root/onyx-system-p0.yFIb9n`, `OUT=build/onyx-system-p0.w8MDiq`, `umask 022`, `unset METAL`, MPS не включены):

| Вариант | Файл | Размер (байт) | Запас до `0xffffffff` | SHA-256 | `7z t` | Дельта |
|---|---|---:|---:|---|---|---|
| **control** | `build/onyx-system-p0.w8MDiq/control.apfs` | `4 272 099 328` | `22 867 967` | `D32FDE38101E5CC9BC92FA352B61FDD711D2AA2593D92BF7C182BC1FD0CDC264` | OK | Только `HakiosImageID`; метаданные/режимы vs `image-tree-prune`: `89106/89106`, `0` расхождений |
| **RB** | `build/onyx-system-p0.w8MDiq/rb.apfs` | `4 273 373 184` | `21 594 111` | `0AF07E103FB9F3DE89915E18EDA5AC71F6351BCA3A3101DE72DAF729FB900E17` | OK | Только `HakiosImageID` + `RenderBox.framework/default.metallib` (`1 948 604` B, `0644`) и `archive.metallib` (`833 040` B, `0644`), сверено `7z x -so` |
| **RB+SA** | `build/onyx-system-p0.w8MDiq/rb-sa.apfs` | `4 274 270 208` | `20 697 087` | `8D2EA8808AC5E1BA8D7A6C5DEE5A32DE928B2994E0C70F93B4EBCCE4CF7DB5E2` | OK | Только `HakiosImageID` + `com.apple.safetyalerts.gen.bundle` (10 файлов, `en.lproj`/`en_GB.lproj`, все 6 обязательных файлов + `haptics.plist`, 3 `.loctable` с непустыми `en`/`en_GB`: 12, 168, 6 записей), сверено `7z x -so` |

### P0-8 · PackOnly и установка RB в `final_build\`
- `tools/test-onyx-d27-pack.ps1`: **ALL PACK-ONLY TESTS PASSED**.
- `boot-onyx-d27.ps1 -SessionSec 180 -Cpus 7 -ForceSystem -PackOnly`: `45 941 400` байт, код `0`.
- В `D:\onyxios\darwin-27.2\final_build\` атомарно установлен **только проверенный RB** (`system.apfs` → `0AF07E103FB9F3DE89915E18EDA5AC71F6351BCA3A3101DE72DAF729FB900E17`, `4 273 373 184` байт); `hakios-kernel`, `root.apfs`, `onyx-boot.img` сохранены от R1 и повторно сверены по SHA-256.
- Метка этапа 5 `start.bat` проверена: прежняя `4272099328:639322418674929656`, новая `4273373184:639334673142575819` (SKIP исключён).
- Резерв и откат к R1: `build/onyx-before-system-22d310b3-c8e8-4885-82b0-21722e23d28e/` (`system.apfs` `ABA2B050...` + прежний `BUILD-INFO.txt`).
- Кандидат `rb-sa.apfs` оставлен отдельно в `build/onyx-system-p0.w8MDiq/rb-sa.apfs` до получения аппаратного журнала RB.

### P0-7 и P0-8 · PackOnly и установка RB+SA в `final_build\` (21 декабря 2026, после 20-15-56)
- Локальная сессия завершена (активных процессов `start.bat`/`boot-onyx-d27`/`fastboot`/`livelog` нет).
- `tools/test-onyx-d27-pack.ps1`: **ALL PACK-ONLY TESTS PASSED**.
- `boot-onyx-d27.ps1 -SessionSec 180 -Cpus 7 -ForceSystem -PackOnly`: `45 941 400` байт, SHA-256 `0C469D3FD6AA7E363F67FE80577167404F11D967C7B2E2287B7746419D6E089B`, код `0`, временный `.bin` удалён.
- В `D:\onyxios\darwin-27.2\final_build\` атомарно установлен проверенный **RB+SA** (`build/onyx-system-p0.w8MDiq/rb-sa.apfs` → `final_build\system.apfs`), остальные три файла сохранены без изменений и перепроверены:
  - `final_build\hakios-kernel`: `20 164 648` Б, SHA-256 `9C3A3CD6044F6ACDD024C0C4BB3B9E5169E6F8E5AD9C8020E157BDE940F70F15`
  - `final_build\root.apfs`: `25 776 128` Б, SHA-256 `C49430C32B313CE4BFA9B60A3E1376F2DB86149AC7568C4B9CB5B889924FC0E8`
  - `final_build\system.apfs`: `4 274 270 208` Б, SHA-256 `8D2EA8808AC5E1BA8D7A6C5DEE5A32DE928B2994E0C70F93B4EBCCE4CF7DB5E2`
  - `final_build\onyx-boot.img`: `1 585 152` Б, SHA-256 `93D3F60B3E701DE4952447BD0E731619E7046FC1B2B0F0D4F935CC43A606DBB2`
- Резерв и откат к RB: `build/onyx-before-system-61441953-ecbf-4102-9ba2-277c1fecf586/` (`system.apfs`: `4 273 373 184` Б, SHA-256 `0AF07E103FB9F3DE89915E18EDA5AC71F6351BCA3A3101DE72DAF729FB900E17`; прежний `BUILD-INFO.txt`: SHA-256 `90BE22046A315E307F1A196BF1E0152433789763C93C8B67FC61169EC9FBC952`). Прежний резерв R1 (`build/onyx-before-system-22d310b3-c8e8-4885-82b0-21722e23d28e/`) и контрольные деревья сохранены.
- Метка этапа 5 `start.bat` проверена: сохранённая метка `%TEMP%\onyx-d27-last-system-apfs.stamp` не изменена (`4273373184:639334673142575819`), новая метка активного `system.apfs` — `4274270208:639334680387588977` (SKIP исключён).
- Список существующих логов в `final_build\logs\` до запуска RB+SA (4 файла): `session-2026-12-20_21-55-53.txt` (`ED3B7D46…`), `session-2026-12-21_07-30-32.txt` (`49FAE2C3…`), `session-2026-12-21_08-03-55.txt` (`C3FD1A79…`), `session-2026-12-21_20-15-56.txt` (`163845E6…`).
- Прогон RB+SA получен и разобран в начале отчёта.

### P0-9, P0-8 и офлайн-диагностика P0-1 · установка RB+SA+CI и сборка диагностического ядра (21 декабря 2026, после 20-46-15)
- Архив исходных копий до правок, обновлённых файлов и дельт этой итерации: `build/onyx-p0-ci-meta-changes-967f5355-b82c-4b06-b87a-154b080a27b9` (`SHA256SUMS.txt`):
  - `darwin/tools/mkimage26.py`: `421437A4…` → `E6B63658…` (`mkimage26.py.patch` `92E99CDB…`).
  - `fs/ramfs/ramfs.c`: `24742144…` → `81384CE0…` (`ramfs.c.patch` `EC7146A2…`).
- **P0-9 (`darwin/tools/mkimage26.py`, профиль `rb-sa-ci`)**:
  - Пройдены 5/5 проверок отказа до `rmtree` (другая плата, `--min`, `--metal`, без `--prune`, неизвестный профиль; маркер в одноразовом WORK сохранён).
  - Сборка в WSL Ubuntu root (`umask 022`, `unset METAL`, MPS не включены, `W=/root/onyx-system-p0.L3zir4`, `OUT=build/onyx-system-p0.2Zigvw`):
    - Файл: `build/onyx-system-p0.2Zigvw/rb-sa-ci.apfs` — `4 277 018 624` Б (запас `17 948 671` Б до `4 294 967 295`), SHA-256 `8B1AC0A7665760797656A34F0D683F6C14C8C68971D0EBAE231CAD12EBC98754`, `7z t`: `Everything is Ok`, `System/Library` `0755` / `drwxr-xr-x`.
    - Дельта против `/root/onyx-system-p0.yFIb9n/rb-sa` и `build/onyx-system-p0.w8MDiq/rb-sa-list.txt`: `89 122` → `89 128` записей (`+6`, `0` удалений, `0` изменений метаданных/прав/ссылок). Добавлены только 6 файлов `CoreImage.framework/ci_{stdlib,filters,raw}{,_stitchable}.metallib` суммой `10 826 573` Б (режим `0644`, побайтно сверены `cmp` с `$IOS/rootfs` и `7z x -so` из APFS) плюс `HakiosImageID`.
- **P0-8 · PackOnly и установка RB+SA+CI в `final_build\`**:
  - Активных сессий нет (`ACTIVE_SESSION_PROCS=0`).
  - `tools/test-onyx-d27-pack.ps1` (активные ядро + root R1): **ALL PACK-ONLY TESTS PASSED**.
  - `boot-onyx-d27.ps1 -SessionSec 180 -Cpus 7 -ForceSystem -PackOnly`: `45 941 400` Б, SHA-256 `4CEF0F7833330A7449D4CAF08433EC1B8627E6BBA6DB0B350635BBB9719C5965`, код `0`, временный файл удалён.
  - В `D:\onyxios\darwin-27.2\final_build\` атомарно заменены только `system.apfs` и `BUILD-INFO.txt` (`6B3808C5…`):
    - `final_build\hakios-kernel`: `20 164 648` Б, SHA-256 `9C3A3CD6044F6ACDD024C0C4BB3B9E5169E6F8E5AD9C8020E157BDE940F70F15` (без изменений)
    - `final_build\root.apfs`: `25 776 128` Б, SHA-256 `C49430C32B313CE4BFA9B60A3E1376F2DB86149AC7568C4B9CB5B889924FC0E8` (без изменений)
    - `final_build\system.apfs`: `4 277 018 624` Б, SHA-256 `8B1AC0A7665760797656A34F0D683F6C14C8C68971D0EBAE231CAD12EBC98754` (RB+SA+CI)
    - `final_build\onyx-boot.img`: `1 585 152` Б, SHA-256 `93D3F60B3E701DE4952447BD0E731619E7046FC1B2B0F0D4F935CC43A606DBB2` (без изменений)
  - Резерв и откат к RB+SA: `build/onyx-before-system-bac7b833-62ab-48dd-80a8-2f7e01ee7523/` (`system.apfs`: `4 274 270 208` Б, `8D2EA880…`; `BUILD-INFO.txt`: `6 678` Б, `F28E3562…`). Прежние резервы RB и R1 сохранены.
  - Метка этапа 5 `start.bat`: сохранённая `%TEMP%\onyx-d27-last-system-apfs.stamp` не изменена (`4274270208:639334680387588977`), новая метка активного `system.apfs` — `4277018624:639334732858124212` (SKIP исключён).
  - Список существующих логов в `final_build\logs\` (5 файлов): `2026-12-20_21-55-53` (`ED3B7D46…`), `2026-12-21_07-30-32` (`49FAE2C3…`), `2026-12-21_08-03-55` (`C3FD1A79…`), `2026-12-21_20-15-56` (`163845E6…`), `2026-12-21_20-46-15` (`C099D6FD…`).
- **P0-1 · офлайн-кандидат диагностического ядра (только диагностика, отказ RAMFS не исправлен)**:
  - Сборка в чистом `/root/xnu-12377-darwin27` без `--discard`: обновлена только 1 строка/файл (`ramfs.c`), скомпилирован только `ramfs.o`, линковка с Wi-Fi драйвером чистая (`FAILED`/`fuzz` отсутствуют).
  - Каталог артефакта: `build/onyx-ramfs-meta.0NbYwF/`:
    - `before.kernel`: `20 164 648` Б, SHA-256 `9C3A3CD6044F6ACDD024C0C4BB3B9E5169E6F8E5AD9C8020E157BDE940F70F15`
    - `mach.development.bcm2837`: `20 164 680` Б, SHA-256 `D8A4E0A40C773A1602C1CCACC0FD4BD4B34FB2E9ED4E2205C6792EC478220A45` (строка `shared_peak=%u` подтверждена, отличается от `before.kernel`, `ramfs.c` в собранном XNU побайтно совпадает с `fs/ramfs/ramfs.c`).
  - PackOnly с диагностическим ядром и `final_build\root.apfs`: `test-onyx-d27-pack.ps1` PASS; `boot-onyx-d27.ps1 -PackOnly` `45 941 432` Б, SHA-256 `E60F0E1D334CCB81854658D8B0F4D1962BA73BB0AD60086E0CD6FE11F5CEC98B`, код `0`, временный файл удалён.
  - В `final_build\` **не установлено** (активное ядро остаётся `9C3A3CD6…`).

## 6. Следующие прогоны (на устройстве)

G проверен в 16-57-17 и отклонён. Следующий комплект должен пройти проверку по Enter с сохранением возврата и отката. Результаты аппаратной проверки пока неизвестны.
