# Onyx · Darwin 27.2 · P0 перед переносом драйверов

**22 декабря 2026 · 24B119 · XNU 12377.121.6 · исполнитель Gemini 4 Neon Medium**

[Общий план порта](plan.md) · Стадии 1 и 1.5 идут вместе. Цель для начала подключения драйверов — устойчивые 40–50 FPS на профиле 60 Гц при нормальном управлении. Подготовку 2.0 на ПК можно вести уже сейчас. Полную серию проверок проводим на стадии 3, 120 FPS остаются целью стадии 4.

## Постоянное правило для всех P0

Все задачи по стабилизации в этом документе оформлять как **P0**. Для каждой новой задачи использовать заголовок `## P0-<номер> · <название>`, отдельную строку в очереди и неизменный номер при повторных прогонах. Сохранить существующие обозначения P0-R и P0-Repo. В каждом пункте указать статус, лог и строки с симптомом, подтверждённую причину или проверяемую гипотезу, файлы и функции, точные изменения, проверки и критерий закрытия. После каждого присланного лога обновлять статус и следующий шаг соответствующего P0.

**Исполнитель сразу готовит полный комплект в `D:\onyxios\darwin-27.2\final_build\`.** После локальных проверок каждой сборки для телефона заменить там все обновлённые образы и ядро. До сообщения о готовности проверить весь набор из четырёх файлов — `hakios-kernel`, `root.apfs`, `system.apfs`, `onyx-boot.img`. Сверить SHA-256 и обновить `BUILD-INFO.txt` по P0-8. Если изменился один образ, заменить его и проверить совместимость с тремя оставшимися. Сохранить резерв в `build\`. Не ждать аппаратного прогона для установки сборки в `final_build\`.

**Пользователь запускает [start.bat](final_build/start.bat) и вводит только длительность.** Enter — 180 с, положительное число — указанное количество секунд, 0 — без таймера. После завершения присылает новый файл `final_build\logs\session-*.txt`. Копирование файлов, выбор образов, подготовку диагностики и анализ журнала выполняет исполнитель.

**P0-8 · упрощение запуска по просьбе пользователя от 22 декабря.** Уже в комплекте для сравнения с 16-16-51 убрать P/C/G из приглашения, обработки ввода и текста ошибки в `final_build/start.bat` между `:ASK_TIME` и `:PARSE_TIME`. Удалить сбросы и ветки PROFILE_UI, PROFILE_CHRONO и PROFILE_GRAPHICS. Новые буквы, дополнительные вопросы и отдельные BAT для пользователя не добавлять. Сохранить стандартную базовую строку и формирование таймера из SESSION_SEC. Если для конкретной сборки нужны параметры диагностики, исполнитель заранее добавляет только выбранный набор к CMDLINE_BASE перед формированием CMDLINE, указывает его на экране и в BUILD-INFO, сохраняет выбранную длительность. В обычной сборке удалять временные параметры диагностики. Старые варианты для воспроизводимости оставить в архиве сборки.

Перед выпуском проверить в изолированном стенде меню и mkpayload по шагу 2 P0-14. Для Enter, 180, 300, 600 проверить единственный соответствующий loader_return_after, для 0 — отсутствие таймера. Для P, C, G, их строчных вариантов и ошибочного ввода проверить повтор запроса и последующий корректный ввод. Сравнить аргументы при фиксированном EPOCH с выбранным эталоном. Готовность подтверждать только после обновления манифеста и резерва P0-8. Инструкции старых прогонов с буквами ниже относятся к их архивным версиям.

Для серии сравнений устанавливать по одному варианту за раз. Сначала подготовить RB и сообщить, что можно запускать BAT. После получения и привязки лога RB к его манифесту установить RB+SA и снова сообщить о готовности. Не заменять комплект во время сессии. Для нового прогона пользователь всегда открывает один и тот же BAT.

## Результат 18-12-51 · закрытие стадии 1 (P0-11, P0-5/1.5, P0-8)

[Сессия 18-12-51 и хронология](P0-RESULTS.md) · [Манифест](final_build/BUILD-INFO.txt) · [Критерии допуска](plan.md)

**Единый кандидат (`ramfs_submap=1 rb_order=1 park_small=0`) прошёл почти весь строгий P0.** В `session-2026-12-22_18-12-51.txt` (SHA-256 `73337E9D…`, `746 091` Б): **0 отказов RAMFS** (`submap-ok=64`, `meta-reserve=1`, 0 `submap-miss`/`primary`/`shared-fail`/`shared-cap`/`meta`), **0 SIGBUS / SIGSEGV / service_crashes / watchdog / SQLite FULL / StorageFull**, пик температуры снизился с `78,5 °C` до **`58,4 °C` (0 троттлинга)**, `rb_order=1` подтверждён у `iconservicesagent` и `WidgetRenderer_Default`, в движении достигнуто **53,7 / 57,2 / 56,5 FPS**. Единственный отказ `onyx_d27_report.py --json --p0` — **`ui_signal_exits=2`** (`backboardd[34]/15` и `SpringBoard[30]/9`), вызванный строго порядком остановки в `loader_return.c` при таймауте Wi-Fi `WLAN_MODE mode=4` (`err = -60`, 10 с) после `loader_return_after expired`.

### Очередь работ

| Приоритет | Состояние | Условие закрытия |
|---|---|---|
| P0-1 · RAMFS | **Подтверждено в 18-12-51** (`submap-ok=64`, `meta-reserve=1`, 0 отказов) | Закрепить в финальном прогоне стадии 1 с `strict_ok=true` |
| P0-3 · VM | **Чисто в 18-12-51** (0 SIGBUS, 0 отказов IOSurface, 0 service_crashes) | Закрепить в финальном прогоне стадии 1 |
| P0-11 · Wi-Fi / выход UI | **Единственный блокер `--p0` (`ui_signal_exits=2`)** — GPU гасится до `hakios_wifi_stop()` | Перенести `hakios_adreno_stop()` в конец остановки + добавить диагностику фаз `dsp_shutdown` |
| P0-5 / 1.5 · анализатор FPS | В `onyx_d27_report.py` нет секции `fps:` по п. 1.5 | Добавить разбор `fps:` с дедупликацией, `expired`, суммами и долями >20/>34 мс + тесты |
| P0-14 · иконки | `rb_order=1` активен на обоих клиентах, 0 падений процессов | Визуальное подтверждение пользователем на финальном прогоне стадии 1 |
| P0-R · управление | `58,4 °C` (0 троттлинга), пики до 57,2 FPS в движении | Проверить непрерывную прокрутку в 180 с прогоне (п. 1.5) |
| P0-6/7/9/10/12/13 | **Чисто в 18-12-51** (0 падений служб, 0 watchdog, 0 StorageFull) | Закрепить в финальном прогоне стадии 1 |
| P0-8 / Repo | В `BUILD-INFO.txt` устарела верхняя таблица `Images` (1–2) | Починить таблицу `Images`, добавить лог `18-12-51`, обновить хеши и резерв |

### Исполнено · P0-1 исправление ранней KASLR-паники `ramfs_init` (`18-48-16`, `KMEM_RANGE_REGISTER_DYNAMIC`)

- **Причина паники (`session-2026-12-22_18-48-16.txt`, `44 261` Б, SHA-256 `F8760BBA…`):** `vm_map_delete(0,0x0,0xffffffffffffc000): failed unexpected with 1 @vm_map.c:8055` из `_ramfs_init -> _kmem_suballoc`. `kmem_add_extra_claims()` делит свободное VA `kernel_map` (~825 МиБ) на 3 диапазона по 275 МиБ; запрос 384 МиБ в `KMS_DATA_SHARED` превышал `kmem_data_shared_range`, и при верхнем KASLR-размещении диапазона `vm_map_enter` возвращал `KERN_NO_SPACE`, а очистка ошибки в `kmem_suballoc` паниковала в `vm_map_delete`.
- **Исправление (`fs/ramfs/ramfs.c`, `110 618` Б, SHA-256 `5DDEE2E771BDBCF692B477E3E1EA9B2DA9161751148AE3CAB39E1C846691DDDF`):** `RAMFS_SUBMAP_SIZE` снижен с 384 МиБ до 256 МиБ, добавлена регистрация стартового диапазона `KMEM_RANGE_REGISTER_DYNAMIC(ramfs_slab, &ramfs_slab_range, ...)` (0 байт при `ramfs_use_submap != 1`), `ramfs_init()` переведён на `kmem_suballoc(..., VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, KMS_NOFAIL, VM_KERN_MEMORY_FILE)` поверх `ramfs_slab_range.min_address`.
- **Сборка, проверка и установка:** `build/onyx-ramfs-range.ATFZra/mach.development.bcm2837` → `final_build/hakios-kernel` (`20 165 344` Б, SHA-256 `151CC235D2459B526E0A1EE51961D4B6637F820CA9713C2E9C8BF66C0BEFBE86`; `CC ramfs.o`, Wi-Fi влинкован, 0 `FAILED`/`fuzz`, символы `___startup_kmem_range_spec_ramfs_slab`/`_ramfs_slab_range`, все строки-маркеры на месте; `test-onyx-d27-pack.ps1` PASS и `boot-onyx-d27.ps1 -PackOnly` `45 942 120` Б до и после установки). `root.apfs` (`09B158E2…`), `system.apfs` (`8B1AC0A7…`), `onyx-boot.img` (`93D3F60B…`), `start.bat` (`B4F8DAE4…`), `final_build\tools\*` и `%TEMP%\onyx-d27-last-system-apfs.stamp` не изменялись. Архив отката: `build/onyx-ramfs-range-cadf2098-21a6-4c21-910c-af54ae63bfb1`.

### Исполнено · Stage 1.5 диагностика FPS (6 слоёв, `HakiosMetal` + `root.apfs`)

Выполнить этот раздел строго до заголовка «Исполнено · закрытие P0-11, P0-5 и P0-8». Работать только в `D:\onyxios\darwin-27.2` и WSL Ubuntu от `root`. Не запускать реальный `start.bat`, `fastboot`, USB, телефон, `shutdown`, `git reset`, `git clean`, `git pull`, `git push`, `--discard`. Не менять `hakios-kernel` (`D652F512…`), `system.apfs` (`8B1AC0A7…`), `onyx-boot.img` (`93D3F60B…`), `final_build\start.bat` (`B4F8DAE4…`), `%TEMP%\onyx-d27-last-system-apfs.stamp`, `fs/ramfs/ramfs.c`, `loader_return.c`, `wifi.c`, `plan.md` и старые резервы.

**Состояние 6 слоёв диагностики FPS в Darwin 27.2:**
- Слой 1 (`MiniIOMobileFramebuffer`), Слой 5 (`HakiosGPU` + `thermal`), Слой 6 (`onyx-touch`) и `caenv=NAME=VALUE` (`userland/userland/src/inject.c:3135`) — **уже активны**.
- Слой 3 (`native_bridge_metal_timing_delta`, `native_bridge_metal_xray_delta`) уже скомпилированы в `/root/metroid-kern/xnu-deps/build/m2v/out/frontend.o` + `libadreno_metal_bridge.a`, но не вызываются из `HakiosMetalCA.m`.
- Слой 4 (`turnip: rp_mode`) уже скомпилирован в `libvulkan_freedreno.dylib`, но его периодические строки на `stderr` подавляются дедупликатором в `HakiosMetalCA.m:3165–3178`.

**Шаги:**
1. **Резерв (`P0-Repo` / `P0-8`).** В `build/onyx-fps-diag-<GUID>/before/` сохранить исходные:
   - `components/metal/plugin/plugin/HakiosMetalCA.m` (`EE4B8CAE…`)
   - `final_build/root.apfs` (`9503D30D…`)
   - `final_build/BUILD-INFO.txt` (`03C0AFB6…`)
2. **Правка `components/metal/plugin/plugin/HakiosMetalCA.m`:**
   - В блоке `weak_import` объявлений (после `native_bridge_metal_formats`, строка 2970) добавить ровно две строки:
```objc
extern size_t native_bridge_metal_timing_delta(char *out, size_t size) __attribute__((weak_import));
extern size_t native_bridge_metal_xray_delta(char *out, size_t size) __attribute__((weak_import));
```
   - В фильтре `stderr` (строки 3163–3178): перед проверкой `fresh` разрешить периодическим строкам `turnip: rp_mode` проходить без дедупликации (ограничив, например, простым `bool periodic = strstr(line, "turnip: rp_mode") != NULL;` и условием `if (periodic || (fresh && (...)))`), сохранив прежнюю дедупликацию для всех остальных строк и сохранив обновление `hm_m2v_last_stderr`.
   - В 5-секундном цикле `dispatch_async` (строки 3238–3246), сразу после `hm_print("metal2vulkan: %s | %s\n", status, formats);` добавить:
```objc
					if (&native_bridge_metal_timing_delta != NULL) {
						char timing[1024] = "";
						if (native_bridge_metal_timing_delta(timing, sizeof(timing)) > 0 && timing[0] != 0) {
							hm_print("metal2vulkan: timing %s\n", timing);
						}
					}
					if (&native_bridge_metal_xray_delta != NULL) {
						char xray[512] = "";
						if (native_bridge_metal_xray_delta(xray, sizeof(xray)) > 0 && xray[0] != 0) {
							hm_print("metal2vulkan: xray %s\n", xray);
						}
					}
```
   - Не менять `rb_order=1`, `tu_debug=`, приватный каталог кэша, `HM_SHOWN`, `m2v_utrace=1` и остальные пути.
3. **Сборка `HakiosMetal` и `root.apfs` в WSL Ubuntu (root):**
   - Выполнить `bash tools/onyx-metal27-candidate.sh 2>&1 | tee "$(mktemp "$PWD/build/onyx-fps-diag-metal.XXXXXX")"`.
   - Проверить `DONE`, `CACHE_FIX_STATUS=fixed-private-cache`, `arm64e (caps: PAC00)`, все 5 символов M2V + наличие `_native_bridge_metal_timing_delta` и `_native_bridge_metal_xray_delta` в `symbols.txt`, `LC_DYLD_CHAINED_FIXUPS`, `LC_CODE_SIGNATURE`, неизменный список dylib, наличие строк `metal2vulkan: timing `, `metal2vulkan: xray `, `turnip: rp_mode`, `rb_order`, `7z t`, `7z l -slt` и побайтовую дельту против `9503D30D…` (строго `lib/HakiosMetal.bundle/HakiosMetal`).
4. **Проверка упаковки и установка (`P0-8`):**
   - Прогнать `tools/test-onyx-d27-pack.ps1` и `boot-onyx-d27.ps1 -PackOnly -ExtraArgs 'ramfs_submap=1 rb_order=1 park_small=0'` с активным `final_build\hakios-kernel` (`D652F512…`) и новым `root26-darwin.apfs` до и после установки.
   - Атомарно заменить через `[IO.File]::Replace`: `final_build\root.apfs` и последним `final_build\BUILD-INFO.txt` (обновив верхнюю таблицу `Images` п. 2 `root.apfs`, `Notes:`, `P0 tools & source checksums` и пути отката).
   - Сохранить `after/`, патч `HakiosMetalCA.m` и `SHA256SUMS.txt` в `build/onyx-fps-diag-<GUID>/`.
   - Сверить неизменность `hakios-kernel` (`D652F512…`), `system.apfs` (`8B1AC0A7…`), `onyx-boot.img` (`93D3F60B…`), `start.bat` (`B4F8DAE4…`) и `%TEMP%\onyx-d27-last-system-apfs.stamp`.
   - Дописать фактический статус, SHA-256 и пути отката в `PERFORMANCE.md` и `P0-RESULTS.md`.

**Статус исполнения этапа (22 декабря 2026) — ПК-часть выполнена, обновлённый `root.apfs` установлен в `final_build\`, аппаратный прогон `start.bat → Enter` (180 с) предстоит (P0 не закрыт до прогона на телефоне):**
- **Правка `components/metal/plugin/plugin/HakiosMetalCA.m` (`562 292` Б, SHA-256 `C79D0B951670BDBC94D9D0B4732CD8F604198F3E12C57D46E40A5182F4F9CFAC`; до правки `EE4B8CAE…`, патч `E98C172F…`):**
  - Добавлены `weak_import` объявления `native_bridge_metal_timing_delta` и `native_bridge_metal_xray_delta`.
  - В фильтре `stderr` разрешён проход периодических строк `turnip: rp_mode` без дедупликации (`bool periodic = strstr(line, "turnip: rp_mode") != NULL;`) с сохранением дедупликации для остальных строк и обновления `hm_m2v_last_stderr`.
  - В 5-секундном цикле `dispatch_async` добавлен вывод `metal2vulkan: timing %s\n` и `metal2vulkan: xray %s\n` при непустом результате.
- **Сборка и проверка в WSL Ubuntu (root):** `bash tools/onyx-metal27-candidate.sh` (лог `build/onyx-fps-diag-metal.sfEuvh`, `1 827` Б, SHA-256 `EE4DE4F8…`) → `build/onyx-metal27.Pq0u9R/`:
  - `HakiosMetal` (`26 869 312` Б, SHA-256 `43BF86569BA0DF9A3C947014F4F8A65EB32CFBF6B205BF9615D5450435216F95`), `root26-darwin.apfs` (`25 776 128` Б, SHA-256 `09B158E2B8D5B8E6C127EA65BDF77786EE37510C436B86E482FCAA09DBFA42A0`).
  - Подтверждены `DONE`, `CACHE_FIX_STATUS=fixed-private-cache`, `CONTROL_APFS=content-and-meta-identical`, `Mach-O 64-bit arm64e (caps: PAC00) bundle`, все 5 символов M2V + `_native_bridge_metal_timing_delta` и `_native_bridge_metal_xray_delta` в `symbols.txt`, `LC_DYLD_CHAINED_FIXUPS`, `LC_CODE_SIGNATURE`, идентичный список dylib против `bc0BaK`, строки `metal2vulkan: timing `, `metal2vulkan: xray `, `turnip: rp_mode`, `rb_order`, `7z t` (`Folders: 20, Files: 87`), `7z l -slt` (`0` отличий метаданных против `9503D30D…`) и побайтовая дельта против `9503D30D…` строго в `lib/HakiosMetal.bundle/HakiosMetal`.
- **Упаковка, установка и резерв (`P0-8`):**
  - До и после установки пройдены `test-onyx-d27-pack.ps1` (`ALL PACK-ONLY TESTS PASSED`) и `boot-onyx-d27.ps1 -PackOnly -ExtraArgs 'ramfs_submap=1 rb_order=1 park_small=0'` (`45 941 800` Б, `cmdline` `542` Б; PRE `E35DD600…`, POST `DA09A3AB…`).
  - Атомарно заменены через `[IO.File]::Replace`: `final_build\root.apfs` (`09B158E2…`) и последним `final_build\BUILD-INFO.txt` (`31 539` Б, SHA-256 `51517129A2BB90FE9AA0EF46EAC36616CBBDD2E5A1C2E3B6AA56BCDE97BBE03E`).
  - Неизменны: `hakios-kernel` (`D652F512…`), `system.apfs` (`8B1AC0A7…`), `onyx-boot.img` (`93D3F60B…`), `start.bat` (`B4F8DAE4…`), `final_build\tools\` (`B6A3CB20…` / `9FA33DC8…`), `%TEMP%\onyx-d27-last-system-apfs.stamp` (`4277018624:639334732858124212`).
  - Полный архив отката (`before/`, `after/`, `patches/HakiosMetalCA.m.patch`, `SHA256SUMS.txt`): `build/onyx-fps-diag-70f8a39f-9419-4b06-855e-2dc070eb4b05`.

### Исполнено · закрытие P0-11, P0-5 (секция FPS 1.5) и P0-8 после 18-12-51

Выполнить этот раздел строго до заголовка «Архив · 16-57-17». Работать только в `D:\onyxios\darwin-27.2` и WSL Ubuntu от `root`. Не выполнять реальный `start.bat`, `fastboot`, USB, обращения к телефону, `shutdown`, `git reset`, `git clean`, `git pull`, `git push`, `--discard`. Не менять `root.apfs` (`9503D30D…`), `system.apfs` (`8B1AC0A7…`), `onyx-boot.img` (`93D3F60B…`), `final_build\start.bat` (`B4F8DAE4…`), `%TEMP%\onyx-d27-last-system-apfs.stamp`, `fs/ramfs/ramfs.c`, `HakiosMetalCA.m`, частоты, thermal, `plan.md` и старые резервы.

1. **Резерв (`P0-Repo` / `P0-8`).** В `build/onyx-p0-stage1-<GUID>/before/` сохранить исходные:
   - `arch/arm64/kernel/loader_return.c`
   - `drivers/board/wifi.c`
   - `tools/onyx_d27_report.py` и `tools/test_onyx_d27_report.py`
   - `final_build/hakios-kernel` (`451DD9BB…`), `final_build/BUILD-INFO.txt` (`0EDF156F…`), `final_build/tools/onyx_d27_report.py`, `final_build/tools/test_onyx_d27_report.py`
   Сверить SHA-256 всех четырёх активных файлов `final_build\` (`451DD9BB…`, `9503D30D…`, `8B1AC0A7…`, `93D3F60B…`) и `final_build\logs\session-2026-12-22_18-12-51.txt` (`73337E9D2010AADA563161F5115CCB484FE1FAAB7754034C8E4EE80D2536EFCE`, `746 091` Б).

#### P0-11 · порядок остановки GPU/Wi-Fi в `loader_return.c` и диагностика `dsp_shutdown`

**Причина бага (`18-12-51`):** В `arch/arm64/kernel/loader_return.c:750-753` `hakios_adreno_stop()` вызывался **до** `hakios_wifi_stop()`. На `304.236 с` GPU выключался (`GMU accepted slumber`, IRQ 332 отключён, `gpu_kept = false`), затем `hakios_wifi_stop()` отправлял `QMI TX WLAN_MODE (0x22) mode=4` (`304.247 с`) и ждал 10 с до таймаута `-60` (`314.248 с`). В течение этих 10 с userspace продолжал работать без GPU, из-за чего `backboardd[34]` завершался по `SIGTERM`, `runningboardd[29]` убивал `SpringBoard[30]` (`SIGKILL`, `namespace 15 code 0`) и 20 расширений, а `backboardd[202]` перезапускался с `HakiosGPU would not open: error -536870201`.

**Изменение 1 (`arch/arm64/kernel/loader_return.c`):**
- В `loader_return_timer()` (строки 748–754) заменить порядок вызовов внутри `if (!as_panic)` на:
```c
	if (!as_panic) {
		hakios_var_save_on_return();   /* the data volume kept, while the system is still whole */
		hakios_wifi_stop();            /* the Wi-Fi DSP, if it runs, shut down while the GPU still serves UI */
		hakios_adsp_stop();            /* and the audio DSP */
		hakios_mpss_stop();            /* and the modem */
		hakios_adreno_stop();          /* the GPU last: once it is off, loader_return_test() halts the CPUs at once */
	}
```
- В `loader_stop_poll()` (строки 819–824) применить точно такой же порядок:
```c
		hakios_var_save_on_return();
		hakios_wifi_stop();
		hakios_adsp_stop();
		hakios_mpss_stop();
		hakios_adreno_stop();
		loader_return();
```
- Больше в `loader_return.c` ничего не менять (не трогать `psci_smp_stop_others`, `cpu_xcall`, `hv_wdt_pet`, `hk_stack_snapshot`).

**Изменение 2 (`drivers/board/wifi.c`, диагностика фаз `dsp_shutdown` по P0-11):**
- В `dsp_shutdown()` (строки 1689–1710) сохранить порядок вызовов, `dsp_lock`, ожидания, IRQ и SCM без изменений. Добавить замер времени через `now_us()` до и после `hakios_lx_stop()`, `hakios_wlfw_stop(step)`, `link_stop()`, `dsp_ask_to_stop(...)` и вывести одну диагностическую строку через `tell(...)` (только когда `!leaving`):
```c
	uint64_t t0 = now_us(), t_lx = t0, t_wlfw = t0, t_link = t0, t_ask;
	printf("wifi: %u: %s: the DSP is asked to stop, then TrustZone to shut it down\n", step, why);
	if (!leaving) {
		if (ours) {
			/*
			 * (the driver, if it stayed up: it leaves its network and goes down in order. Not before a DSP of an earlier
			 * kernel is shut down -- this one's driver is not started yet, and stopping it would close its registers for
			 * the start to come)
			 */
			hakios_lx_stop();
		}
		t_lx = now_us();
		hakios_wlfw_stop(step);                /* (what the stand-in of step 15 has to say first, while there is a link) */
		t_wlfw = now_us();
		link_stop();
		t_link = now_us();
	}
	stopped_by_its_word = dsp_ask_to_stop(leaving ? 2000 : 5000);
	t_ask = now_us();
	if (!leaving && whole) {
		tell("wifi: stop timing: lx=%llu ms wlfw=%llu ms link=%llu ms ask=%llu ms ack=%d\n",
		    (unsigned long long)((t_lx - t0) / 1000),
		    (unsigned long long)((t_wlfw - t_lx) / 1000),
		    (unsigned long long)((t_link - t_wlfw) / 1000),
		    (unsigned long long)((t_ask - t_link) / 1000),
		    (int)stopped_by_its_word);
	}
```
- Не менять `dsp_ask_to_stop()`, `dsp_lock`, SCM, тайминги и обработку ошибок.

**Сборка ядра в WSL Ubuntu (root):**
```bash
set -euo pipefail
cd /mnt/d/onyxios/darwin-27.2
export XNU_SRC=/root/xnu-12377-darwin27 XNUDEPS=/root/xnu-12377-hakios-deps THEOS=/root/theos
test -z "$(git -C "$XNU_SRC" status --porcelain)"
KF="$XNU_SRC/BUILD/obj/mach.development.bcm2837"
cmp "$KF" final_build/hakios-kernel
KOUT=$(mktemp -d "$PWD/build/onyx-p011-stop.XXXXXX")
cp -L "$KF" "$KOUT/before.kernel"
kernel/build.sh 2>&1 | tee "$KOUT/kernel.log"
test -s "$KF"
for word in meta-reserve submap-ok submap-miss ramfs_submap "wifi: stop timing:"; do grep -aFq "$word" "$KF"; done
if cmp -s "$KF" "$KOUT/before.kernel"; then exit 1; fi
cp -L "$KF" "$KOUT/mach.development.bcm2837"
(cd "$KOUT" && sha256sum before.kernel mach.development.bcm2837 kernel.log > SHA256SUMS)
```
Проверить в `kernel.log`: пересборку `loader_return.o` и `wifi.o`, сохранение линковки `ath12k.o` (`with the Wi-Fi driver`), отсутствие `FAILED`/`fuzz`.

#### P0-5 / Стадия 1.5 (шаг 1) · секция `fps:` в `tools/onyx_d27_report.py` и тесты

По [plan.md](plan.md) (Стадия 1.5, шаг 1):
1. В `tools/onyx_d27_report.py` добавить регулярное выражение:
```python
RE_FPS_LINE = re.compile(
    r"fps:\s+(\d+\.\d+):\s+(\d+)\s+frames,\s+\d+(?:\.\d+)?\s+a second while moving\s+"
    r"\((\d+)\s+in\s+(\d+)\s+ms\),\s+longest\s+(\d+)\s+ms,\s+(\d+)\s+over 20 ms,\s+(\d+)\s+over 34\b"
)
```
2. В `parse_log_lines`:
   - Собирать строки `fps:` строго в том же окне, что и `fb_windows`: `first_kernel_log_line is not None and idx > first_kernel_log_line and not expired and not in_kept_lines and kernel_buffer_line is None`.
   - Дедуплицировать по строковой метке времени `t_s` (`seen_fps_ts: set[str]`), сохраняя первое появление.
   - Для каждого уникального окна сохранять запись в `fps_windows`:
     `{"t_s": float(t_s), "frames": frames, "moving_frames": m_frames, "moving_ms": m_ms, "moving_fps": (1000.0 * m_frames / m_ms) if m_ms > 0 else None, "longest_ms": longest_ms, "over_20": over_20, "over_34": over_34}`.
   - После цикла сформировать `fps_summary`:
     - `window_count`: `len(fps_windows)`
     - `total_frames`: сумма `frames`
     - `moving_frames`: сумма `moving_frames`
     - `moving_ms`: сумма `moving_ms`
     - `weighted_moving_fps`: `(1000.0 * sum_moving_frames / sum_moving_ms)` если `sum_moving_ms > 0`, иначе `None`
     - `longest_ms_max`: максимум `longest_ms` если `fps_windows` не пуст, иначе `None`
     - `over_20_total`: сумма `over_20`
     - `over_34_total`: сумма `over_34`
     - `over_20_ratio`: `(over_20_total / sum_moving_frames)` если `sum_moving_frames > 0`, иначе `None`
     - `over_34_ratio`: `(over_34_total / sum_moving_frames)` если `sum_moving_frames > 0`, иначе `None`
   - Добавить `"fps_windows"` и `"fps_summary"` в возвращаемый словарь `parse_log_lines` и добавить человекочитаемую строку в `format_text()` (при `weighted_moving_fps is None` печатать `n/a`).
   - **Не изменять** существующие правила `evaluate_strict()` и `evaluate_p0_extra()`!
3. В `tools/test_onyx_d27_report.py` добавить модульные тесты для `fps_windows` / `fps_summary`:
   - повтор одинаковой метки времени (дедупликация и `kept lines`),
   - пустой лог (0 окон, `weighted_moving_fps=None`, `n/a` в тексте),
   - разная длина окон (`moving_ms` разных размеров — проверка взвешенной формулы `1000 * sum(N) / sum(M)`),
   - обрезанный хвост строки `fps:` (игнорируется без исключения),
   - пауза (`moving_ms == 0` -> `moving_fps=None` / `weighted_moving_fps=None`),
   - граница `expired` (строки `fps:` после `--- loader_return_after expired ---` отсекаются).
4. Синхронизировать обновлённые `tools/onyx_d27_report.py` и `tools/test_onyx_d27_report.py` в `final_build/tools/` и проверить тесты в обеих папках + прогон `--json --p0` по всем 11 логам (включая `session-2026-12-22_18-12-51.txt`, проверив `fps_summary`).

#### P0-8 · публикация комплекта и исправление `BUILD-INFO.txt`

1. Проверить упаковку кандидатом ядра и текущим `final_build/root.apfs` (`9503D30D…`) через:
   - `python -B -m unittest discover -s tools -p test_onyx_d27_report.py -v`
   - `python -B -m unittest discover -s final_build/tools -p test_onyx_d27_report.py -v`
   - `powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\tools\test-onyx-d27-pack.ps1 -KernelPath $k -RootPath .\final_build\root.apfs`
   - `powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\boot-onyx-d27.ps1 -KernelPath $k -RootPath .\final_build\root.apfs -SessionSec 180 -Cpus 7 -FbHz 60 -ExtraArgs 'ramfs_submap=1 rb_order=1 park_small=0' -PackOnly $pack`
2. Атомарно заменить в `final_build\` через `[IO.File]::Replace`:
   - `final_build\hakios-kernel` ← новый кандидат `onyx-p011-stop.*/mach.development.bcm2837`
   - `final_build\tools\onyx_d27_report.py` и `final_build\tools\test_onyx_d27_report.py`
   - `final_build\BUILD-INFO.txt` (последним!): **обязательно обновить верхнюю таблицу `Images (source paths, sizes, SHA256):`** для пунктов 1 (`hakios-kernel`) и 2 (`root.apfs` `9503D30D…`), обновить `Notes:`, добавить `session-2026-12-22_18-12-51.txt` (`746091 bytes`, `73337E9D…`) в список журналов (11 логов), обновить `P0 tools & source checksums` и пути отката.
3. Повторить `test-onyx-d27-pack.ps1` и `boot-onyx-d27.ps1 -PackOnly` уже на установленных путях `final_build\hakios-kernel` и `final_build\root.apfs`. Сверить неизменность `root.apfs`, `system.apfs`, `onyx-boot.img`, `start.bat` и `%TEMP%\onyx-d27-last-system-apfs.stamp`.
4. Сохранить `after/`, патчи и `SHA256SUMS.txt` в `build/onyx-p0-stage1-<GUID>/`. Дописать фактические результаты, хеши и итог прогона `onyx_d27_report.py --json --p0` по `18-12-51` в `PERFORMANCE.md` и `P0-RESULTS.md`. Не объявлять P0 закрытым до аппаратного прогона `start.bat → Enter` (180 с).

**Статус исполнения этапа (22 декабря 2026) — ПК-часть выполнена, комплект закрытия стадии 1 установлен в `final_build\`, аппаратный прогон `start.bat → Enter` (180 с) предстоит (P0 не закрыт до прогона на телефоне):**
- **P0-11 · порядок остановки GPU/Wi-Fi и диагностика `dsp_shutdown`:**
  - `arch/arm64/kernel/loader_return.c` (`45 904` Б, SHA-256 `604B346FD7B9BF2232C6FDFADEEC34E91163D8F75CAB302F798E31309FBC9C26`): в `loader_return_timer()` и `loader_stop_poll()` `hakios_adreno_stop()` перенесён в конец (после `hakios_wifi_stop()`, `hakios_adsp_stop()`, `hakios_mpss_stop()`).
  - `drivers/board/wifi.c` (`194 065` Б, SHA-256 `B49C8E544B456A9A149A8D6D199C7A3B4C9930FA6FF6ABE9CFC4849ABDCC9E8B`): в `dsp_shutdown()` добавлен замер фаз `lx`/`wlfw`/`link`/`ask` и `ack` через `now_us()` с выводом `tell("wifi: stop timing: ...")` при `!leaving && whole` без изменения порядка, блокировок, IRQ и SCM.
  - Сборка в WSL Ubuntu (root) через `kernel/build.sh` → `build/onyx-p011-stop.GiIeam/mach.development.bcm2837` (`20 165 016` Б, SHA-256 `D652F5123C2A3B7A78A6600868BA0E2B53DC4C24451FC56C56692F7D5078E4E9`; `before.kernel` `451DD9BB…`, `kernel.log` `7B446ED3…`): подтверждены `CC loader_return.o`, `CC wifi.o`, линковка Wi-Fi (`with the Wi-Fi driver`), 0 `FAILED`/`fuzz` и наличие всех 5 строк (`meta-reserve`, `submap-ok`, `submap-miss`, `ramfs_submap`, `wifi: stop timing:`).
- **P0-5 / Стадия 1.5 (шаг 1) · секция `fps:` и тесты:**
  - `tools/onyx_d27_report.py` и `final_build/tools/onyx_d27_report.py` (`38 171` Б, SHA-256 `B6A3CB20F4F4807D55E16760B825B7A00FB28EF36E0AF9424471FFC52A38692D`): добавлены `RE_FPS_LINE`, `fps_windows` (дедупликация по `t_s`, отсечка до `KERNEL LOG`, после `expired`, в `kept lines` и `kernel_buffer`), `fps_summary` и строка `fps:` в `format_text()` (`n/a` при `moving_ms == 0`). Правила `evaluate_strict` / `evaluate_p0_extra` не изменялись.
  - `tools/test_onyx_d27_report.py` и `final_build/tools/test_onyx_d27_report.py` (`56 097` Б, SHA-256 `9FA33DC8B80401320A47CC9C693FBC0C17B816BE0F031501F543691050313E9B`): `40/40` тестов PASS в обеих папках (`tools/` и `final_build/tools/`).
  - Прогон `--json --p0` по всем 11 логам (код `1` на каждом): для `session-2026-12-22_18-12-51.txt` единственный отказ `ui_signal_exits=2`; `fps_summary`: `window_count=36`, `total_frames=593`, `moving_frames=376`, `moving_ms=12044`, `weighted_moving_fps=31.22` (`31.218864`), `longest_ms_max=89`, `over_20_total=230` (`0.6117`), `over_34_total=102` (`0.2713`).
- **P0-8 · установка, упаковка и резерв:**
  - До и после установки пройдены `test-onyx-d27-pack.ps1` (`ALL PACK-ONLY TESTS PASSED`) и `boot-onyx-d27.ps1 -PackOnly -ExtraArgs 'ramfs_submap=1 rb_order=1 park_small=0'` (`45 941 800` Б, `cmdline` `542` Б; PRE `3FFB76D6…`, POST `76F54DD9…`).
  - Атомарно заменены через `[IO.File]::Replace`: `final_build\hakios-kernel` (`D652F512…`), `final_build\tools\onyx_d27_report.py` (`B6A3CB20…`), `final_build\tools\test_onyx_d27_report.py` (`9FA33DC8…`), `final_build\BUILD-INFO.txt` (`28 816` Б, SHA-256 `03C0AFB65E45DF97E58F49F9CA8B7831BC647C50998F0C1DC1D3AED4F6404D82`, обновлён последним — исправлена верхняя таблица `Images` для п. 1–2, добавлен 11-й лог `18-12-51`, хеши и пути отката).
  - Неизменны: `root.apfs` (`9503D30D…`), `system.apfs` (`8B1AC0A7…`), `onyx-boot.img` (`93D3F60B…`), `start.bat` (`B4F8DAE4…`), `%TEMP%\onyx-d27-last-system-apfs.stamp` (`4277018624:639334732858124212`), `fs/ramfs/ramfs.c` (`D05CA17A…`), `HakiosMetalCA.m` (`EE4B8CAE…`).
  - Полный архив отката (`before/`, `after/`, `patches/`, `SHA256SUMS.txt`): `build/onyx-p0-stage1-39269b2c-94ae-4ea7-8f68-701b6843b8d6`.

### Архив · 16-57-17 · подготовка кандидата для переноса

[Сессия G и хронология](P0-RESULTS.md) · [Манифест](final_build/BUILD-INFO.txt) · [Критерии допуска](plan.md)

Выключение UBWC не устранило повреждения значков. Видны пустые виджеты. При лимите 256 одновременных резервных блоков пик 42, при квоте 253920 страниц отказ уже на 15403. Вновь есть SIGBUS, SQLite FULL и StorageFull. Прогон отклонён. Сейчас нужен один собранный комплект с исправлениями и проверенным возвратом к прошлым файлам. За один прогон такого комплекта нельзя определить вклад каждого изменения.

### Очередь работ

| Приоритет | Состояние | Условие закрытия |
|---|---|---|
| P0-1 · RAMFS | 8290–8291, 8511, 8540, не меньше 4096 отказов | Резерв метаданных и отдельная карта. Нет окончательных отказов и ошибок записи |
| P0-3 · VM | 8182 и 8230 до первого shared-fail | Нет SIGBUS и отказов IOSurface, иначе отдельно исследовать первые сбои чтения |
| P0-14 · иконки | 2713, 2788–2797, screenshot5.png | Читаемые значки до и после прокрутки, содержимое виджетов проверено отдельно |
| P0-R · управление | 324/30146 мс в конце, смена рекомендованных CPU | Предсказуемый отклик и от 40 FPS по п. 1.5 |
| P0-6/7/9/10/12/13 | CI, четыре снимка chronod, шесть SIGABRT AegirPoster | Загрузка UI без зависания, службы и галерея без аварий и StorageFull |
| P0-2/4/11 | Возврат есть, подключение не проверено | Сон, кнопки, USB и сеть проверить при дальнейших тестах |
| P0-5/8/Repo | Отчёт G отклонён | Сохранить строгий анализ, резерв и проверенный на ПК комплект |

### Исполнить сейчас · P0-1, P0-14, P0-R и P0-8 после 16-57-17

Выполнить этот раздел до заголовка «Архив · 16-16-51». Работать только в D:\onyxios\darwin-27.2 и предусмотренной WSL Ubuntu от root. Старые этапы ниже служат справкой. Не выполнять реальный BAT, fastboot, USB, обращения к телефону, shutdown, reset, clean, pull, push, --discard. Выключением ПК после проверки занимается родитель. Не менять system, boot, stamp, апстрим XNU напрямую, тесты, анализатор, план порта, частоты, защиты, Wi-Fi, другие драйверы и старые резервы. Исключить активный запуск и незавершённую передачу до публикации. Оставшееся меню уже завершившегося лога с END не закрывать принудительно.

1. В build/onyx-p0-rc-<GUID>/before/ сохранить нынешние fs/ramfs/ramfs.c (D2C4DC81…), components/metal/plugin/plugin/HakiosMetalCA.m (94A0FEB1…), BAT (9C3D712F…), BUILD-INFO (121EF8CF…), активные ядро 0A696879… и root C49430C3… с полными хешами. Сверить четыре файла с манифестом и G с [результатами](P0-RESULTS.md). Подготовить все изменения в отдельных каталогах. На ПК пользователь оставляет установку исполнителю. Не оставлять обязательных ручных замен.

#### P0-1 · изоляция выделения виртуальных адресов RAMFS

Цель — запросить свободный непрерывный диапазон до давления на kernel_map. Создать вспомогательную карту через штатный kmem_suballoc при инициализации VFS, без фиксированных адресов, без NOFAIL, отдельного физического буфера, изменения карты ядра вручную или повышения лимитов. Образец в /root/xnu-12377-darwin27/osfmk/vm/vm_kern.c:1206–1291,3775–3790,3906–3912. 384 МиБ виртуальных адресов покрывают 192 блока по 2 МиБ при наблюдавшихся 111, с запасом на рост кеша. Это пробный размер, при отсутствии диапазона или исчерпании карты использовать исходный путь. Следить за возможным влиянием резерва на другие потребители shared.

В `fs/ramfs/ramfs.c` сохранить резерв описателей EC339F42. В struct ramfs_slab после reserve_id (272) добавить `bool in_submap;`. Поле по умолчанию false через Z_ZERO или bzero в ramfs_meta_take. После ramfs_meta_rescues добавить

```c
static TUNABLE(uint32_t, ramfs_use_submap, "ramfs_submap", 0);
#define RAMFS_SUBMAP_SIZE ((vm_size_t)384u << 20)
static vm_map_t ramfs_slab_map;
static _Atomic uint64_t ramfs_map_hits;
static _Atomic uint64_t ramfs_map_misses;
```

В ramfs_init (3351) перед return 0 один раз, до публикации VFS и работы со страницами

```c
    if (ramfs_use_submap == 1 && ramfs_slab_map == NULL) {
        mach_vm_offset_t addr = 0;
        kmem_return_t r = kmem_suballoc(kernel_map, &addr, RAMFS_SUBMAP_SIZE,
            VM_MAP_CREATE_DEFAULT, VM_FLAGS_ANYWHERE, KMS_DATA_SHARED,
            VM_KERN_MEMORY_FILE);
        if (r.kmr_return == KERN_SUCCESS) {
            ramfs_slab_map = r.kmr_submap;
        }
        printf("ramfs: submap mb=384 active=%d kr=%d\n",
            (int)(ramfs_slab_map != NULL), (int)r.kmr_return);
    }
```

Одна карта на весь срок работы VFS, общая для всех mount. Не создавать карту в pageout и не удалять при unmount. При необходимости подключить mach/vm_statistics.h для VM_FLAGS_ANYWHERE. В ramfs_page_alloc (443–445) сохранить строку с flags. Заменить только первое объявление kr с вызовом kmem_alloc до if (kr != KERN_SUCCESS) на

```c
        kern_return_t kr = KERN_NO_SPACE;
        if (ramfs_slab_map != NULL) {
            kr = kmem_alloc(ramfs_slab_map, &base, RAMFS_SLAB_PAGES * PAGE_SIZE,
                flags, VM_KERN_MEMORY_FILE);
            if (kr == KERN_SUCCESS) {
                slab->in_submap = true;
                ramfs_alloc_event(&ramfs_map_hits, "submap-ok", wait, kr);
            } else {
                ramfs_alloc_event(&ramfs_map_misses, "submap-miss", wait, kr);
            }
        }
        if (!slab->in_submap) {
            base = 0;
            kr = kmem_alloc(kernel_map, &base, RAMFS_SLAB_PAGES * PAGE_SIZE,
                flags, VM_KERN_MEMORY_FILE);
        }
```

Сохранить без изменений primary, KERN_NO_SPACE → shared, учёт shared_retry, лимит 256, KMA_PAGEABLE, KMA_NOPAGEWAIT, код возврата, ramfs_slab_take, нулевую очистку, квоту и блокировки. В единственных двух вызовах kmem_free в ramfs.c заменить первый аргумент kernel_map на `slab->in_submap ? ramfs_slab_map : kernel_map` при ошибке таблицы (486) и `gone->in_submap ? ramfs_slab_map : kernel_map` после удаления пустого блока (546). Остальные аргументы и порядок освобождения неизменны, обе ветки после unlock. Сопоставлять по сохранённому владельцу, не по значению флага загрузки. Никаких изменений таблицы указателей или чужой карты.

В build проверить временным C-стендом реальные новые фрагменты с заглушками (`cc -std=c11 -Wall -Wextra -Werror submap_test.c -o submap_test && ./submap_test`). Проверить флаг 0, отказ создания, успех карты, её заполнение с успехом primary и с переходом на shared, полный отказ, wait=false/true, правильную карту освобождения при ошибке таблицы и при обычном удалении, повторное использование reserve_id. Убедиться, что ни новое выделение, ни печать не идут под ramfs_slab_lock. Проверить обе предыдущие ветки Z_NOWAIT и выдачи meta-reserve.

```bash
set -euo pipefail
cd /mnt/d/onyxios/darwin-27.2
export XNU_SRC=/root/xnu-12377-darwin27 XNUDEPS=/root/xnu-12377-hakios-deps THEOS=/root/theos
test -z "$(git -C "$XNU_SRC" status --porcelain)"
KF="$XNU_SRC/BUILD/obj/mach.development.bcm2837"
cmp "$KF" build/onyx-ramfs-reserve.eV9Gky/mach.development.bcm2837
KOUT=$(mktemp -d "$PWD/build/onyx-ramfs-map.XXXXXX")
cp -L "$KF" "$KOUT/before.kernel"
kernel/build.sh 2>&1 | tee "$KOUT/kernel.log"
test -s "$KF"
for word in meta-reserve submap-ok submap-miss ramfs_submap; do grep -aFq "$word" "$KF"; done
if cmp -s "$KF" "$KOUT/before.kernel"; then exit 1; fi
cp -L "$KF" "$KOUT/mach.development.bcm2837"
(cd "$KOUT" && sha256sum before.kernel mach.development.bcm2837 kernel.log > SHA256SUMS)
```

Проверить ramfs.o, сохранение линковки Wi-Fi, отсутствие FAILED/fuzz. На повторе после ошибки учитывать промежуточный статус собственной сборки, не терять исходный before.kernel. Не устанавливать не прошедший проверки файл.

#### P0-14 · порядок отрисовки только у клиентов RenderBox

В `components/metal/plugin/plugin/HakiosMetalCA.m` (3127–3140) в ветви M2V перед существующим if (sysctlbyname(...tu_debug=...)) после const char *at; вставить блок ниже. Превратить старый if в else if сразу после указанного блока. Не менять разбор существующего tu_debug, не добавлять глобальный TU_DEBUG. Два точных имени процессов. Новая опция изолирует эксперимент от backboardd, Weather, Maps, PosterBoard и других клиентов. Только на уровне конкретного клиента выбираем рисование напрямую в память со строгим порядком перекрывающихся примитивов. Это гипотеза, при сохранении дефекта проверять запись и повторное чтение поверхностей.

```objc
            const char *proc = getprogname();
            if (proc != NULL && (strcmp(proc, "iconservicesagent") == 0 ||
                strcmp(proc, "WidgetRenderer_Default") == 0) &&
                hm_boot_arg_set("rb_order=1")) {
                if (setenv("TU_DEBUG", "sysmem,rast_order", 1) == 0) {
                    hm_print("metal2vulkan: TU_DEBUG=sysmem,rast_order (rb_order)\n");
                } else {
                    hm_print("metal2vulkan: rb_order setenv failed\n");
                }
            }
```

Сохранить HM_SHOWN и штатное наличие M2V, кэш, shader archive, доступ к IOSurface и барьеры. Не включать metal_defer из другого Metal-пути. Не подменять dylib версией 16.5. В изолированном стенде с переопределёнными getprogname, hm_boot_arg_set, sysctlbyname, setenv, hm_print проверить новые строки кода до открытия устройства для обоих имён, похожего имени, backboardd, NULL, флага 0 и исходного tu_debug. Проверить, что ошибка setenv не выводит успешную отметку. Команда `cc -std=c11 -Wall -Wextra -Werror rb_test.c -o rb_test && ./rb_test`.

В WSL Ubuntu root из /mnt/d/onyxios/darwin-27.2 до правки проверить первые 5 SHA сборки R1 по build/onyx-metal27.5LDAtS/SHA256SUMS (исходник, архив, два объекта, Turnip). После правки выполнить

```bash
set -eo pipefail
cd /mnt/d/onyxios/darwin-27.2
bash tools/onyx-metal27-candidate.sh 2>&1 | tee "$(mktemp "$PWD/build/onyx-rc-metal.XXXXXX")"
```

Использовать точный OUT из вывода. Проверить DONE, исправление приватного каталога, arm64e PAC00, все 5 символов M2V, chained fixups и подпись, отсутствие новых dylib по сравнению с build/onyx-metal27.5LDAtS/HakiosMetal. Сверить наличие маркера rb_order в новом модуле и строк sysmem, rast_order в активном Turnip. Проверить `7z t "$OUT/root26-darwin.apfs"` и сравнить с final_build/root.apfs через 7z l -slt и побайтово через 7z x -so либо два свежих отдельных каталога в WSL. Разрешена дельта только lib/HakiosMetal.bundle/HakiosMetal и собственных полей контейнера APFS, без изменений прав, ссылок, владельцев, fw, init, библиотек и конфигурации. Не записывать секреты в отчёт.

#### P0-R и P0-8 · единый кандидат и проверка выпуска

В `final_build/start.bat` оставить строку 67 с базовыми аргументами целиком. Заменить только строки 68–69, включая старую метку G, одной строкой

```bat
set "CMDLINE_BASE=!CMDLINE_BASE! ramfs_submap=1 rb_order=1 park_small=0"
```

park_small=0 отключает частую смену рекомендованных ядер, не меняет топологию. Сохранить thermal=2, 7 CPU, 60 Гц, fb_threads=6 и все параметры питания. Убрать ustacks и глобальный noubwc. Диагностические буквы не возвращать. Сохранить CRLF и UTF-8 без BOM. boot-onyx-d27.ps1 — отдельный инструмент упаковки, его не менять.

1. В безопасном изолированном стенде повторить матрицу P0-8 над фрагментом меню до конца формирования CMDLINE. Убрать внешние команды, использовать фиксированный EPOCH и фиктивные идентификаторы. Сопоставить новый Enter с резервом, разница только в семи убранных и трёх новых токенах. Enter/180, 300, 600, 0, буквы с повтором. Проверить изолированный mkpayload.ps1 с фактической строкой стенда, новым ядром и новым root по команде из шага 2 архива 16-16-51 с подстановкой этих путей. Прочитать обратно XNUP, сравнить kernel/ramdisk, строку целиком, один таймер либо отсутствие при 0, длину <1024, NUL, выравнивание. Не выводить идентификаторы.
2. Выполнить PowerShell «Команды на ПК» из P0-8 ниже с $k и $r равными кандидатам, включая test-onyx-d27-pack.ps1 и boot-onyx-d27.ps1 -PackOnly. Для второго добавить `-ExtraArgs 'ramfs_submap=1 rb_order=1 park_small=0'`. Если тестовый скрипт использует свои параметры, проверку профиля выполнять именно через mkpayload. Никаких живых операций. Повторить обе упаковки после установки с путями активных файлов.
3. Подготовить в том же томе проверенные копии нового ядра, root, BAT и манифеста. В манифесте указать дату, все десять журналов, пути сборки и отката, новые хеши, статус кандидата, запуск по Enter, отсутствие аппаратной приёмки. Не оставлять G активным в инструкциях. До замены повторно сверить отсутствие сессии и исходные SHA. Заменять по одному [IO.File]::Replace с отдельным резервом, манифест последним. До окончания проверки не запускать. При любой ошибке публикации восстановить все уже заменённые файлы и сверить исходные SHA. Повторно проверить четыре файла и отсутствие изменения stamp. Не писать в system/boot. В случае локального сбоя сборки устранить его в пределах указанных файлов и тестов, остальные независимые шаги всё равно выполнить. Не выпускать комплект, в котором параметры указывают на отсутствующую реализацию.
4. Сохранить after/, дельты итерации и SHA256SUMS в резерве. Внести действительные результаты в текущие разделы PERFORMANCE.md и P0-RESULTS.md с путями, хешами, резервом и результатами проверки. Предыдущие метрики сохранить. Обозначить состояние сборки и все оставшиеся ограничения. Не объявлять достигнутыми 40 FPS или устранёнными SIGBUS и дефекты иконок по стенду. Завершить все процессы сборки и записи, сообщить итог родителю. Самостоятельно компьютер не выключать.

**После возвращения пользователя.** Один запуск start.bat → Enter (180 с). Проверить вид иконок и виджетов и, если возможно, непрерывную прокрутку. В журнале сопоставить submap active, submap-ok/miss, аварии до и после первой ошибки выделения, SQLite, StorageFull, IOSurface, отсутствие глобального TU_DEBUG, отметки rb_order у клиентов, время и паузы показа, температуру и штатный END. Ручной выбор параметров не нужен.

**Статус исполнения этапа (22 декабря 2026) — ПК-часть выполнена, единый кандидат установлен в `final_build\`, аппаратный прогон предстоит (P0 не закрыт; аппаратная стабильность, 40 FPS, устранение SIGBUS и дефектов иконок по ПК-стендам не заявляются):**
- **P0-1 · ядро RAMFS с submap (`fs/ramfs/ramfs.c` `D05CA17A41F1B51D1F9A667DF1328DCAEECA312CC22560727A839D25C0A7F206`, 110 139 Б):** поверх резерва описателей `EC339F42` добавлены `in_submap`, `TUNABLE` `ramfs_submap` (`384` МиБ `kmem_suballoc` с `KMS_DATA_SHARED` в `ramfs_init`), выделение в `ramfs_slab_map` с событиями `submap-ok`/`submap-miss`, откат на `kernel_map` primary + `KMA_DATA_SHARED` и освобождение по сохранённому `in_submap` в обеих точках `kmem_free`. Модульный C-стенд в WSL (`cc -std=c11 -Wall -Wextra -Werror submap_test.c`) прошёл 8/8 сценариев (включая `wait=false/true`, отказ создания/таблицы, переиспользование `reserve_id`, отсутствие аллокаций и печати под `ramfs_slab_lock`). Сборка через `kernel/build.sh` в `build/onyx-ramfs-map.llVShw/mach.development.bcm2837` (`20 165 016` Б, SHA-256 `451DD9BB4A93E6E84C72AC4673F4FCBE0938B7002ED580FB3329EC2E0F3F5CED`; `before.kernel` `EC339F42…`, `kernel.log` `D0210F79…`): `CC ramfs.o`, Wi-Fi влинкован, 0 `FAILED`/`fuzz`, подтверждены строки `meta-reserve`, `submap-ok`, `submap-miss`, `ramfs_submap`.
- **P0-14 · root APFS с локальным `rb_order=1` (`components/metal/plugin/plugin/HakiosMetalCA.m` `EE4B8CAE85BD8E60F3ABCDAF09C9D044418D28F3B2B0034C7ED2F3389E605A73`, 561 440 Б):** проверены первые 5 SHA сборки R1 (`build/onyx-metal27.5LDAtS/SHA256SUMS`), добавлен блок `rb_order=1` строго для `iconservicesagent` и `WidgetRenderer_Default` (`TU_DEBUG=sysmem,rast_order`) с `else if` для прежнего `tu_debug=`, без глобального `TU_DEBUG`. Модульный тест в WSL (`cc -std=c11 -Wall -Wextra -Werror rb_test.c`) прошёл 9/9 (`RB_TEST: PASS`). Сборка через `tools/onyx-metal27-candidate.sh` (лог `build/onyx-rc-metal.Xnc1lo`, `4521D941…`) в `build/onyx-metal27.bc0BaK/root26-darwin.apfs` (`25 776 128` Б, SHA-256 `9503D30DEEFCE5C234BBE40631BCEDAD5C7B5FD2299264E6C2ECDB3E02C7CEF6`; `HakiosMetal` `26 869 312` Б, `60B2AACCED546066338F67BC92C78735C6BD5DE5AE89B505B9225DACB8ECAF50`): `DONE`, `CACHE_FIX_STATUS=fixed-private-cache`, `arm64e (caps: PAC00)`, 5 символов M2V, `LC_DYLD_CHAINED_FIXUPS` и `LC_CODE_SIGNATURE`, список dylib идентичен R1 (`5LDAtS`), маркеры `rb_order` и строки Turnip `sysmem`/`rast_order` подтверждены, `7z t` и `7z l -slt` (0 отличий метаданных) пройдены, побайтовая дельта против `C49430C3…` — строго `lib/HakiosMetal.bundle/HakiosMetal`.
- **P0-R / P0-8 · публикация комплекта в `final_build\` и упаковка:** `final_build\start.bat` (`17 928` Б, UTF-8 без BOM, CRLF, SHA-256 `B4F8DAE442568F273A0ADCF429E7734F495C8DC578370947E27C17E5D450B09D`) убрал 7 токенов G (`ustacks=*`, `tu_debug=noubwc`) и метку G, добавил `ramfs_submap=1 rb_order=1 park_small=0`; изолированный стенд меню подтвердил дельту `-7/+3`, `Enter`/`180`/`00180`/`300`/`600`/`0`/`000`, отказ 12/12 неверных вводов (`P`/`C`/`G`/`p`/`c`/`g`/инъекции/пробел) с повтором `→300` и переходы `0→Enter→600→0`; `mkpayload.ps1` подтвердил XNUP (`Enter_180`/`300`/`600`: `45 941 800` Б / cmdline `542` Б; `Sec_0`: `45 941 784` Б / `518` Б; `<1024` Б, NUL, 16 Б выравнивание, 24 Б терминатор, точные байты kernel+ramdisk). Пройдены `test-onyx-d27-pack.ps1` и `boot-onyx-d27.ps1 -PackOnly -ExtraArgs 'ramfs_submap=1 rb_order=1 park_small=0'` до и после публикации (`45 941 800` Б, SHA-256 `168CE594…` / `68737C04…`). Замена в `final_build\` выполнена по одному через `[IO.File]::Replace` (`BUILD-INFO.txt` `0EDF156F34B161C9F55309B84D0AB35A9E253D3BB93406EB4AAF69E9729174E9`, `24 073` Б, все 10 логов — последним). `system.apfs` (`8B1AC0A7…`), `onyx-boot.img` (`93D3F60B…`), `plan.md` и `%TEMP%\onyx-d27-last-system-apfs.stamp` (`4277018624:639334732858124212`) не изменялись. Архив и откат: `build/onyx-p0-rc-84aa188a-1dfa-4c32-ae02-375b18d355d9` (`before/`, `after/`, `patches/`, `SHA256SUMS.txt`).

### Архив · 16-16-51 · P0-14, P0-R, P0-1 и P0-8

## P0-14 · повреждение иконок на Onyx

Исполнитель выполняет только этот раздел до «Завершённый этап … после 22-40-45». В `D:\onyxios\darwin-27.2` сначала подготовить и проверить режим G. Затем отдельно собрать офлайн-кандидат RAMFS, не устанавливать его до сравнения графики. Сохранить числовой ввод и Enter, убрать выбор букв. Не менять активную четвёрку, штамп, драйверы, Metal, загрузчик, настройки частот и защит, анализатор и файлы других задач. Не запускать настоящий BAT, USB, fastboot и устройство. Не делать reset, clean, pull, push, --discard.

#### Шаг 1 · подготовка

После остановки сохранить исходный резерв C в build/onyx-p014-739056b3-4008-48a2-af8f-e81755217a46/before/ без изменений. Проверить отсутствие активной сессии и хеши по началу [P0-RESULTS](P0-RESULTS.md). В новом каталоге build/onyx-p014-<GUID> сохранить before/ с исходными `final_build/start.bat` (66FB20844658D845CA38AADCBCC7848F898E41CC5869FE57FF523455FD0FCF66, промежуточный BAT с выбором G), `final_build/BUILD-INFO.txt` (45B2147D…) и `fs/ramfs/ramfs.c` (84F47C85…). После правок сохранить after/, патчи только этой итерации и SHA256SUMS. Сохранить все предыдущие резервы. Перед публикацией ещё раз исключить активный сеанс.

#### Шаг 2 · однопараметрическое сравнение C и G

Гипотеза — ошибка при использовании сжатых буферов Turnip либо интерпретации их размещения. Доказательств пока нет. Изменяем только запрос отключения UBWC в Turnip. Не путать с форматом текстуры 204 и с переключателем metal_noubwc другого пути. Не исправлять selector 17 заглушкой, не выдавать успешное уведомление при отсутствии регистрации. Путь параметра в `components/metal/plugin/plugin/HakiosMetalCA.m:3127–3137` до native_bridge_metal_open. В активном R1 наличие строк TU_DEBUG и noubwc подтверждено чтением двух файлов APFS. Режим G оставляет все шесть параметров снимков C для чистого сравнения.

В `final_build/start.bat` сохранить CRLF, UTF-8 без BOM и EnableDelayedExpansion. Убрать ручные профили по P0-8 выше уже сейчас. В :ASK_TIME оставить очистку SESSION_INPUT и SESSION_SEC, ввод, обработку Enter и проверку целого числа. Удалить блоки if /i для P, C, G, строки сброса PROFILE_* и блоки if defined PROFILE_* после CMDLINE_BASE. В запросе и ошибке упоминать только секунды, Enter и 0. Не подставлять сырой ввод через %SESSION_INPUT% в команду проверки. До :PARSE_TIME допускать только цифры. Сразу после исходной строки set "CMDLINE_BASE=rd=md0 …" перед выбором таймера добавить ровно две строки

```bat
set "CMDLINE_BASE=!CMDLINE_BASE! ustacks=chronod ustacks_at=55 ustacks_ms=30000 ustacks_count=4 ustacks_threads=24 ustacks_tname=* tu_debug=noubwc"
set "SESSION_LABEL=!SESSION_LABEL! (проверка иконок, Turnip без UBWC)"
```

G — внутреннее имя этого эксперимента. Для пользователя запуск по Enter. Сравнить результат при Enter и 180 с прежним G из архива, включая порядок токенов. Относительно C добавлен только tu_debug=noubwc. Для других чисел меняется только таймер. Не включать hakios_prof и touch_lat. При последующем выпуске обычного комплекта удалить обе строки.

Проверить как на этапе C безопасным стендом. Изолировать только :ASK_TIME … конец формирования CMDLINE в отдельном .cmd под build с фиксированным тестовым EPOCH и фиктивными identity/wifi_mac. До запуска проверить, что нет внешнего загрузчика, вызовов устройства, PowerShell времени и основного меню. Выполнить проверки ввода по P0-8 выше и переходы 0 → Enter → 600 → 0 в одном процессе. Изолированно проверить передачу аргументов упаковщику из рабочего каталога, с новыми временными именами $tmp в build и строкой $testCmdline из стенда, без вывода реквизитов

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\final_build\tools\mkpayload.ps1 -Output $tmp -Kernel .\final_build\hakios-kernel -Ramdisk .\final_build\root.apfs -Cmdline $testCmdline
if ($LASTEXITCODE -ne 0) { throw 'mkpayload' }
```

Разобрать XNUP для C/G по `final_build/tools/mkpayload.ps1:23–47,61–75`, проверить строку целиком, длину <1024, NUL, выравнивание и буквальную звёздочку. Удалять только свои временные payload. После проверки опубликовать BAT рядом с прежними образами, обновить манифест и указать резерв, лог C, новый SHA BAT, все девять журналов. При ошибке восстановить прежние BAT и манифест. Сбой офлайн-сборки из шага 3 не блокирует независимую публикацию G.

**Что проверять на телефоне.** После сообщения о готовности пользователь запускает start.bat → Enter, 180 с. Если интерфейс появился, посмотреть на те же иконки до движения и после одного короткого свайпа. При зависании дождаться возврата. В итоговом логе искать `tu_debug=noubwc` в cmdline и `metal2vulkan: TU_DEBUG=noubwc` отдельно у iconservicesagent и backboardd, сравнить изображения, минимальное полное окно, шесть последних окон, паузы ≥90 мс, driver_us, gpu_wait_us, объём буферов и температуру. Отметка плагина означает передачу переменной, не гарантирует выбор драйвером конкретной раскладки. При отсутствии метки проверить получение параметра. При улучшении сохранить результат и оценить необходимость повторного сравнения по оставшимся симптомам. При сохранении дефекта проверять шаг строки и формат RGhA, синхронизацию доступа к IOSurface и соответствие плагина версии Turnip. Не менять глобальный профиль по одному наблюдению.

**Если управление остаётся медленным**, даже при чистых иконках P0-R открыт. В отдельной итерации измерить время касание → ввод → swap → показ по `tl: p/i/s/v` через touch_lat=1 на выбранном базовом варианте. Наличие соответствующих точек в установленном бинарнике перепроверить. Не добавлять подробный поток событий в этот эксперимент и не оценивать скорость реакции по счётчику submit.


#### Шаг 3 · ограниченный резерв описателей RAMFS, только офлайн

В `fs/ramfs/ramfs.c` (до правок SHA-256 `84F47C858B9FAF7CA070A85B6174F3A74A9768D5433DB74F806CD4D6B797B402`) при `ramfs_pageout` → `ramfs_page_alloc(false)` на 2656, 381–397 возможен отказ Z_NOWAIT. Воспроизведено на 5660 лога до kmem_alloc. Резерв даёт до восьми одновременно занятых описателей при нехватке метаданных. Он не резервирует страницы и не устраняет ошибки выделения памяти под сами страницы или таблицу. Не трогать ramfs_slab_take, ramfs_store, флаги ожидания, лимиты, порядок VM, shared_retry, квоту, lock group и формат других счётчиков. Не добавлять ожиданий памяти в pageout.

В структуре на 266–272 сразу после bool shared_retry добавить `uint8_t reserve_id;`. Ноль у обычного объекта гарантирован Z_ZERO. Сразу после LCK_MTX_DECLARE на 273 добавить

```c
#define RAMFS_META_RESERVE 8u
static struct ramfs_slab ramfs_meta_pool[RAMFS_META_RESERVE];
static _Atomic uint64_t ramfs_meta_rescues;
```

Перед определением ramfs_page_alloc, после ramfs_release_retry на 378, добавить два помощника. На входе блокировка не удерживается. Пока описатель занят, reserve_id неизменен. Сканирование пула под существующей блокировкой читает только reserve_id. На вход ramfs_meta_put попадает только неопубликованный или уже изъятый из таблицы объект, находящийся в исключительном владении вызывающего кода.

```c
static struct ramfs_slab *
ramfs_meta_take(void)
{
    struct ramfs_slab *s = NULL;

    lck_mtx_lock(&ramfs_slab_lock);
    for (uint32_t i = 0; i < RAMFS_META_RESERVE; ++i) {
        if (ramfs_meta_pool[i].reserve_id == 0) {
            s = &ramfs_meta_pool[i];
            bzero(s, sizeof(*s));
            s->reserve_id = (uint8_t)(i + 1);
            break;
        }
    }
    lck_mtx_unlock(&ramfs_slab_lock);
    return s;
}

static void
ramfs_meta_put(struct ramfs_slab *s)
{
    uint8_t id = s->reserve_id;

    if (id == 0) {
        kfree_type(struct ramfs_slab, s);
        return;
    }
    if (id > RAMFS_META_RESERVE || s != &ramfs_meta_pool[id - 1]) {
        panic("ramfs: invalid reserve descriptor");
    }
    lck_mtx_lock(&ramfs_slab_lock);
    bzero(s, sizeof(*s));
    lck_mtx_unlock(&ramfs_slab_lock);
}
```

В ramfs_page_alloc сразу после исходного присваивания slab через kalloc_type на 393 перед прежним if (slab == NULL) вставить

```c
        if (!wait && slab == NULL) {
            slab = ramfs_meta_take();
            if (slab != NULL) {
                ramfs_alloc_event(&ramfs_meta_rescues, "meta-reserve", wait, KERN_SUCCESS);
            }
        }
```

Оставить исходный учёт meta и return NULL после исчерпания резерва. meta-reserve означает только выдачу описателя. Вызывать ramfs_alloc_event после unlock. Вне новых помощников заменить только три освобождения после ramfs_release_retry. На 429 и 443 вместо `kfree_type(struct ramfs_slab, slab);` вызвать `ramfs_meta_put(slab);`, на 503 заменить `kfree_type(struct ramfs_slab, gone);` на `ramfs_meta_put(gone);`. Сохранить последовательность удаления из таблицы, unlock, kmem_free где он был, ramfs_release_retry, ramfs_meta_put. После возврата описателя не обращаться к нему. Не трогать освобождение массива указателей на 449. Никаких вызовов аллокатора/печати под новой критической секцией.

В одноразовом каталоге build проверить извлечённые из результата тела обоих помощников с подстановками для ядра и контролем блокировки (`cc -std=c11 -Wall -Wextra -Werror reserve_test.c -o reserve_test && ./reserve_test` в WSL). Восемь разных адресов, девятый NULL, освобождение среднего и повторное получение с нулями в base, used, touched, nused, shared_retry. После полного освобождения все восемь снова доступны. Один обычный объект должен пройти kfree_type один раз, ни один статический туда не попадает. Вручную сверить обе ветви отказа и обычное освобождение. На временной копии лога под build заменить строку события meta на `ramfs: alloc kind=meta-reserve wait=0 kr=0 count=1` и проверить `python -B tools/onyx_d27_report.py --json --p0` с путём этой копии. Проверять только распознавание события и отсутствие отказа именно по meta-reserve, остальные ошибки лога не подавлять. Исходный журнал и анализатор не изменять.

#### Шаг 4 · сборка кандидата и проверка комплекта

WSL Ubuntu root. Если XNU_SRC грязный или исходное ядро отличается, не затирать состояние, зафиксировать блокировку офлайн-части. Запрещены --discard и установка кандидата в final_build.

```bash
set -euo pipefail
cd /mnt/d/onyxios/darwin-27.2
export XNU_SRC=/root/xnu-12377-darwin27 XNUDEPS=/root/xnu-12377-hakios-deps THEOS=/root/theos
test -z "$(git -C "$XNU_SRC" status --porcelain)"
KF="$XNU_SRC/BUILD/obj/mach.development.bcm2837"
cmp "$KF" final_build/hakios-kernel
KOUT=$(mktemp -d "$PWD/build/onyx-ramfs-reserve.XXXXXX")
cp -L "$KF" "$KOUT/before.kernel"
kernel/build.sh 2>&1 | tee "$KOUT/kernel.log"
test -s "$KF"
grep -aFq 'meta-reserve' "$KF"
if cmp -s "$KF" "$KOUT/before.kernel"; then exit 1; fi
cp -L "$KF" "$KOUT/mach.development.bcm2837"
(cd "$KOUT" && sha256sum before.kernel mach.development.bcm2837 kernel.log > SHA256SUMS)
```

Проверить ramfs.o, линковку Wi-Fi, отсутствие FAILED/fuzz и посторонних дельт. Выполнить только блок PowerShell «Команды на ПК» из P0-8 ниже с $k равным абсолютному пути кандидата в KOUT, $r равным .\final_build\root.apfs. Обязательны test-onyx-d27-pack.ps1 и boot-onyx-d27.ps1 с -PackOnly. Не выполнять установку из прошлых этапов. При сбое зафиксировать причину и отдельно сообщить готовность G.

Проверить неизменность всех четырёх SHA и stamp после работ. Дописать сюда и в P0-RESULTS результаты, хеши, путь отката BAT и отдельно путь кандидата. Не переписывать метрики C и plan.md. Явно сообщить, что установлено и что ждёт телефона. P0-1 останется открытой до отдельного аппаратного прогона и проверки ошибок записи, meta, shared-fail и SIGBUS. Графический прогон G проводится на исходном 0A696879.

**Статус исполнения этапа (22 декабря 2026) — ПК-часть выполнена, аппаратный прогон G предстоит (P0 не закрыт):**
- **Готовность запуска по Enter (`P0-14` / `P0-8`, установлено в `final_build\`):** `final_build\start.bat` (`18 092` Б, UTF-8 без BOM, CRLF, SHA-256 `9C3D712F1998AA2AE56C62855B05EE66BE861CA1A7C750EBD831CC3EA733D614`) упрощён по P0-8: убраны буквы `P`/`C`/`G`, ветки `PROFILE_*` и сырая подстановка `%SESSION_INPUT%`; пользователь вводит только секунды, `Enter` (180 с) или `0` (без таймера), параметры эксперимента G (`ustacks=chronod … ustacks_tname=* tu_debug=noubwc`) применяются автоматически. Изолированный стенд меню подтвердил совпадение `Enter`/`180`/`00180` с архивным G (`66FB2084…`), дельту против C (`696461FF…`) ровно в `+tu_debug=noubwc`, корректность `300`/`600`/`0`/`000`, отказ `12/12` неверных вводов (`P`/`C`/`G`/`p`/`c`/`g`/`abc`/`12a`/инъекции/пробел) с повтором `→300` и переходы `0 → Enter → 600 → 0` в одном процессе. Изолированный `mkpayload.ps1` подтвердил XNUP (`Enter_180`/`Sec_300`/`Sec_600`: `45 941 608` Б / cmdline `618` Б; `Sec_0`: `45 941 592` Б / `594` Б; `C_ref`: `45 941 592` Б / `602` Б; `<1024` Б, NUL и буквальный `ustacks_tname=*`). Обновлён `final_build\BUILD-INFO.txt` (`19 704` Б, SHA-256 `121EF8CF94F6BC7E346DB25ED1981D19722AE60004C3FFA14CE6358F7CE4DBBE`, все 9 логов и пути отката). Четыре активных образа (`hakios-kernel` `0A696879…`, `root.apfs` `C49430C3…`, `system.apfs` `8B1AC0A7…`, `onyx-boot.img` `93D3F60B…`), анализатор/тесты (`A524B868…`, `217D6D1A…`) и `plan.md` не изменялись; `%TEMP%\onyx-d27-last-system-apfs.stamp` отсутствовал и не создавался.
- **Офлайн-кандидат резерва метаданных RAMFS (`P0-1`, НЕ установлен в `final_build\`):** в `fs/ramfs/ramfs.c` (`108 934` Б, SHA-256 `D2C4DC8117A64687BE22E38C3CCC0E93158BFAADBA766DAF489E2318F88D32E9`) добавлены `reserve_id`, статический пул `RAMFS_META_RESERVE=8u`, `ramfs_meta_take`/`ramfs_meta_put`, резервный путь `!wait && slab == NULL` с событием `meta-reserve` и три замены `kfree_type` → `ramfs_meta_put`. Пройдены модульный тест в WSL (`cc -std=c11 -Wall -Wextra -Werror`, `RESERVE_TEST: PASS`, 8 разных адресов, 9-й `NULL`, обнуление при переиспользовании, 1 обычный `kfree_type`, баланс блокировок) и проверка `onyx_d27_report.py --json --p0` на временной копии `16-16-51` (`ramfs_events={"meta-reserve":1}`, отказ `ramfs_event:meta` снят, `ramfs_failures_min=1` сохранён). Собрано офлайн-ядро `build/onyx-ramfs-reserve.eV9Gky/mach.development.bcm2837` (`20 164 720` Б, SHA-256 `EC339F4254554A7A4E5DF8CC1B2E6AABD347F33B651E963DD8CD453EFB3AA1B8`; `before.kernel` `0A696879…`, `kernel.log` `C8C2ADBB…`, 1 файл обновлён, `CC ramfs.o`, Wi-Fi влинкован, `meta-reserve` найден, 0 `FAILED`/`fuzz`). Пройдены `test-onyx-d27-pack.ps1` (`ALL PACK-ONLY TESTS PASSED`) и `boot-onyx-d27.ps1 -PackOnly` (`45 941 464` Б, SHA-256 `6AF97EA8…`). P0-1 остаётся открытой до отдельного аппаратного прогона.
- **Архив и откат (`P0-Repo`):** прежний резерв режима C сохранён без изменений в `build/onyx-p014-739056b3-4008-48a2-af8f-e81755217a46/before/` (`start.bat` `696461FF…`, `BUILD-INFO.txt` `45B2147D…`, `ramfs.c` `84F47C85…`). Новый архив итерации (`before/`, `after/`, `patches/`, `SHA256SUMS.txt`) сохранён в `build/onyx-p014-a57c276a-ccc5-4720-8f54-2f8cb4dd9b38` (исходный промежуточный BAT `66FB2084…`, манифест `45B2147D…`, `ramfs.c` `84F47C85…`). Реальный BAT, USB, fastboot и телефон не запускались. Следующий аппаратный шаг — запустить `final_build\start.bat` (закрыв прежнее окно `16-16-51`, если оно ещё открыто) и нажать `Enter` (180 с) на исходном ядре `0A696879…`.

### Завершённый этап · P0-13, P0-R, P0-5 и P0-8 после 22-40-45

## P0-13 · экран блокировки ждёт список расширений Chrono

Выполнить этот раздел до «Завершённый этап … после 22-12-44». Рабочая папка `D:\onyxios\darwin-27.2`. Только ПК. При отсутствии активной сессии сверить SHA локального журнала (501EBE41…), четвёрки и BAT/манифеста по [отчёту](P0-RESULTS.md). В отдельном каталоге build с GUID сохранить исходные версии BAT, манифеста, анализатора и тестов в обеих папках. После работы сохранить архив изменений этой итерации и SHA256SUMS. Никаких изменений ядра, root, system, boot, stamp, Metal, служб, обоев, sandbox, глобальных таймаутов и источников XNU. Не выполнять reset/clean/pull/push. Не запускать настоящий BAT или устройство.

#### Цель C и границы доказательства

Снимок `arch/arm64/kernel/loader_return.c:1088–1158` по умолчанию содержит SpringBoard и backboardd. Сохранить его. В `arch/arm64/kernel/user_exception_trace.c:204–234,239–248,251–335,423–462,480–497` цепочка ustacks_init → ustacks_fire → ustacks_task → ustacks_say позволяет добавить периодические снимки одной службы без сборки ядра. При `ustacks_tname=*` отчёты идут и в loader log. При отсутствии задачи сообщение `ustacks: no process called chronod` выводится через printf, искать также в хвосте kernel buffer. В ядре проверено наличие всех шести имён аргументов. Ограничение количества попыток учитывает и отсутствие процесса. Цель — увидеть, чем занят chronod в 55, 85, 115 и 145 с от старта ядра (приблизительно, не абсолютные отметки времени лога). Не сочетать с профилем CPU.

#### Изменения BAT

В `final_build/start.bat` (SHA 0E046FE7…) сохранить кодировку UTF-8 без BOM, CRLF и EnableDelayedExpansion. В :ASK_TIME после сброса PROFILE_UI добавить `set "PROFILE_CHRONO="`. В подсказку и ошибку добавить латинскую C (диагностика загрузки 180 с). После ветки P и до числовой проверки (48–53) вставить

```bat
if /i "!SESSION_INPUT!"=="C" (
    set "PROFILE_CHRONO=1"
    set "SESSION_SEC=180"
    goto :TIME_OK
)
```

Сразу после блока if defined PROFILE_UI (74–77), до сборки CMDLINE

```bat
if defined PROFILE_CHRONO (
    set "CMDLINE_BASE=!CMDLINE_BASE! ustacks=chronod ustacks_at=55 ustacks_ms=30000 ustacks_count=4 ustacks_threads=24 ustacks_tname=*"
    set "SESSION_LABEL=180 сек. (диагностика chronod)"
)
```

Оставить Enter, P, 0, число, порядок запуска и логирования без изменений. В C должен быть один таймер 180 и ровно шесть новых аргументов относительно Enter, звёздочка буквальная. Не добавлять hakios_prof, touch_lat или stacks. Полную строку с реквизитами не выводить.

#### Исправление ложного допуска P0-5

В `tools/onyx_d27_report.py` рядом с RE_FB_WINDOW:37 добавить `RE_FB_SHOWN = re.compile(r"MiniIOMobileFramebuffer:\s+flipping:\s+(\d+) frames shown by address\b")`. В parse_log_lines создать локальный `fb_shown_max = None`. Внутри существующего ограничения на прямой поток логов на 203–211 (после первого kernel log, до expired, вне kept и kernel buffer) перед fb_matches:

```python
for shown in RE_FB_SHOWN.finditer(line):
    fb_shown_max = max(fb_shown_max or 0, int(shown.group(1)))
```

Добавить поле fb_shown_max в fb_windows_summary на 434. Не складывать flip с frames in, одни и те же кадры представлены двумя способами. В evaluate_p0_extra:635 после проверки длительности tl для 180 с и более добавить

```python
if cmdline_timer_sec is not None and cmdline_timer_sec >= 180:
    fb = record.get("fb_windows_summary") or {}
    frames = sum(w["frames"] for w in record.get("fb_windows", [])
                 if w["elapsed_ms"] > 0)
    if max(frames, fb.get("fb_shown_max") or 0) <= 5:
        reasons.append("insufficient_fb_progress")
```

Сохранить прежнее требование swap5 и обычный режим без --p0. Порог 5 привязан к наблюдаемому зависанию прямо после начальных swap 1–5. Это минимальная проверка достаточности данных. FPS и видимый UI проверять отдельно. В format_text:762–800 вывести fb_shown_max и пояснение при недостатке кадров. Не принимать пустые/нулевые окна, kept и хвост за прогресс. Для диагностического C добавить в JSON число уникальных заголовков chronod по (PID, at_us), без адресов и имён потоков. Парсить по всему журналу, включая kernel buffer, дубли одного заголовка учитывать один раз. Точный формат `ustacks: chronod[49] 12 threads, shared cache slide 0x1234, uptime 55.000, at 168000000`. Признак `ustacks: no process called chronod` вывести отдельным bool, он не доказывает постоянное отсутствие.

В `tools/test_onyx_d27_report.py` на базе VALID_P0_LOG:30–49 проверить смену 120 frames shown на 2 и добавление окна 3 frames in 39557 ms (провал только --p0), границу 5/6 по каждому пути, отсутствие двойного учёта 3+2 и 4+4 для одних кадров, нулевое время, отсутствие данных, post-expired, kept, два отдельных окна суммой >5. Сохранить старые тесты и сценарий 120 frames shown. Для chronod проверить сдвоенные снимки, разный PID/время, отсутствие процесса и отсутствие утечки адреса. Синхронизировать обе копии после тестов.

#### Обязательные проверки P0-8

1. Выполнить PowerShell из каталога Darwin

```powershell
foreach ($dir in @('tools','final_build/tools')) {
    python -B -m unittest discover -s $dir -p test_onyx_d27_report.py
    if ($LASTEXITCODE -ne 0) { throw 'report tests' }
    foreach ($log in (Get-ChildItem final_build/logs/session-*.txt | Sort-Object Name)) {
        $json = python -B "$dir/onyx_d27_report.py" --json --p0 $log.FullName
        if ($LASTEXITCODE -ne 1 -or ($json -match 'wifi_mac=|identity=')) { throw $log.Name }
        $json | ConvertFrom-Json | Out-Null
    }
}
```

Сверить 8 известных журналов по времени. service_crashes 29/4/28/22/5/63/0/0, ui_signal_exits 2/11/0/2/0/3/0/0, watchdog_events 1/0/0/0/0/0/20/0. В 22-40-45 единственный отказ P0 insufficient_fb_progress, одно окно 3/39557, максимум flip 2, dprof 10/462. В 22-12-44 по-прежнему только watchdog_events=20. Новые журналы отдельно.
2. Повторить проверку меню и mkpayload из пунктов 3–4 «Проверки и выпуск P0-8» прошлого этапа в изолированном стенде с фиктивными параметрами. Включить C, c, P→C, C→P, C→Enter, C→0, ошибку и повтор. Сравнить командные строки Enter/0/P/180/600 с резервом, C с Enter плюс точные токены из плана. Разобрать итоговый XNUP для C через формат `final_build/tools/mkpayload.ps1:23–47,61–75`, проверить буквальное `ustacks_tname=*`, длину <1024, NUL и единственный таймер. Реальный BAT, USB, fastboot не запускать.
3. Сверить SHA-256 всех четырёх неизменных файлов, согласованность анализатора/тестов, резерв и SHA BAT. Обновить BUILD-INFO с режимом C, исходной четвёркой, путём отката и восьмым логом. Обновить статус в сводке, очереди PERFORMANCE.md и P0-RESULTS.md. При ошибке восстановить прежние инструменты и BAT.
4. Аппаратный прогон делает пользователь через `start.bat` → латинская C → Enter, 180 с. Ничего открывать не надо, даже при яблоке дождаться возврата. Затем разобрать повторяющиеся стеки chronod по локальному кэшу 24B119 со slide каждого снимка, сопоставить с 0x106 и 0x158 по именам функций, не фиксировать TID между загрузками. Если нет процесса, проверить регистрацию job и запрос службы. Если есть повторяющееся ожидание, определить зависимость и проверить её отдельно. Если C загрузится, повторить обычный Enter для сравнения без профилирования. До локализации не отключать Chrono и не подменять ответ пустым списком. Критерий закрытия — повторяемый выход за логотип на доступный для ввода экран с работающими виджетами.

**Статус исполнения этапа (22 декабря 2026) — ПК-часть выполнена, аппаратный прогон предстоит:**
- **P0-13 (`final_build/start.bat`):** обновлён (`18 563` Б, UTF-8 без BOM, CRLF, SHA-256 `696461FF655AAF8E347996AFD73C71EFA1AB2354D337F28FCA39646BBB9D5FE6`): добавлен опциональный режим `C`/`c` (180 с, диагностика `chronod`, ровно шесть новых аргументов с буквальным `ustacks_tname=*` и единственным `loader_return_after=180`, без `hakios_prof`/`touch_lat`/`stacks`), сброс `PROFILE_CHRONO` в `:ASK_TIME`; режимы `Enter`, `0`, `P`, `p`, `180`, `600` и повтор после ошибки побайтово совпадают с прежним `start.bat`. Проверено безопасным стендом подмножества меню (включая `P→C`, `C→P`, `C→Enter`, `C→0`, `xyz→C`) и изолированным `mkpayload.ps1` (XNUP OK: `C` `45 941 592` Б / cmdline `602` Б; `Enter` `45 941 496` Б / `504` Б; `P` `45 941 544` Б / `547` Б; `0` `45 941 464` Б / `480` Б; все `<1024` Б, NUL-терминатор и буквальный `ustacks_tname=*` подтверждены).
- **P0-5 (`tools/onyx_d27_report.py`, `tools/test_onyx_d27_report.py` и копии в `final_build/tools/`):** добавлены `fb_shown_max` в `fb_windows_summary`, проверка `insufficient_fb_progress` в `--p0` для сессий ≥180 с (максимум суммы кадров полных окон и `fb_shown_max` ≤ 5), а также `chronod_ustacks_headers` (уникальные `(PID, at_us)` по всему логу без адресов и имён потоков) и `chronod_ustacks_no_process`. Обе копии синхронизированы (`A524B868…` и `217D6D1A…`), пройдены `36/36` тестов и прогон 8 исторических логов (`--json --p0` возвращает `1`, утечек идентификаторов нет; `service_crashes` 29/4/28/22/5/63/0/0, `ui_signal_exits` 2/11/0/2/0/3/0/0, `watchdog_events` 1/0/0/0/0/0/20/0; на `22-40-45` единственный отказ `insufficient_fb_progress`, 1 окно `3/39557`, `fb_shown_max=2`, `dprof 10/462`; на `22-12-44` по-прежнему только `watchdog_events=20`).
- **P0-8 и P0-Repo:** четыре образа (`hakios-kernel` `0A696879…`, `root.apfs` `C49430C3…`, `system.apfs` `8B1AC0A7…`, `onyx-boot.img` `93D3F60B…`) и метка `%TEMP%\onyx-d27-last-system-apfs.stamp` (`4277018624:639334732858124212`) не изменялись; активных сессий нет; реальный `start.bat`, USB, fastboot и телефон не запускались. Резерв, дельта, патчи и `SHA256SUMS.txt` сохранены в `build/onyx-p013-p05-p08-ab862c2f-beb2-469a-a96f-9ada371b45c8`. Следующий шаг — аппаратный прогон пользователем: `final_build\start.bat` → латинская `C` → Enter (180 с).

### Завершённый этап · P0-R, P0-5, P0-12 и P0-8 после 22-12-44

Только этот раздел и следующий P0-12 до «Завершённый этап … после 21-33-25». Работать в `D:\onyxios\darwin-27.2`. До правок исключить активный сеанс, сверить лог и четвёрку из [отчёта](P0-RESULTS.md). В уникальной папке build с GUID сохранить исходные версии `tools/onyx_d27_report.py`, `tools/test_onyx_d27_report.py` и их копий в final_build/tools, `final_build/start.bat` (3F78316B…), `final_build/BUILD-INFO.txt` (BEFD65BD…). После работы добавить дельту этой итерации и SHA256SUMS. Сохранить прочие изменения. Никаких сборок ядра или образов, замены четвёрки, изменений stamp, драйверов, Metal, VM, защит, таймаутов и списка процессов. Не запускать настоящий BAT, USB, fastboot или телефон. Не выполнять reset/clean/pull/push.

#### P0-R · один диагностический режим запуска

В ядре обнаружены строки hakios_prof_secs и dprof. В `drivers/board/drivers.c:101` запускается профилировщик, `arch/arm64/kernel/prof.c:306–361,446–464` выбирает задачу по имени и снимает PC выполняющихся потоков на других CPU. На 226–251 и 296–299 печатаются адреса и выборки. Он не измеряет время спящих потоков, сам создаёт нагрузку и увеличивает лог. Интервал 15 с выбран для ограничения объёма. Режим P используется только для локализации, для допуска нужна обычная сессия.

В `final_build/start.bat` сохранить UTF-8, переводы строк и имеющийся EnableDelayedExpansion. В :ASK_TIME перед set /p очищать `set "PROFILE_UI="` при каждом входе. Добавить в подсказку «P = диагностика UI на 180 с». После блока пустого Enter перед числовой проверкой вставить

```bat
if /i "!SESSION_INPUT!"=="P" (
    set "PROFILE_UI=1"
    set "SESSION_SEC=180"
    goto :TIME_OK
)
```

После существующего присваивания CMDLINE_BASE на строке 65 перед вычислением CMDLINE добавить

```bat
if defined PROFILE_UI (
    set "CMDLINE_BASE=!CMDLINE_BASE! hakios_prof=backboardd hakios_prof_secs=15"
    set "SESSION_LABEL=180 сек. (профиль backboardd)"
)
```

В :ASK_TIME также сбрасывать SESSION_SEC перед новым вводом, чтобы ввод 0 после P не наследовал 180. Сохранить прежние Enter, 0, числовой таймер, имя логов, порядок запуска, штатный payload и возврат. Отдельных режимов для обоев сейчас не добавлять. Не печатать идентификаторы или полную cmdline в отчёт.

#### P0-5 · вывести полное время окон framebuffer

В `tools/onyx_d27_report.py` в parse_log_lines после распознавания маркеров и очистки NUL собирать в локальные списки интервалы до первого expired, после первой строки kernel log (128–173). Исключить последующий kernel buffer и сохранённые дубли по явным границам секций. Одинаковые отдельные окна с одинаковыми числами не склеивать. Искать через finditer внутри строки. Применить регулярные выражения

```python
RE_FB_WINDOW = re.compile(
    r"MiniIOMobileFramebuffer: (\d+) frames in (\d+) ms "
    r"\(\d+ a second\), (\d+) us each in the driver, after (\d+) us waiting for the GPU"
)
RE_FB_PAUSES = re.compile(
    r"MiniIOMobileFramebuffer: from one frame to the next:[^\r\n]*?; (\d+) pauses"
)
```

Вывести в JSON поле `fb_windows` со списком line, frames, elapsed_ms, driver_us, gpu_wait_us, pauses_ge90 (null при пропуске) и fps=1000*frames/elapsed_ms при положительном времени. Связать pauses только с последним предшествующим окном до следующего заголовка или конца секции. Разбирать и склейку `35 pausestl:` (4930). Нулевые времена не делить. В тексте и JSON дать взвешенную оценку по последним шести полным окнам, сумму кадров и мс, число реально имеющихся отчётов pauses и сумму наблюдаемых пауз. Не считать неполные данные нулём. Контроль 22-12-44 — 26 заголовков, последние 6 дают 339 кадров / 30211 мс, 243 паузы. Не отклонять лог только за низкий FPS в статике. Если включён профиль, показать число строк `dprof: backboardd:` и сумму зарегистрированных samples, не сохранять адреса и необработанные строки в JSON. В результатах отделить автоматическую проверку от подтверждения пользователем реакции UI.

## P0-12 · повторные таймауты расширений обоев

**Открыт.** Симптом и хронология — [22-12-44](P0-RESULTS.md), 4321–5085, 6198–6379. Таймауты идут после начала замедления и до первичных отказов RAMFS. Нет доказательства конкретного зависания native_bridge_metal_open. В `components/metal/plugin/plugin/HakiosMetalCA.m:3144–3206` между сообщениями есть pipe/dispatch, выбор кэша, открытие устройства и получение его имени. Не менять их в этом опыте. При повторе на отзывчивом UI отдельно профилировать AegirPoster.

В `tools/onyx_d27_report.py:27–33,93,173–187,331–337,361–397,439–468,599–635` добавить учёт watchdog независимо от общего RE_EVENT. Сохранить service_crashes, service_sigkills, их фильтры и отдельные UI-счётчики. Ввести

```python
RE_WATCHDOG = re.compile(
    r"exec:\s+(?:(?P<request>SIGKILL to)\s+)?(?P<proc>[\w.+-]+)\[(?P<pid>\d+)\]\s+"
    r"(?P<action>from runningboardd\[\d+\]|ends by signal 9),\s*"
    r"reason namespace 10 code 0[xX]8[bB][aA][dD][fF]00[dD]\b"
)
```

В начале parse_log_lines `watchdogs = {}`. Перед циклом RE_EVENT на каждой очищенной строке независимо от секции

```python
for m in RE_WATCHDOG.finditer(line):
    requested = bool(m["request"])
    if requested != m["action"].startswith("from "):
        continue
    name = PROC_ALIAS.get(m["proc"], m["proc"])
    key = (name, int(m["pid"]))
    sources = watchdogs.setdefault(key, set())
    sources.add("request" if requested else "exit")
```

Перед evaluate_strict сформировать `watchdog_events = [dict(process=n, pid=p, sources=sorted(v)) for (n, p), v in sorted(watchdogs.items())]`. Возвращать в JSON и передавать в evaluate_strict как необязательный именованный параметр. При непустом списке добавить причину `watchdog_events=N` по уникальным PID и именам. В format_text отдельно показать общее число, сколько подтверждено exit, имена и PID. Запрос без совпадающего выхода учитывать как сигнал проблемы с указанием источника. Не классифицировать обычный SIGKILL как watchdog и не суммировать это поле с service_sigkills.

#### Проверки и выпуск P0-8

1. В `tools/test_onyx_d27_report.py` добавить тесты request+exit в обоих порядках, повторы kept, только exit, только request с другим итогом, несовпадающие namespace/code, обычный SIGKILL, раздельные файлы, склейка и NUL. Для framebuffer проверить пропуск pauses посередине, одинаковые соседние окна, нулевое время, границы лога, склейку с tl, взвешивание и отсутствие данных. Для dprof проверить отсутствие и наличие профиля. Не ослаблять действующие тесты.
2. Проверить обе копии после синхронизации, хеши совпадают. В PowerShell из корня Darwin выполнить

```powershell
foreach ($dir in @('tools','final_build/tools')) {
    python -B -m unittest discover -s $dir -p test_onyx_d27_report.py
    if ($LASTEXITCODE -ne 0) { throw 'report tests' }
    foreach ($log in (Get-ChildItem final_build/logs/session-*.txt | Sort-Object Name)) {
        $json = python -B "$dir/onyx_d27_report.py" --json --p0 $log.FullName
        if ($LASTEXITCODE -ne 1 -or ($json -match 'wifi_mac=|identity=')) { throw $log.Name }
        $json | ConvertFrom-Json | Out-Null
    }
}
```

Проверить семь известных сессий по времени. service_crashes 29/4/28/22/5/63/0, ui_signal_exits 2/11/0/2/0/3/0, watchdog_events 1/0/0/0/0/0/20. Для последнего exit у 19, SIGKILL у 26, единственное основание автоматического отказа watchdog_events=20. В первом логе 6227–6228 один AegirPoster[424]. Новые сессии проверять отдельно.
3. Только из безопасных фрагментов :ASK_TIME до окончания вычисления CMDLINE собрать в build одноразовый стенд .cmd с фиксированным тестовым EPOCH, фиктивными identity/wifi_mac, EnableDelayedExpansion и завершением до любых действий с устройством. Исключить реальные вызовы загрузчика, PowerShell получения времени и меню. Проверить до запуска стенда отсутствие команд доступа к устройству. Подать Enter, P, p, 0, 180, 600, ошибку и повторный ввод, P затем Enter/0 в одном процессе. Сравнить обычные режимы со старым вводом, для P ровно два дополнительных токена и один loader_return_after=180. Изолированно проверить реальный упаковщик с тестовой строкой из стенда

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\final_build\tools\mkpayload.ps1 -Output $tmp -Kernel .\final_build\hakios-kernel -Ramdisk .\final_build\root.apfs -Cmdline $testCmdline
if ($LASTEXITCODE -ne 0) { throw 'mkpayload' }
```

Для каждого режима использовать новый файл в build. Сверить XNUP и cmdline по `mkpayload.ps1:23–47,61–75`, заголовок 8, имя 16, длина uint32 LE, reserved 4, данные с выравниванием 16, строка UTF-8 с NUL. Проверить размер cmdline менее 1024 байт. Удалять только свои временные payload. Не запускать реальный start.bat. Перед заменой исключить активный сеанс. При сбое вернуть прежние инструменты и BAT.
4. Обновить BUILD-INFO, сводку и очередь PERFORMANCE.md, P0-RESULTS.md, приложить версии и пути отката, сверить SHA четырёх неизменных файлов, BAT и анализаторов. Для следующего прогона указать пользователю `start.bat` → латинская P → Enter, 180 с. При появлении экрана попробовать один короткий свайп и повторить через 10–15 с, если получится. Не требовать разблокировки и открытия обоев. Даже если UI не отвечает, достаточно итогового лога и описания реакции. В нём сопоставить dprof, интервалы framebuffer, время GPU и таймауты. При малом числе CPU-сэмплов исследовать ожидания и доставку событий, не выводить причину из низкого CPU. P0-R закрывать только после подтверждения управления пользователем.

**Статус исполнения этапа (21 декабря 2026) — ПК-часть выполнена, аппаратный прогон предстоит:**
- **P0-R (`final_build/start.bat`):** обновлён (`18 137` Б, UTF-8 без BOM, CRLF, SHA-256 `0E046FE7FAA24905F4FB5465FEE129B26E841ACB0B0513F3BB9DD5B378F29F28`): добавлен опциональный режим `P`/`p` (180 с, профиль `backboardd`, два дополнительных токена и один `loader_return_after=180`), сброс `PROFILE_UI` и `SESSION_SEC` при каждом входе в `:ASK_TIME`; режимы `Enter`, `0`, `180`, `600` и повтор после ошибки побайтово совпадают с прежним вводом. Проверено безопасным стендом подмножества меню (включая `P` → `Enter` и `P` → `0` в одном процессе) и изолированным `mkpayload.ps1` (XNUP OK: `Enter` `45 941 496` Б / cmdline `504` Б; `P` `45 941 544` Б / `547` Б; `0` `45 941 464` Б / `480` Б; `600` `45 941 496` Б / `504` Б; все `<1024` Б).
- **P0-5 и P0-12 (`tools/onyx_d27_report.py`, `tools/test_onyx_d27_report.py` и копии в `final_build/tools/`):** добавлены `fb_windows`, `fb_windows_summary`, счётчики `dprof_backboardd_lines`/`dprof_backboardd_samples` (без адресов и сырых строк) и `watchdog_events` (`namespace 10 code 0x8badf00d` с отдельным отказом `watchdog_events=N`). Обе копии синхронизированы (`2A21F42F…` и `095CCD96…`), пройдены `32/32` тестов и прогон 7 исторических логов (`--json --p0` возвращает `1`, утечек идентификаторов нет; `service_crashes` 29/4/28/22/5/63/0, `ui_signal_exits` 2/11/0/2/0/3/0, `watchdog_events` 1/0/0/0/0/0/20; на `22-12-44` 19 exit-подтверждённых watchdog, 26 SIGKILL, 26 окон FB, последние 6: 339 кадров / 30 211 мс, 243 паузы, единственная причина отказа `watchdog_events=20`).
- **P0-8 и P0-Repo:** четыре образа (`hakios-kernel` `0A696879…`, `root.apfs` `C49430C3…`, `system.apfs` `8B1AC0A7…`, `onyx-boot.img` `93D3F60B…`) и метка `%TEMP%\onyx-d27-last-system-apfs.stamp` (`4277018624:639334732858124212`) не изменялись; активных сессий нет; реальный `start.bat`, USB, fastboot и телефон не запускались. Резерв, итоги, патчи и `SHA256SUMS.txt` сохранены в `build/onyx-p0r-p05-p012-bab1e641-d01e-4de9-83f7-2bfa24a3cb8e`. Следующий шаг — аппаратный прогон пользователем: `final_build\start.bat` → латинская `P` → Enter (180 с).

### Завершённый этап · P0-1, P0-5 и P0-8 после 21-33-25

**Возобновление после PackOnly.** Исходники и тесты уже обновлены, сборка завершена. Продолжить с установки P0-8. Использовать только `build/onyx-ramfs-shared.hp7LOH/mach.development.bcm2837` (20 164 752 байта, SHA-256 `0A696879F4B6374FF95E016F11903A66895D5900A8DE9A44CC2ED8E317FB13B7`). Сверить SHA256SUMS, наличие строк `shared-cap` и `pages_in_use=%llu slab_pages=%u` в бинарнике и комплект из отчёта CI. Снимок до правок находится в `build/onyx-p0-shared-p05-b66515e6-e7f6-4358-98db-c50c00156550/before`. Сохранить его и дополнить архив результатами. Не перепутать before.kernel (D8A4E0A4) и резерв рабочего ядра (9C3A3CD6). Если активное ядро уже 0A696879, проверить установку и резерв, не заменять повторно. Прежние сверки исходников и KF перед компиляцией ниже относятся к началу этапа. Сборку и правки исходников не повторять. После установки обновить отчёт, очередь и сводку без изменения ссылки на plan.md и стадии 1.5.

**Границы текущей итерации.** Выполнить только этот раздел до заголовка «Завершённый этап … после 20-46-15». Из P0-8 использовать порядок резервирования и команды PackOnly. Старые этапы и команды сборки system не повторять. Рабочий каталог `D:\onyxios\darwin-27.2`. До правок проверить SHA-256 лога и четвёрки из [отчёта CI](P0-RESULTS.md), метку `4277018624:639334732858124212` и отсутствие активного сеанса. В новом каталоге build с GUID сохранить исходные версии трёх файлов ниже, обе копии инструментов из final_build, манифест и активное ядро 9C3A3CD6. После работы сохранить отдельные патчи этой итерации и SHA256SUMS. Сохранить все предыдущие резервы. Не делать reset/clean/pull/push, не использовать --discard.

#### P0-1 · различить ошибку второй попытки и исчерпание резерва

В `fs/ramfs/ramfs.c` (до правки `81384CE08E40FE7EFA35592F9BED8F2F78E88FCE26CE55F4E4CBE5160E9F9E68`) прошлый снимок срабатывает только при meta. На 13457 настоящий повторный kmem_alloc вернул 3. При исчерпании лимита 256 одновременных резервов ветка повторной попытки пропускается без записи. Суммарное shared-ok за сессию может быть больше 256. В 218,440977 с уже зарегистрирован corpse assetsd, первая запись shared-fail в 218,811685 с. Не приписывать первый SIGBUS более позднему событию.

1. После `static _Atomic uint64_t ramfs_retry_ok;` (284) добавить `static _Atomic uint64_t ramfs_cap_hits;`. В `ramfs_alloc_event` (344–363) сохранить атомарный инкремент и внешнюю проверку степени двойки. Заменить только условие ветки meta и её printf следующими блоками. Между ними оставить существующие четыре чтения под ramfs_slab_lock и unlock. Читать pages_in_use после unlock как отдельное приближённое значение.

```c
if (counter == &ramfs_meta_errors || counter == &ramfs_primary_errors ||
    counter == &ramfs_retry_errors || counter == &ramfs_retry_ok ||
    counter == &ramfs_cap_hits) {
```

```c
printf("ramfs: alloc kind=%s wait=%d kr=%d count=%llu slabs=%u room=%u shared=%u shared_peak=%u pages_in_use=%llu slab_pages=%u\n",
    why, (int)wait, (int)kr, (unsigned long long)n, slabs, room, shared, peak,
    (unsigned long long)os_atomic_load(&ramfs_pages_in_use, relaxed), RAMFS_SLAB_PAGES);
```

2. В `ramfs_page_alloc` после unlock в блоке kr == KERN_NO_SPACE у внешнего `if (slab->shared_retry)` (410–419) заменить его закрывающую скобку на

```c
} else {
    ramfs_alloc_event(&ramfs_cap_hits, "shared-cap", wait, kr);
}
```

Оставить внутреннюю пару shared-ok/shared-fail на месте. Проверить все вызовы расширенной ветки вне ramfs_slab_lock. shared-fail печатается перед ramfs_release_retry и включает собственный резерв. У shared-cap значение shared в снимке может успеть измениться. Запрещены printf под lock, сканирование таблицы, новые аллокации, изменения quota, wait, размера slab, KMA-флагов, лимита, освобождения, порядка блокировок и барьеров, ramfs_store/pageout, VM, MiniIOSurface, GPU и Wi-Fi. Не устанавливать прежнее ядро D8A4E0A4 отдельно.

3. В Ubuntu WSL от root выполнить блок ниже. До этой итерации KF совпадает с офлайн-кандидатом D8A4E0A4, активное ядро в final_build имеет другой SHA. При расхождении остановить замену и установить причину.

```bash
set -euo pipefail
cd /mnt/d/onyxios/darwin-27.2
export XNU_SRC=/root/xnu-12377-darwin27 XNUDEPS=/root/xnu-12377-hakios-deps THEOS=/root/theos
test -z "$(git -C "$XNU_SRC" status --porcelain)"
KF="$XNU_SRC/BUILD/obj/mach.development.bcm2837"
cmp "$KF" build/onyx-ramfs-meta.0NbYwF/mach.development.bcm2837
KOUT=$(mktemp -d "$PWD/build/onyx-ramfs-shared.XXXXXX")
echo "$KOUT"
cp -L "$KF" "$KOUT/before.kernel"
kernel/build.sh 2>&1 | tee "$KOUT/kernel.log"
test -s "$KF"
grep -aFq 'pages_in_use=%llu slab_pages=%u' "$KF"
grep -aFq 'shared-cap' "$KF"
if cmp -s "$KF" "$KOUT/before.kernel"; then exit 1; fi
cp -L "$KF" "$KOUT/mach.development.bcm2837"
(cd "$KOUT" && sha256sum before.kernel mach.development.bcm2837 kernel.log > SHA256SUMS)
```

Проверить сборочный журнал, отсутствие FAILED/fuzz, линковку Wi-Fi и соответствие собранного ramfs.c исходнику. Исключить посторонние правки в сборке.

#### P0-5 · подсчёт аварий без двойных записей

Исходные SHA-256 `tools/onyx_d27_report.py` и `tools/test_onyx_d27_report.py` должны совпадать с копиями final_build/tools (19D6AECD… и F6BD0F2A…). В первом файле добавить `"shared-cap"` в RAMFS_HARD_FAILURE_KINDS (75). Проверить RE_RAMFS_EVENT на суффикс нового формата. В parse_log_lines после цикла обработки строк непосредственно перед service_crashes (322) вставить

```python
    full_names = {}
    for key, sources in events.items():
        name, pid, sig = key
        if len(name) > 16 and "exec" in sources:
            full_names.setdefault((name[:16], pid, sig), []).append(key)
    for short_key, candidates in full_names.items():
        if len(candidates) == 1 and events.get(short_key) == {"hakios"}:
            events[candidates[0]].update(events.pop(short_key))
```

Сохранить PROC_ALIAS, фильтр сигналов, раздельную обработку UI, файлы и повторы kept, приватность JSON, strict и реальный swap5. Не считать swap 6 (#5) подтверждением swap 5. В test_onyx_d27_report.py добавить случаи ReportCrashServi[283] с более длинным exec в обоих порядках, повтором и проверкой двух sources, неоднозначное продолжение, разные PID/сигналы, другой префикс, короткое имя с собственным exec, независимые журналы, shared-cap с суффиксом как строгий отказ и shared-ok без отказа. Исходные ожидания тестов не ослаблять.

```powershell
python -B -m unittest discover -s tools -p test_onyx_d27_report.py
if ($LASTEXITCODE -ne 0) { throw 'report tests' }
$logs = Get-ChildItem -LiteralPath .\final_build\logs -Filter 'session-*.txt' | Sort-Object Name
foreach ($log in $logs) {
    $out = python -B .\tools\onyx_d27_report.py --json --p0 $log.FullName
    if ($LASTEXITCODE -ne 1 -or ($out -match 'wifi_mac=|identity=')) { throw $log.Name }
    $out | ConvertFrom-Json | Out-Null
}
```

Сверить по каждому из шести логов в хронологическом порядке strict_ok=False, service_crashes 29/4/28/22/5/63, ui_signal_exits 2/11/0/2/0/3. Для CI сохранить ramfs_failures_min=4096, shared-fail=4096, sqlite_full, missing_swap5. Синхронизировать оба файла в final_build/tools, сверить SHA, повторить тесты и прогон с путями final_build/tools.

#### P0-8 · установка диагностики на CI

Выполнить блок PowerShell «Команды на ПК» из P0-8 с `$k` равным точному пути нового KOUT/mach.development.bcm2837 и `$r` равным `.\final_build\root.apfs`. Обязательны test-onyx-d27-pack.ps1 и boot-onyx-d27.ps1 с -PackOnly. Сверить размеры, SHA и резерв 9C3A3CD6. Повторно исключить активный сеанс. Подготовить рядом, сверить и атомарно заменить через [IO.File]::Replace только hakios-kernel и BUILD-INFO.txt с датой, путём сборки, путём отката, перечнем шести прошлых логов и хешами четвёрки. При ошибке восстановить прежние файлы. Сверить активный комплект после установки. Не трогать system CI, root R1, boot, BAT и stamp. SKIP ожидаем при сохранившемся CI. Не запускать устройство, USB, fastboot или BAT. Обновить сводку, очередь и результаты с путями и хешами, явно разделить ПК-проверку и предстоящий запуск.

Следующий запуск выполняет пользователь из штатного fastboot через final_build/start.bat, Enter, 180 с, по возможности повторяет действия из 21-33-25. Сравнить хронологию первого SIGBUS, primary, shared-ok, shared-cap, shared-fail, meta и отказов IOSurface. При shared-cap исследовать удержание резервов, при shared-fail с kr=3 и свободных резервах проверять доступность диапазонов kmem_alloc. При отсутствии событий оценить полноту журнала и повторяемость нагрузки. Для закрытия P0-1 нужны прогоны без отказов RAMFS и ENOSPC при сопоставимой нагрузке. Диагностическое ядро само по себе задачу не закрывает.

**Статус исполнения этапа (21 декабря 2026) — ПК-часть выполнена, аппаратный прогон предстоит:**
- **P0-1 (сборка и бинарная сверка):** подтверждён кандидат `build/onyx-ramfs-shared.hp7LOH/mach.development.bcm2837` (`20 164 752` Б, SHA-256 `0A696879F4B6374FF95E016F11903A66895D5900A8DE9A44CC2ED8E317FB13B7`), `SHA256SUMS` совпал (`before.kernel` `D8A4E0A4…`, `kernel.log` `5DFF5C6C…`), локально через `python -B` подтверждены строки `shared-cap`, `pages_in_use=%llu slab_pages=%u`, `shared_peak=%u` (по 1 вхождению).
- **P0-5 (отчёт и тесты):** `tools/onyx_d27_report.py` (`E699BE14…`) и `tools/test_onyx_d27_report.py` (`6C998288…`) побайтово совпадают с `final_build/tools/`, пройдены `25/25` тестов и прогон 6 исторических логов.
- **P0-8 (установка и проверка комплекта):** активные сессии отсутствовали; пройдены `test-onyx-d27-pack.ps1` (`ALL PACK-ONLY TESTS PASSED`) и `boot-onyx-d27.ps1 -PackOnly` до и после замены (`45 941 496` Б, SHA-256 `670A4CDA…` на кандидате и `93D8E6C8…` на установленном комплекте). Атомарно через `[IO.File]::Replace` заменены только `final_build\hakios-kernel` (`0A696879…`) и `final_build\BUILD-INFO.txt` (`9 239` Б, `BEFD65BD…`); `root.apfs` (`C49430C3…`), `system.apfs` (`8B1AC0A7…`), `onyx-boot.img` (`93D3F60B…`), `start.bat` и метка `%TEMP%\onyx-d27-last-system-apfs.stamp` (`4277018624:639334732858124212`) не изменялись. Резерв отката прежнего ядра `9C3A3CD6…` и манифеста `6B3808C5…` сохранён в `build/onyx-before-kernel-76c97f3f-d7ae-4eed-be05-51faa27172d4`.
- **P0-Repo (архив):** каталог `build/onyx-p0-shared-p05-b66515e6-e7f6-4358-98db-c50c00156550` дополнен `after/`, патчами итерации `patches/` и `SHA256SUMS.txt` с сохранением `before/`. BAT, fastboot, USB и устройство не запускались.

### Завершённый этап · P0-9, P0-8 и офлайн-диагностика P0-1 после 20-46-15

1. Рабочая папка `D:\onyxios\darwin-27.2`. До правок сохранить точные копии уже изменённых `darwin/tools/mkimage26.py` (SHA-256 `421437A4AFBAA9A45BBCC5AB8C249C092CA8B7123C2761F97FCF07EF581DCF94`) и `fs/ramfs/ramfs.c` (`247421447ACC5DF6414DB9D1CF8C1C81CBC4E0C8ECE730F9626478ACFAF2ADC2`) в новом каталоге build, в конце добавить туда изменения только этой итерации и SHA. Сверить с [отчётом](P0-RESULTS.md) лог, четыре файла и метку RB+SA. Никаких изменений платы, загрузчика, root, Wi-Fi, GPU, параметров питания, тестов или анализатора.
2. Реализовать профиль `rb-sa-ci` строго по P0-9. Не затрагивать существующие профили. Проверить отказы до rmtree для другой платы, --min, --metal, без --prune и неизвестного имени с маркером в одноразовом WORK. В Ubuntu root использовать блок «Команды сборки system» с новыми W/OUT, umask 022, unset METAL. Строку сверки R1 и вызов `build_system control ''` **в этом опыте заменить** так

```bash
echo "8d2ea8808ac5e1ba8d7a6c5dee5a32de928b2994e0c70f93b4ebcce4cf7db5e2  final_build/system.apfs" | sha256sum -c -
BASE=/root/onyx-system-p0.yFIb9n/rb-sa
test -d "$BASE"
# после определения build_system
build_system rb-sa-ci rb-sa-ci
diff -qr --no-dereference "$BASE" "$W/rb-sa-ci" > "$OUT/ci.diff" || test "$?" -eq 1
cat "$OUT/ci.diff"
for f in ci_{stdlib,filters,raw}{,_stitchable}.metallib; do
    rel=System/Library/Frameworks/CoreImage.framework/$f
    cmp "$IOS/rootfs/$rel" "$W/rb-sa-ci/$rel"
    7z x -so "$OUT/rb-sa-ci.apfs" "$rel" | cmp - "$W/rb-sa-ci/$rel"
done
```

3. Сравнить типы, режимы, цели ссылок и содержимое с BASE, а также пути, размеры и режимы двух списков 7z (-slt), исходный список `build/onyx-system-p0.w8MDiq/rb-sa-list.txt`. Только шесть новых файлов суммой 10 826 573 байта до упаковки и изменение значения HakiosImageID. Проверить размер APFS ≤ 4294967295. Если BASE пропал или изменён — заново собрать контроль rb-sa и доказать соответствие исходному APFS. Никаких иных изменений. Не трогать hard links. Не расширять список библиотек без нового лога.
4. Установить по P0-8 исключительно проверенный CI в `final_build/system.apfs` с манифестом и новым резервом RB+SA. Сохранить прежние резервы, выполнить обе проверки PackOnly с активным ядром, исключить активный сеанс, проверить SHA и размеры всех четырёх файлов, резерв RB+SA и отличие от stamp `4274270208:639334680387588977`. Метку не менять. Указать в BUILD-INFO и отчёте путь отката и список с 20-46-15. Подтвердить установку в сводке и очереди. Не запускать BAT/USB/телефон.
5. Отдельно выполнить подготовку диагностического ядра P0-1 ниже. Результат — локальный кандидат в build, не для первого прогона CI. Даже при недоступности сборки ядра завершить независимую проверку и установку CI. Не переносить изменения ядра в активный комплект. Следующий эксперимент с ядром только после лога CI при неизменном system.

**Статус исполнения этапа (21 декабря 2026) — ПК-часть выполнена:**
- Шаг 1: исходные копии `mkimage26.py` (`421437A4…`), `ramfs.c` (`24742144…`), итоговые версии, патчи и `SHA256SUMS.txt` сохранены в `build/onyx-p0-ci-meta-changes-967f5355-b82c-4b06-b87a-154b080a27b9`. Сверены RB+SA, лог `20-46-15` (`C099D6FD…`) и метка `4274270208:639334680387588977`.
- Шаги 2–3: реализован `rb-sa-ci` в `darwin/tools/mkimage26.py`, пройдены 5/5 проверок отказа до `rmtree`. Собран `build/onyx-system-p0.2Zigvw/rb-sa-ci.apfs` (`W=/root/onyx-system-p0.L3zir4`, `4 277 018 624` Б, запас `17 948 671` Б, SHA-256 `8B1AC0A7…`, `7z t` OK, `System/Library` `0755`/`drwxr-xr-x`). Дельта против `rb-sa`: ровно 6 `ci_*.metallib` (`10 826 573` Б, `0644`, сверены `cmp` и `7z x -so`) + `HakiosImageID` (`89 122` → `89 128`, 0 удалений и изменений метаданных).
- Шаг 4: пройдены `test-onyx-d27-pack.ps1` и `boot-onyx-d27.ps1 -PackOnly` (`45 941 400` Б, `4CEF0F78…`). Атомарно установлены только `final_build\system.apfs` (`8B1AC0A7…`) и `BUILD-INFO.txt` (`6B3808C5…`) с резервом RB+SA в `build/onyx-before-system-bac7b833-62ab-48dd-80a8-2f7e01ee7523`; активные ядро/root/boot и stamp не изменены (новая метка `4277018624:639334732858124212` отлична от сохранённой).
- Шаг 5: в `fs/ramfs/ramfs.c` добавлена диагностика `ramfs_shared_peak` и снимок `slabs`/`room`/`shared`/`shared_peak` для `meta`. Собрано офлайн-ядро `build/onyx-ramfs-meta.0NbYwF/mach.development.bcm2837` (`20 164 680` Б, `D8A4E0A4…`, Wi-Fi влинкован, `shared_peak=%u` подтверждён, пройдены оба PackOnly: `45 941 432` Б / `E60F0E1D…`). В `final_build\` не установлено. BAT/USB/устройство не запускались.

### Завершённый этап · P0-7 и P0-8 после 20-15-56

1. **Выполнено (21 декабря 2026).** Из корня Darwin пройдены `test-onyx-d27-pack.ps1` (ALL PACK-ONLY TESTS PASSED) и `boot-onyx-d27.ps1 -PackOnly` (`45 941 400` Б, SHA-256 `0C469D3F…`, код `0`, временный файл удалён). Активных сессий нет. Сверены SHA-256 журнала `20-15-56` (`163845E6…`), прежнего RB (`0AF07E10…`), трёх неизменных файлов и источника `build/onyx-system-p0.w8MDiq/rb-sa.apfs` (`4 274 270 208` Б, `8D2EA880…`). Устройство, fastboot, BAT, USB и stamp не запускались и не изменялись.
2. **Выполнено (21 декабря 2026).** По P0-8 атомарно заменены только `final_build\system.apfs` (RB+SA `8D2EA880…`) и `final_build\BUILD-INFO.txt` с уникальным резервом RB в `build/onyx-before-system-61441953-ecbf-4102-9ba2-277c1fecf586` (`system.apfs` `0AF07E10…`, `BUILD-INFO.txt` `90BE2204…`). Прежний резерв R1 (`build/onyx-before-system-22d310b3-c8e8-4885-82b0-21722e23d28e`) и контрольные деревья сохранены. Проверены размеры и SHA-256 всех четырёх активных файлов, резерва RB и отличие новой метки (`4274270208:639334680387588977`) от прежней (`4273373184:639334673142575819`). Манифест, отчёт и статусы плана обновлены. Исходники и тесты не изменялись.
3. **Выполнено.** Вложение 20-46-15 побайтно совпало с локальным журналом. `--p0` вернул 1 из-за CoreImage и RAMFS. В 6363 есть safetyalertsd[231], прежнего nil и признаков аварийного перезапуска нет.

### P0-1 · отдельное диагностическое ядро для следующего сравнения

В RB+SA на 6381–6382 повторился отказ до kmem_alloc. Диагностика сохраняет существующую частоту печати и имя события. В `fs/ramfs/ramfs.c:276` после объявления ramfs_shared_retries добавить `static uint32_t ramfs_shared_peak;`. В ramfs_page_alloc на 390 сразу после инкремента внутри захваченного ramfs_slab_lock добавить

```c
if (ramfs_shared_retries > ramfs_shared_peak) {
    ramfs_shared_peak = ramfs_shared_retries;
}
```

В ramfs_alloc_event:343–350 внутри имеющейся проверки степени двойки **до** прежнего printf добавить ветку ниже. Сохранить общий os_atomic_inc ровно один раз и все прочие события как есть. Вызов для meta на 378 уже вне ramfs_slab_lock. Это снимок на обработке отказа, не гарантия одновременности с kalloc_type.

```c
if (counter == &ramfs_meta_errors) {
    uint32_t slabs, room, shared, peak;
    lck_mtx_lock(&ramfs_slab_lock);
    slabs = ramfs_nslabs;
    room = ramfs_slabs_room;
    shared = ramfs_shared_retries;
    peak = ramfs_shared_peak;
    lck_mtx_unlock(&ramfs_slab_lock);
    printf("ramfs: alloc kind=%s wait=%d kr=%d count=%llu slabs=%u room=%u shared=%u shared_peak=%u\n",
        why, (int)wait, (int)kr, (unsigned long long)n, slabs, room, shared, peak);
    return;
}
```

Сборка Ubuntu только в чистом подготовленном XNU, без --discard. Проверить исходный SHA ядра 9C3A3CD6… и наличие резервного исходного ядра в build. Сохранить отдельный OUT. Не трогать основной репозиторий Git и сторонние изменения. Если XNU с чужими правками, использовать отдельную чистую копию. Сначала сохранить предыдущее ядро. Запретить выдачу старого результата за новый.

```bash
set -euo pipefail
cd /mnt/d/onyxios/darwin-27.2
export XNU_SRC=/root/xnu-12377-darwin27 XNUDEPS=/root/xnu-12377-hakios-deps THEOS=/root/theos
test -z "$(git -C "$XNU_SRC" status --porcelain)"
KOUT=$(mktemp -d "$PWD/build/onyx-ramfs-meta.XXXXXX")
KF="$XNU_SRC/BUILD/obj/mach.development.bcm2837"
cmp "$KF" final_build/hakios-kernel
cp -L "$KF" "$KOUT/before.kernel"
kernel/build.sh 2>&1 | tee "$KOUT/kernel.log"
test -s "$KF"
grep -aFq 'shared_peak=%u' "$KF"
if cmp -s "$KF" "$KOUT/before.kernel"; then exit 1; fi
cp -L "$KF" "$KOUT/mach.development.bcm2837"
sha256sum "$KOUT/"{before.kernel,mach.development.bcm2837} | tee "$KOUT/SHA256SUMS"
```

Проверить сборочный лог, наличие Wi-Fi, изменение именно ramfs.c в собранном дереве, повторить обе команды PackOnly по P0-8 с отдельным абсолютным путём к новому ядру и root R1. Убедиться, что активное ядро всё ещё 9C3A3CD6… и метка не изменена. В отчёте разделять готовность диагностики и исправление отказа.

Строки 8076–8077. В `fs/ramfs/ramfs.c:2593,2634–2636` ramfs_pageout под rm_lock вызывает ramfs_page_alloc(false). Строки 364–380 показывают отказ kalloc_type(struct ramfs_slab, Z_NOWAIT | Z_ZERO) до попытки kmem_alloc. На 955,982–992 ramfs_store возвращает ENOSPC из-за отсутствия spare. При commit ветка ошибки на 2647–2655 оставляет страницы dirty для повтора. Счётчик shared-ok=1024 накопительный, увеличение предела не исправляет отказ meta. При повторении в RB+SA для отдельного диагностического ядра снять под ramfs_slab_lock одновременные ramfs_nslabs, ramfs_slabs_room, ramfs_shared_retries и максимум последнего после инкремента на 390. В ветке slab == NULL получить снимок под тем же lock, вывести после unlock с прежними kind, wait, kr. Сопоставить с inode, offset и quota из ramfs_store. Не брать rm_lock из-под ramfs_slab_lock, не менять семантику Z_NOWAIT, не ждать память в pageout. Проверка — 0 meta/table/shared-fail/ENOSPC при той же нагрузке и длинном прогоне.

## P0-9 · CoreImage у iconservicesagent

Открыт. Лог 20-15-56, 5445–5451, 5532–5538, 5575–5581, 6277–6283. Перед каждым SIGSEGV не загрузились шесть библиотек, PC/LR в CoreImage. Файлы присутствуют в rootfs 24B119, в списках rb и rb-sa их нет. Это другая сигнатура, шаг с IconRendering для повторного SIGABRT не применять. При повторении на RB+SA собрать отдельный `rb-sa-ci`. Менять только `darwin/tools/mkimage26.py`. На 118–130 после ONYX_SA_REQUIRED добавить

```python
ONYX_CI = tuple('System/Library/Frameworks/CoreImage.framework/' + name + suffix + '.metallib'
                for name in ('ci_stdlib', 'ci_filters', 'ci_raw')
                for suffix in ('', '_stitchable'))
```

В onyx_profile:132 добавить точное имя в разрешённый кортеж. В selection:272 после ONYX_RB добавить `if profile == 'rb-sa-ci': kept_files.update(ONYX_CI)`. В 294 и 557 заменить обе проверки `profile == 'rb-sa'` на `profile in ('rb-sa', 'rb-sa-ci')`. Перед 558 добавить `if profile == 'rb-sa-ci': required.extend(ONYX_CI)`. Для следующего отдельного W/OUT использовать рецепт ниже с `umask 022`, для исходной сверки R1 подставить резерв R1 вместо активного system, затем `build_system rb-sa-ci rb-sa-ci`. Сверить с rb-sa, допустимы только эти шесть файлов и ID. Проверить размер, режимы, SHA, 7z t и побайтовое равенство с WORK. Приёмка — повторить прежние действия, доказать работу службы без шести ошибок и без SIGSEGV. Не добавлять полный METAL_FILES.

## P0-10 · NanoUniverse у AegirPoster

Открыт. Лог 4513, 4670, 4789, 5069–5070, 5132, 5212, стеки 7960–8050. На PID 356 явный assert pipelineState != nil в NUNICalliopeResourceManager.m:919. В остальных пяти совпадает начало стека. В rootfs имеются `System/Library/PrivateFrameworks/NanoUniverse.framework/{default,NUNICalliopeShadersCompanion}.metallib`, в rb и rb-sa их нет. Проверить отдельно от P0-9 после подтверждения воспроизведения. В тех же четырёх точках mkimage26.py разрешить `rb-sa-nu`, включить SA и только эти два пути через kept_files.update и required.extend. Выполнить `build_system rb-sa-nu rb-sa-nu` и сравнить с rb-sa. Не объединять CI и NU в первом опыте. При сохранении assert установить конкретную ошибку создания pipeline до расширения состава. Не глушить assert, не исключать процесс из Metal. Закрывать после повторного успешного открытия астрономических обоев без abort.

## P0-11 · задержка выключения Wi-Fi и повторный старт UI

Открыт. В 6305–6310 и 8210–8214 по таймеру завершился GPU, затем 8287 → 8379–8381 QMI mode=4 → -60 за 10,001046 с. В этом окне 6363, 6391, 6410, 6553, 6664 показывают выход и новый запуск UI. `drivers/board/adreno_a8xx.c:2658–2678` hakios_a8xx_gpu_stop сообщает об окончании работы без ожидания. `drivers/board/wifi.c:4105–4137` hakios_wifi_stop вызывает dsp_shutdown, на 1689–1710 hakios_lx_stop идёт до dsp_ask_to_stop и SCM_PAS_SHUTDOWN. Пока не установлен источник SIGTERM. В следующем логе сравнить с R1 и RB отдельно интервалы до и после expired. 

```powershell
rg -an 'loader_return_after expired|GMU accepted slumber|QMI TX WLAN_MODE.*mode=4|qmi failed|radio is off|exec: (backboardd|SpringBoard)\[|SIGKILL to SpringBoard|opened by (backboardd|SpringBoard)\[|END OF LOG' $log
```

Если повторится, в отдельной диагностике записать время до и после hakios_lx_stop, hakios_wlfw_stop, link_stop и dsp_ask_to_stop, сохранив их порядок. Не изменять dsp_lock, ожидания, IRQ, SCM и правила сигналов. Сохранить строгий отказ при UI-выходе после таймера. Критерий — повторяемый возврат с подтверждением DSP без -60, смены PID и задержки в 10 с.

## Что подтвердил R1

[08-03-55](final_build/logs/session-2026-12-21_08-03-55.txt) побайтно совпадает с вложением по SHA-256 `C3FD1A7921174560FBA30CCBB729F034EBCDD414F8141771A5028293B060CCED`. Строки по `rg -an` от 1, в файлах встречаются NUL. Строки 2–4 дают размеры 0x133b028 / 0x1895000, строка 14 — ожидаемые параметры. Хеши образов сверять на ПК, в логе их нет.

| Прогон | Интервал по tl | Выходы backboardd / SpringBoard | SIGABRT iconservicesagent / WidgetRenderer_Default / safetyalertsd | RAMFS |
|---|---:|---:|---:|---|
| [20 декабря 21-55-53](final_build/logs/session-2026-12-20_21-55-53.txt) · старые ядро и root | 179,45 с | 1 / 1 | 10 / 8 / 11 | минимум 64 отказа |
| [21 декабря 07-30-32](final_build/logs/session-2026-12-21_07-30-32.txt) · новое ядро, root v2 | 57,37 с, live | 6 / 5 | 0 / 0 / 0 в снимке, ещё 3 replicatord и 1 pivtoken | итог неизвестен |
| 21 декабря 08-03-55 · новое ядро, root R1 | 179,577 с | 0 / 0 | 11 / 5 / 12 | primary и shared-ok до 32, жёстких отказов не видно |

* Строки 529 и 5872 дают 111879281 и 291456421 мкс. Таймер истёк на 5879, GMU принял slumber на 5884, финальный буфер с 6606, END OF LOG на 7544. До swap 5 на 6801 от первой отметки tl прошло около 45,14 с. Это не время готовности рабочего стола.
* На 1431 Adreno 825 у backboardd[34]. В 24 отчётах вывода нет пропусков flush за 25 мс и underrun. Эти счётчики не доказывают плавность. NT38771 THP активен на 1328, на 5107 и 7444 видны два нажатия питания. Wi-Fi radio up на 1379, перед остановкой на 7536 сеть не подключена. Успешная разблокировка, жесты и передача данных требуют наблюдения.
* На 528 указаны trip/clear/critical 70/62/95 °C. Пик 82,1 °C на 2850–2851, повтор в буфере на 7049. Ограничение дошло до 7/17 на 7273. Строка 5872 даёт 65,6 °C. Не поднимать пороги, не форсировать частоты. Источники — `drivers/board/thermal.c:189–196,313–331,430–481`.
* Каждую из 28 аварий подтверждают три записи с тем же PID — `hakios: crash`, `exec: … ends by signal 6` и `userabort:`. Секции kept lines на 5156 и 5969 повторяют события. Названия из crash обрезаны до 16 символов. Суммирование записей завышает число аварий.
* Сравнение R1 с 07-30-32 указывает на состав root v2. Одновременно в нём менялись Metal, SpringBoard и inject.conf. Причина SIGTERM и виновность конкретного моста пока не установлены. Те же три службы падали ещё до нового ядра. Сначала устранить общий дефект состава system.

## P0-Repo · сначала сохранить воспроизводимый исходный набор

Работать в `D:\onyxios\darwin-27.2`. Проверено 21 декабря через локальный Git, `ls-remote` и GitHub Compare. Граф D-onyxios исключает darwin-27.2, поэтому доказательства здесь основаны на прямом чтении кода, журналов и APFS.

| Репозиторий | Ревизия и решение |
|---|---|
| [oosexgang/hakios-xnu-kernel](https://github.com/oosexgang/hakios-xnu-kernel/tree/e72c3edd61e1fde30a1588fabdfb6c00b97b861e) | Локальные common и origin/common на `e72c3edd61e1fde30a1588fabdfb6c00b97b861e`. Клон shallow, изменения onyx есть только в рабочем дереве |
| [Сравнение с удалённой common](https://github.com/oosexgang/hakios-xnu-kernel/compare/e72c3edd61e1fde30a1588fabdfb6c00b97b861e...af2c28996adea7dabcc63fe323a8170e1e8b9dd3) | На момент сверки `af2c28996adea7dabcc63fe323a8170e1e8b9dd3`, впереди на 304 коммита, включая переход на Arcturus. `git status` сравнивает с локальной ссылкой. Не выполнять pull, reset, clean или массовый cherry-pick |
| [melvincarroz/ios-hyper](https://github.com/melvincarroz/ios-hyper/tree/ec316f367f19c0412345dbe3146f029ed894eba1) | main `ec316f367f19c0412345dbe3146f029ed894eba1`. Источник отдельных изменений P0-2…4. Xiaomi 17 Pro Max имеет иную платформу. Не переносить Peach/WCN7850, UFS, разметку и режим восьми ядер |

Перед правками записать результаты в локальный отчёт. Команды PowerShell из корня Darwin 27.2

```powershell
git rev-parse --show-toplevel
git rev-parse HEAD origin/common
git rev-parse --is-shallow-repository
git ls-remote origin refs/heads/common
git ls-remote https://github.com/melvincarroz/ios-hyper.git refs/heads/main
git status --short --branch --untracked-files=normal
git diff --stat HEAD -- drivers fs kernel darwin tools components/metal/plugin/plugin
git check-ignore -v arch/arm64/boot/dts/onyx/board.dts arch/arm64/boot/dts/onyx/soc.dtsi build/system27-prune.apfs final_build/start.bat
Get-FileHash arch/arm64/boot/dts/onyx/board.dts,arch/arm64/boot/dts/onyx/soc.dtsi
Get-FileHash final_build/hakios-kernel,final_build/root.apfs,final_build/system.apfs,final_build/onyx-boot.img
```

1. Разделить существующий порт, новые изменения P0 и посторонние правки. Сохранить локально проверенный список путей и `git diff --binary HEAD -- <явные пути>` через вывод Git `--output=<файл>`, отдельно скопировать только нужные untracked-исходники. Восстановить в отдельной локальной проверочной копии. Один HEAD или один diff не воспроизводит R1. Не индексировать всё дерево командой `git add -A`. Не делать push и не открывать PR в рамках этого плана.
2. Обязательная ревизия untracked — `drivers/board/adreno_a8xx.{c,h}`, `drivers/board/nt38771.c`, `drivers/iokit/MiniAppleCredentialManager.cpp`, `boot-onyx-d27.ps1`, тесты, анализатор, livelog и скрипты кандидатов. Проверить зависимости `drivers/board/Kconfig:204–221`, `kernel/patches/0001-build.patch:103`, `tools/boards.py:28–31,194,219,241` и `kernel/build.sh:65–72`. Не включать изменения тестовых fixtures без разбора.
3. `.gitignore:20,26,56` исключает build, пакет устройства и final_build. Для onyx сохранить отдельно исходный пакет платы, его источник и SHA-256. `board.dts` — `A829DD99C090229AEEA25E852F7148D920DB053B0F2D7DD84DD9FF079C59083F`, `soc.dtsi` — `E7F987835B59805F242C74EC6C52CE41D5906A3EB2A9AF44CE0EE77541A2C20C`. В `board.dts:10–11` комментарий WCN7750 расходится с `wifi-wcn6750`. Не менять выбор драйвера по комментарию. Образы, прошивки, ключи, сетевые настройки, логи с идентификаторами и дампы в Git не добавлять.
4. После стабилизации зафиксировать проверяемую версию исходников отдельными локальными коммитами по назначению при оформлении работы в Git. Записать SHA коммитов, версию пакета платы и хеши четырёх файлов в манифест сборки. Обновление до Arcturus оценивать в отдельной ветке с тем же набором проверок.

## P0-5 · не пропускать аварии служб

**Файлы** — `tools/onyx_d27_report.py:17–50,53–105,158–181,181–280,288–344` и `tools/test_onyx_d27_report.py:30–198`. Текущий parse_log_lines сохраняет только crash двух UI-процессов, evaluate_strict игнорирует остальные. Сохранить старые поля, смысл `None` у RAMFS и совместимость обычного CLI. Добавить проверку аварий служб даже в обычный `--strict`. Условия именно для профиля onyx вынести в новый флаг `--p0`, подразумевающий strict.

После RE_UI_EXIT добавить

```python
PROC_ALIAS = {"iconservicesagen": "iconservicesagent",
              "WidgetRenderer_D": "WidgetRenderer_Default"}
RE_EVENT = re.compile(
    r"(?:hakios:\s+crash\s+|exec:\s+|userabort:\s+)"
    r"(?P<proc>[\w.+-]+)\[(?P<pid>\d+)\]\s+"
    r"(?:(?:ends by )?signal\s+(?P<sig>\d+)\b|(?P<abort>aborts)\b)"
)
RE_TL = re.compile(r"tl: h at (\d+) hottest (\d+)\b")
RE_REJECT = re.compile(r"HakiosGPU: a submission of (\d+) command buffers in (\d+) buffers: not taken")
```

В parse_log_lines до цикла создать `events = {}`, `samples = {}` и `rejections = set()`. В цикле перед m_exit добавить

```python
        for match in RE_EVENT.finditer(line):
            name = match["proc"]
            name = PROC_ALIAS.get(name, name)
            sig = 6 if match["abort"] else int(match["sig"])
            pid = int(match["pid"])
            origin = match.group(0).split(":", 1)[0]
            if name in ("SpringBoard", "backboardd"):
                continue  # UI handled separately below
            if origin == "exec" and sig not in (4, 5, 6, 7, 8, 10, 11, 12):
                continue
            events.setdefault((name, pid, sig), set()).add(origin)
        for t, temp in RE_TL.findall(line):
            samples[int(t)] = int(temp)
        for cmds, bos in RE_REJECT.findall(line):
            rejections.add((int(cmds), int(bos)))
```

* Отдельно сохранять одиночный `userabort:` UI как отказ, если для того же PID нет crash или exit. Для существующего `RE_UI_EXIT` убрать левую границу `\b` перед `exec:` и заменить search на finditer с сохранением ui_seen. Печатать имена целиком. В 7227 префикс userabort склеен с предыдущим сообщением. Не привязывать шаблоны к началу строки. Повторы с одним ключом объединять только в пределах файла. Сопоставлять по PID, имени и сигналу, без PC и времени. Выход виджета по SIGKILL от runningboardd учитывать отдельно от SIGABRT.
* После цикла сформировать `service_crashes = [dict(process=n, pid=p, signal=s, sources=sorted(v)) for (n,p,s),v in sorted(events.items())]`. Передать в evaluate_strict и JSON, добавить `if service_crashes: reasons.append(f"service_crashes={len(service_crashes)}")`. В format_text печатать число уникальных событий по службам, PID и сигнал. Для повторов идентичного размера заявки выводить уникальные пары cmds/bos, без предположения о числе отказов. Ввести причину `gpu_submit_rejected` при непустом rejections.
* `--p0` добавить через `parser.add_argument("--p0", action="store_true")`. После создания records, до печати, для каждого файла дополнить причины, заново вычислить strict_ok. Условие кода 1 — `(args.strict or args.p0) and any(not rec["strict_ok"] for rec in records)`. Требовать один запуск, timer_sec ≥ 180, основной лог и финальный буфер, expired раньше END, отсутствие live-маркера, panic, критических ошибок GPU, отказов памяти и UI. Проверять `max(samples)-min(samples) >= (timer_sec-3)*1_000_000` только при наличии таймера и минимум двух разных отсчётов. Допуск 3 с предложен для секундного опроса. Не смешивать разные сессии для получения PASS. Если в начале два заголовка KERNEL LOG, это нормально, считать начала по `== XNULOADER run (usb) ==`.
* Отдельные признаки профиля — `GMU accepted slumber`, `onyx-touch: live THP`, `flip_buffers == 3`, параметры `cpus=7 bootcpu=1 thermal=2 fb_hz=60` из cmdline. Проверять токены целиком. В JSON добавить интервал, пик из tl в десятых долях, максимум thermal, две исходные величины flush/underrun, факт присоединения Wi-Fi, счётчик питания. Ненулевые flush timeout или underrun, достижение critical из строки thermal, `render-loss`, `gpu-submit-reject` блокируют допуск. Недостаток данных помечать отдельно. Вывод radio up считать только инициализацией. Не считать интервал между первой и последней записью доказательством работы сенсора.
* Тесты добавить к существующим девяти. Синтетически воспроизвести три источника одного PID и повторы kept lines, одинаковый PID в двух файлах, обрезанные имена, другой сигнал, userabort без exec, префикс `lo0userabort:`, одиночный SIGKILL расширения, отказ 135/671, NUL, обрыв, неправильный порядок маркеров и полный чистый профиль. Старый VALID_LOG на 120 секунд проходит обычный strict и отклоняется в p0. Не коммитить журналы с телефона.

```powershell
Set-Location D:\onyxios\darwin-27.2
python -B -m unittest discover -s tools -p test_onyx_d27_report.py -v
if ($LASTEXITCODE -ne 0) { throw 'report tests' }
$logs = @('2026-12-20_21-55-53','2026-12-21_07-30-32','2026-12-21_08-03-55') |
    ForEach-Object { "final_build/logs/session-$_.txt" }
python -B tools/onyx_d27_report.py --json --p0 $logs
if ($LASTEXITCODE -ne 1) { throw 'Expected historic failures' }
```

Проверить **все три** strict_ok отдельно. У 21-55-53 ожидаются 29 аварий служб, 2 выхода UI, RAMFS 64 и 135/671. У 07-30-32 — 4 аварии служб, 11 выходов UI и live. У R1 — 28 аварий служб, 0 выходов UI, live=False, 180 разных отсчётов tl. Для проверенной версии обновить обе копии Python в `final_build/tools`, сверить SHA и обновить раздел инструментов в BUILD-INFO. Проверить тесты также с `-s final_build/tools`. Изменения инструмента сами по себе не закрывают P0.

## P0-6 и P0-7 · вернуть недостающие ресурсы в system.apfs

### Причины и точные места

**RenderBox.** В строках 2784–2785 и 3675–3676 сразу после создания Metal device падают два разных клиента. У всех 16 PID есть строка Adreno. По `userabort` (7022, 7159 и далее) при slide `0x17648000` пять адресов после libc дают `0x1b3c04700, 0x1b3c2ba90, 0x1b3adc210, 0x1b3adc350, 0x1b3ada85c`. Все попадают в интервал RenderBox по таблице images локального dyld cache от `0x1b3abc000` до начала следующего image `0x1b3c4d000`. Основной файл cache в APFS совпал с dyld-strip. Это привязка к framework, без утверждения о точном имени функции.

В `darwin/tools/mkimage26.py:109–117,235–251,273–276` уже есть [исправление RenderBox из репозитория](https://github.com/oosexgang/hakios-xnu-kernel/commit/f2239aa185f77b8c1558943d0515393366a30fc4) и [набор MPS](https://github.com/oosexgang/hakios-xnu-kernel/commit/842e051af28f44f23e8d51ae3d0fccd6c4afe2a9). Для RAM-образа переменная окружения `METAL=1` включает пять файлов METAL_FILES. Аргумент `--metal` на 511 выбирает расширенное содержимое flash и снимает ограничение RAM на 622–627. Не применять его. Даже `METAL=0` как непустая строка истинно на 250. В текущем system отсутствуют обе библиотеки RenderBox, три MPS и обе библиотеки IconRendering, QuartzCore/default.metallib присутствует. Наличие `metal=1` при загрузке не меняет содержимое APFS.

**safetyalertsd.** 12 исключений с `attempt to insert nil object from objects[0]`. Сопоставить строки 2981–2985, 2983 с 7098 по стеку, последний PID 411 на 6604 и 7540. `darwin/tools/select-system.py:50,57,147–172` исключает UserNotifications и metallib. В `mkimage26.py:134–160` описан именно этот сбой и выбор пакета только для flash. В исходном 24B119 есть `com.apple.safetyalerts.gen.bundle`, в активном system он отсутствует. Оба диагноза подтверждаются кодом и составом файлов. Причинность проверяется изменением числа падений после возврата ресурсов.

### Изменения для исполнителя

1. Сохранить предыдущий system под его хешем, проверить исходный `/root/darwin27-24B119/system27-prune.apfs`. Он совпал с активным. Размер 4 272 099 328 байт. До `0xffffffff` остаётся 22 867 967 байт. Оценивать размер **упакованного** APFS. Две библиотеки RenderBox занимают 2 781 644 байта до сжатия, три MPS ещё 53 550 160. Полный набор сначала измерять в изоляции.
2. Для первого прогона собрать **RB** с двумя библиотеками RenderBox. Для второго **RB+SA** добавить только пакет Safety Alerts. В обоих случаях использовать один и тот же исходный system и одинаковый набор MPS. Для изоляции начать с `unset METAL` и двух файлов RenderBox. Полный METAL_FILES использовать дополнительной парой при ошибках MPS. При превышении лимита вернуться к варианту только с RenderBox для обоих прогонов. Зафиксировать, что MPS не вошли. Если нужны MPS и вариант не помещается, отдельно согласовать бюджет необязательных ресурсов, не удалять произвольные приложения или firmware.
3. В `darwin/tools/mkimage26.py` после METAL_FILES объявить константы и внутри selection сразу после заполнения kept_files из METAL_FILES добавить выбор строго для RAM/onyx. Следующий блок разделён комментариями на три вставки с разными уровнями отступа. Не менять глобальные правила select-system.py, MIN_FILES, flash_resource или другие платы. На 273 расширить предикат, сохранив последующие ветки.

```python
# module level
ONYX_SA = 'System/Library/UserNotifications/Bundles/com.apple.safetyalerts.gen.bundle/'
ONYX_RB = tuple(p for p in METAL_FILES if '/RenderBox.framework/' in p)

# selection(), after kept_files.update(METAL_FILES), outside its if
    profile = os.environ.get('ONYX_RAM_PROFILE', '')
    if profile and (profile not in ('rb', 'rb-sa') or METAL or not PRUNE
                    or os.environ.get('BOARD') != 'onyx'):
        raise SystemExit('invalid onyx RAM profile')
    if profile:
        kept_files.update(ONYX_RB)

# inside the existing ROOT walk, after private/var filtering
            safety = (profile == 'rb-sa' and rel.startswith(ONYX_SA)
                      and all(not x.endswith('.lproj') or x[:-6] in sel.KEEP_LANG
                              for x in rel.split('/')))
            if sel.wanted_file(rel, os.path.getsize(full)) or rel in kept_files or safety or \
                    (METAL and rel.endswith('.metallib') and not rel.startswith(METAL_LEFT_OUT)) or \
                    (METAL and flash_resource(sel, rel)):
                chosen.append((rel, full))
```

4. В main на 509–513 отклонять комбинацию профиля с `--min` до удаления WORK. На 529 после pruned и до ThreadPoolExecutor проверить наличие каждой требуемой записи в `dict(chosen)`. Для rb-sa проверять `Info.plist`, `com.apple.safetyalerts.gen.plist`, `com.apple.safetyalerts.gen`, `safety_alerts.loctable`, `safetyAlertsSettings.loctable`, `safetyAlertTranslation.loctable`. Оставить штатные place, pacstrip, trim_loctable и english_lprojs (186–209, 291–319, 346–367). Проверить непустые английские таблицы через plistlib, директорию en.lproj, типы файлов и права. Не писать в hard links. Не скрывать падения удалением jobs, отключением Metal для клиентов или подавлением исключений.
5. Если после RB по-прежнему есть тот же стек RenderBox, сверить состав APFS и путь загруженного system. Отдельным вариантом добавить из 24B119 ровно `System/Library/PrivateFrameworks/IconRendering.framework/{binary,default}.metallib` через kept_files. Не расширять список без данных. Если после SA остаётся nil, сопоставить стек и имена отсутствующих ключей, сравнить обрезанную таблицу с оригиналом и испытать целые таблицы только в этом bundle. Не объявлять проблемы устранёнными до новых логов.

### Команды сборки system для исполнителя

Сначала проверить RAM-профиль в чистом каталоге WSL. `mkimage26.py:544–548` удаляет существующий WORK. Никогда не передавать существующие деревья. Использовать Ubuntu под root, ext4 рядом с dyld-strip для hard links, не перезаписывать системный образ R1. Убедиться в наличии места для контрольного образа и кандидатов. Указанные jobs26 и stage0 могли быть пересобраны после исходного system. Контроль без профиля обязателен.

Для создания дерева образа использовать `umask 022`. Родительские каталоги W и OUT создаёт `mktemp -d`. Маска `077` внутри mkimage26 меняет режимы каталогов на `0700` и новых файлов на `0600`. Упаковщик переносит st_mode в APFS (`tools/apfs/mkapfs.py:126–136,416–425`). Простой diff содержимого и успешный `7z t` эту ошибку пропускают. Сверить режимы в дереве и списке APFS до установки. Не исправлять их массовым chmod из-за общих hard links.

```bash
set -euo pipefail
umask 022
cd /mnt/d/onyxios/darwin-27.2
export IOS=/root/darwin27-24B119 BOARD=onyx
export LAUNCHDAEMONS="$IOS/jobs26" STAGE0="$IOS/obj/stage0"
export PACSTRIP="$PWD/arch/arm64/tools/pacstrip"
unset METAL ONYX_RAM_PROFILE SAPD_DIR MODEM_FW
export JB=0
test -x "$PACSTRIP"
test -s "$STAGE0"
test -d "$LAUNCHDAEMONS"
W=$(mktemp -d /root/onyx-system-p0.XXXXXX)
OUT=$(mktemp -d "$PWD/build/onyx-system-p0.XXXXXX")
printf 'W=%s\nOUT=%s\n' "$W" "$OUT"
echo "aba2b050c01165812e9837ffed228ab7fb94d87ff3904083dc9e842363a4cd1b  final_build/system.apfs" | sha256sum -c -
build_system() {
    local id="$1" profile="$2"
    test ! -e "$W/$id" && test ! -e "$OUT/$id.apfs" || return 1
    WORK="$W/$id" ONYX_RAM_PROFILE="$profile" python3 -B darwin/tools/mkimage26.py \
        --prune "$OUT/$id.apfs" 2>&1 | tee "$OUT/$id.log"
    test "$(stat -c %a "$W/$id/System/Library")" = 755
    test -s "$OUT/$id.apfs"
    test "$(stat -c %s "$OUT/$id.apfs")" -le 4294967295
    7z t "$OUT/$id.apfs" > "$OUT/$id-test.log"
    7z l -slt "$OUT/$id.apfs" > "$OUT/$id-list.txt"
    grep -Fx -A3 'Path = System/Library' "$OUT/$id-list.txt" | grep -Fx 'Mode = drwxr-xr-x'
    sha256sum "$OUT/$id.apfs" | tee "$OUT/$id.sha256"
}
build_system control ''
```

Для контрольного сравнения запустить в той же оболочке. Любые расхождения кроме image ID записать до эксперимента. Код 1 у diff означает различия, код 2 означает ошибку сравнения.

```bash
for rel in sbin/launchd System/Library/xpc/launchd.plist \
    System/Cryptexes/OS/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64e \
    System/Library/Frameworks/QuartzCore.framework/default.metallib; do
    7z x -so final_build/system.apfs "$rel" | cmp - "$IOS/image-tree-prune/$rel"
done
diff -qr --no-dereference "$IOS/image-tree-prune" "$W/control" > "$OUT/control.diff" || test "$?" -eq 1
cat "$OUT/control.diff"
```

* Сравнить контроль с `$IOS/image-tree-prune` по путям, типам, режимам, ссылкам и содержимому. В исходном дереве сверить с активным APFS как минимум stage0, launchd.plist, основной cache и ресурсы QuartzCore через `7z x -so final_build/system.apfs "$rel" | cmp - "$IOS/image-tree-prune/$rel"`. Случайный `System/Library/CoreServices/HakiosImageID` формируется на 533–537. Исключать только это значение и служебные идентификаторы APFS. Различия в jobs, окружении, wallpaper, коде и библиотеках сначала устранить. Не ставить на телефон контрольную пересборку.
* Если полная регенерация изменила посторонние файлы, для раздельной проверки взять свежую копию проверенного `image-tree-prune` через `cp -a --reflink=auto` в новый каталог ext4. Переносить в неё только отличия разрешённых ресурсов из подготовленного WORK, без правок файлов исходного дерева или hard links. Упаковка — `python3 -B tools/apfs/mkapfs.py -z -o "$OUT/rb-isolated.apfs" "System=$W/rb-isolated"`. Обязательно повторить размер, 7z t, список, SHA и проверку состава. До фиксации версии для портирования добиться того же состава из штатного рецепта.
* После контроля выполнить `build_system rb rb` и `build_system rb-sa rb-sa` с `unset METAL`. При ошибках MPS для полного набора выполнить `export METAL=1`, затем `build_system rb-full rb` и `build_system rb-sa-full rb-sa`. При превышении размера сохранить журнал, остановить эту ветку и оставить последнюю проверенную пару. Любой иной сбой требует исправления причины. Не публиковать частично записанный файл.
* Для принятой пары сравнить control → RB → RB+SA. Разрешены только METAL_FILES выбранного варианта, указанный bundle и новые каталоги для них, плюс смена image ID. Для каждого добавленного файла — сравнение через `7z x -so` с соответствующим WORK. На диске проверять как минимум `RenderBox.framework/default.metallib` (1 948 604 байта) и `archive.metallib` (833 040). Перечень файлов APFS у абсолютных и относительных путей проверять по выводу 7z. Не писать в старые каталоги при повторе.

## P0-R и P0-1…4 · что сохранить и что проверить

**P0-R.** Оставить ядро и root R1 при проверке ресурсов. После первого устойчивого RB+SA отдельным опытом можно сравнить R3 и v2 на одном system, одинаковом ядре и тех же действиях. R3 — `build/onyx-r3.3jgXlv/root26-darwin.apfs`, SHA-256 `F869F5E4C51AFA95B715AF2CE6F117BB260A6F9EB9A51EBFD41930447D201A56`. R3 отличается от v2 только HakiosMetal. Не требуется возвращать v2 для допуска базы R1. При повторении цикла на R1 сравнить с P0-only и прежним ядром, меняя одну переменную за раз.

В [старом полном логе](final_build/logs/session-2026-12-20_21-55-53.txt#L7553) зафиксирован отказ 135 команд при 671 BO. `drivers/iokit/BoardGPU.cpp:229,243,1685–1699` ограничивает команды 128 и BO 8192, возврат до submit на 1847. Два массива на стеке индексируются этим пределом. В R1 такой строки не найдено. Не увеличивать массивы, не дробить submissions и не менять fence. При повторении привязать отказ к PID, причине render-loss и сигналу по [схеме диагностики](PERFORMANCE-BEFORE-R1-ANALYSIS.md). Не отключать SIGTERM и не принимать адрес возврата за PID.

**P0-1.** В `fs/ramfs/ramfs.c:265,343–359,381–406,418–422,480` оставить 256u, KMA_PAGEABLE, резерв KMA_DATA_SHARED только при KERN_NO_SPACE и текущий учёт под ramfs_slab_lock. Счётчики печатаются на степенях двойки. На 7120–7121 и 7292–7293 видны первые и последние пары primary/shared-ok. 32 означает нижнюю границу, текущая занятость неизвестна. `ramfs_failures_min=None` означает отсутствие строки. Не подменять нулём. При повторном отказе сначала собрать kind, wait, kr, quota и high-water под существующим lock, печатать после unlock. Не добавлять KMA_DATA, ramfs_mark или UFS. При тесте открыть настройки и фото, сделать несколько повторных запусков приложений и проверить сохранение настройки в пределах одной RAM-сессии.

**P0-2.** [Патч планировщика и памяти](https://github.com/melvincarroz/ios-hyper/commit/68d7f49a) уже включён в `kernel/patches/0002-platform-arm64.patch:236–362,464–502,591–668` и `0004-mach.patch:551–605`. Сохранять локальный rtclock.c, таблицы платы и лицензии. Проверять отзывчивость и возврат после прогрева и блокировки. Не переносить патч второй раз.

**P0-3.** [Изменение vm_map](https://github.com/melvincarroz/ios-hyper/commit/1ab3bd35) в `kernel/patches/0005-vm.patch:142–165` относится к двум assert shared region. R1 не воспроизводит панику. Повторить открытие и сворачивание тяжёлого доступного приложения и проверить panic, vm_map, mapped_in_other_pmaps, зависания и память. Не убирать другие assert. Пересборка ядра для P0-6/7 не нужна. Если пришлось править ядро, использовать отдельный OUT, `set -euo pipefail` и [команду сборки из архива](PERFORMANCE-BEFORE-R1-ANALYSIS.md) после проверки чистоты рабочего XNU. Не выдавать старое ядро за новое при ошибке сборки.

**P0-4.** [Live USB](https://github.com/melvincarroz/ios-hyper/commit/b0b9bb46) — `tools/livelog.ps1:22–35,87–119`. В отдельном проверочном прогоне после появления UI снять один снимок. Не совмещать с нажатием Enter для screenshot, выдачей другой USB-команды или выгрузкой финального лога. При обычном RAM-запуске с подключённым заранее кабелем из корня Darwin выполнить

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\final_build\tools\livelog.ps1 -Tag R1-check -Once -Fastboot .\final_build\tools\fastboot.exe -OutDir .\final_build\logs
```

Проверить непустой вывод, продолжение сессии и отдельный полный session-лог. Файл live не использовать для приёмки. Не делать flash, reboot, oem stop и не прерывать работающую сессию.

**Исправить режим -Once перед проверкой.** В `tools/livelog.ps1:99–105` отказ oem log, пустой get_staged или отсутствие live-секции сейчас приводят к continue даже с -Once. Внутри каждой из этих трёх веток после сообщения и до Start-Sleep вставить `if ($Once) { exit 1 }`. Проверить с имитацией отказа на ПК, что повторного запроса нет и штатный режим опроса сохраняется. Обновить копию в final_build/tools с хешем, проверить обе через PowerShell Parser. Не менять управление сеансом, polling interval и пути загрузки.

## P0-8 · выпуск, откат и допуск к проверке плавности

### Постоянный порядок обновления ядра и образов в final_build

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

Для RB и RB+SA обновлять **только system.apfs и манифест**. Пример исходного набора на момент R1

| Файл комплекта | SHA-256 для восстановления |
|---|---|
| hakios-kernel | `9C3A3CD6044F6ACDD024C0C4BB3B9E5169E6F8E5AD9C8020E157BDE940F70F15` |
| root.apfs | `C49430C32B313CE4BFA9B60A3E1376F2DB86149AC7568C4B9CB5B889924FC0E8` |
| system.apfs | `ABA2B050C01165812E9837FFED228AB7FB94D87FF3904083DC9E842363A4CD1B` |
| onyx-boot.img | `93D3F60B3E701DE4952447BD0E731619E7046FC1B2B0F0D4F935CC43A606DBB2` |

**Команды на ПК** после сверки APFS. PackOnly проверяет XNUP, system передаётся отдельно. В PowerShell

```powershell
Set-Location D:\onyxios\darwin-27.2
$k = '.\final_build\hakios-kernel'
$r = '.\final_build\root.apfs'
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\tools\test-onyx-d27-pack.ps1 -KernelPath $k -RootPath $r
if ($LASTEXITCODE -ne 0) { throw 'Pack regression' }
$pack = Join-Path $env:TEMP ("onyx-p0-" + [guid]::NewGuid().ToString() + ".bin")
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\boot-onyx-d27.ps1 -KernelPath $k -RootPath $r -SessionSec 180 -Cpus 7 -ForceSystem -PackOnly $pack
if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $pack)) { throw 'PackOnly failed' }
Get-FileHash -LiteralPath $pack
Remove-Item -LiteralPath $pack
```

**Развёртывание.** Сохранить резерв текущего system и BUILD-INFO внутри уникального `build/onyx-before-system-<GUID>`. Для смены RB → RB+SA также сохранять R1. Проверить свободное место, подготовить непересекающиеся пути. Использовать `[IO.File]::Replace($stagedAbsolute,$targetAbsolute,$backupAbsolute)` на одном томе после сверки копии. При ошибке восстановить предыдущие system и манифест, сверить хеши. Не использовать pre-R1 root v2 при откате system. Для каждого нового варианта запуск из штатного fastboot после окончания предыдущего сеанса. На этапе 5 убедиться, что system передан заново. `start.bat:235–273` допускает SKIP по размеру и времени файла, что не подтверждает SHA-256. При SKIP результат смены образа не засчитывать. Не запускать второй экземпляр BAT во время активной сессии.

### Проверка стабильности уровня 16.5 при интеграции на стадии 3

Результаты RB и RB+SA брать из архива. Полная серия ниже относится к приёмке интегрированного комплекта. Для начала подключения подсистем достаточно условий п. 1.5 [общего плана](plan.md).

Ориентир — повторяемый выход на рабочий стол, ввод и аппаратная графика без тупиков, управляемое завершение и восстановление после ошибки драйвера. Методика 16.5 из `D:\onyxios\STATUS.md:5–18` использовала иной набор CPU и режим экрана. Паритет FPS за один запуск 60 Гц не измерить. 120 Гц, cpus=8, новый Metal и новые драйверы отложить до стабилизации.

1. По одному контрольному прогону RB и RB+SA через `final_build/start.bat`, Enter для 180 с. В обоих пользователь открывает рабочий стол, настройки, страницу с иконками и виджетами, выполняет прокрутку, блокировку, пробуждение и разблокировку. Не удалось вызвать нужную службу — результат отмечать «не проверено». У RB проверить исчезновение 11+5 падений, отдельно посчитать safetyalertsd. У RB+SA ожидать 0/0/0. Сохранить тайминги, отдельный лог и идентификатор комплекта для каждого запуска. Возврат на рабочий стол после запуска с другим PID считать сбоем.
2. Для окончательной неизменной четвёрки файлов предложен минимум из трёх холодных стартов по 180 с и одного на 600 с. На длинном прогоне повторить активную нагрузку после прогрева и два цикла сна экрана. Не требовать сохранения данных после новой RAM-загрузки. Визуально проверить часы, иконки, виджеты, сенсор по углам, кнопки, отсутствие зависания последнего кадра. Проверять ограничения частот, остывание после нагрузки, работу USB и возврат по таймеру. При перегреве, зависании, панике или цикле процессов прекратить серию и сохранить доступную диагностику.
3. Исполнитель перед передачей сборки сохраняет её манифест и список уже имеющихся логов. После прогона проверяет именно присланный файл и привязывает его к сохранённым хешам. Команды ниже выполняет исполнитель из каталога Darwin после получения лога. Подставить фактический путь к вложению. Для локальной копии сначала сверить её SHA-256 с вложением.

```powershell
$log = (Resolve-Path -LiteralPath '<путь к присланному логу>' -ErrorAction Stop).ProviderPath
Get-FileHash -LiteralPath $log -Algorithm SHA256
python -B tools/onyx_d27_report.py --json --p0 $log
if ($LASTEXITCODE -ne 0) { throw 'P0 rejected' }
```

4. Для каждой сессии в отчёт внести SHA файлов, время таймера и интервал tl, первый swap, peak °C, максимальный уровень ограничения, динамику после простоя, отказы RAMFS/SQLite, число UI-выходов и аварий служб, признаки rejected submit, slumber, END, результат жестов, блокировки и возврата. Ни один скриншот или live-снимок не заменяет финальную сессию. При изменении любого из четырёх образов начать серию заново. Wi-Fi с подключением и передачей данных проверить отдельно, если есть тестовая сеть. Не объявлять уже работающими будущие драйверы.
5. Для рабочего комплекта Onyx-base сохранить в P0-RESULTS проверенные хеши, commit и точные пути восстановления. Сравнивать каждое изменение с контрольной сборкой и возвращаться к ней при регрессии. Если возник новый сбой, сохранить лог и приостановить подключение затронутой подсистемы до выяснения причины.

### Проверка перед переносом каждого драйвера

Опора — [карта драйверов](Documentation/drivers.md), разделы 19–32, 53–68, 112–127, 197–248, [тесты workbench](workbench/README.md) и `Makefile:41–54`. В Linux из подготовленной копии с пакетом onyx и зависимостями репозитория

```bash
set -euo pipefail
python3 -B tools/boards.py show onyx
python3 -B tools/boards.py status onyx
python3 -B tools/boards.py check
make check
```

Сначала записать существующие отказы на контрольной копии. Для нового драйвера указать целевую плату, источники адресов и IRQ, clocks/regulators, шины и конфликтующие ресурсы, условия запуска и отключения, освобождение ресурсов при частичном init и остановке. Начинать с выключаемого варианта и проверки присутствия устройства. Сопоставлять Kconfig, регистрацию, board.dts, soc.dtsi и фактически сгенерированные заголовки. При поддержке workbench добавить сценарий отсутствующего устройства и тайм-аута. Не переносить вслепую структуры или блокировки из XNU 8796. Не менять одновременно графический стек, CPU, питание и новый драйвер.

## Возобновление P0 после остановки сборки RB · 21 декабря 2026

Продолжать с имеющимися изменениями. Снимок **до правок** в `build/onyx-p0-repo-snapshot-42f3e0e3` сохранить. По отчёту первого исполнителя прошли восстановление исходников, 15 тестов каждой копии отчёта, три исторических журнала, 8 имитаций USB, проверки профиля, сверка P0-R / 1…3 и PackOnly (45 941 400 байт). При возобновлении SHA пар инструментов совпали. В манифесте ещё прежние хеши. Проверить заново после исправлений. Работы с телефоном не было.

1. **P0-6/7.** Отклонён первый контроль `build/onyx-system-p0.atnBEb/control.apfs`. Исполнитель выявил расхождения прав 25 449 каталогов и 4 файлов. В control-list.txt для System/Library стоит `drwx------`. Не использовать его и неполное дерево rb. Повторная сборка с `umask 022` в `/root/onyx-system-p0.yFIb9n`, выходной каталог `build/onyx-system-p0.w8MDiq`. В новом control-list.txt подтверждено `drwxr-xr-x`, 7z t прошёл для всех трёх образов. Размеры control, rb, rb-sa соответственно 4 272 099 328, 4 273 373 184 и 4 274 270 208 байт. В дельте control → rb только две библиотеки RenderBox и HakiosImageID. В дельте rb → rb-sa только пакет Safety Alerts и HakiosImageID. Установка подтверждается отдельно по фактическим хешам в final_build.
2. **P0-5.** Уточнения к уже изменённому `tools/onyx_d27_report.py`. На 137 и 410 в JSON попадает вся cmdline, включая identity и wifi_mac из строки 14 R1. Заменить строку 137 на `cmdline_tokens = set(after.split()).intersection(P0_REQUIRED_CMDLINE_TOKENS)`. Для --p0 проверить таймер на этой же строке, без подстановки из boot-args. На 129 использовать `run_count += line.count(RUN_MARKER)` внутри имеющейся проверки. На 185 вместо `if not expired:` использовать `if first_kernel_log_line is not None and first_kernel_log_line < idx and not expired:`. Иначе чужая строка tl до запуска засчитывает короткую сессию. В дополнение к RE_REJECT на 190 учитывать буквальный маркер `gpu-submit-reject` через отдельный флаг, передавать его в JSON и в evaluate_strict (на 446 условие `if gpu_submit_rejections or gpu_submit_reject_marker:`). Не выдумывать размеры отказа. В evaluate_p0_extra на 542 при отсутствии порога critical помечать нехватку данных отдельной причиной `missing_thermal_critical`. Сохранить обычный strict для старого VALID_LOG.
3. В `tools/test_onyx_d27_report.py` использовать VALID_P0_LOG: добавить проверку отсутствия фиктивных identity и wifi_mac в JSON, второй run на той же строке, подмену таймера из boot-args, лишний tl до run при короткой основной секции, одиночный gpu-submit-reject, отсутствие critical и достижение порога. Синхронизировать обе копии после тестов. Выполнить все команды P0-5 и P0-8. Зафиксировать результаты и архив изменений. Не выкладывать RB+SA в final_build до журнала RB.
4. **Итог ПК-этапа (21 декабря 2026).** Все пункты возобновления выполнены: выявлено и устранено расхождение `umask 077` → `022` пересборкой в `W=/root/onyx-system-p0.yFIb9n` и `OUT=build/onyx-system-p0.w8MDiq` (`control` 0 расхождений метаданных с `image-tree-prune`, `rb` и `rb-sa` проверены по размерам, `7z t`, дельтам, `7z x -so` и `plistlib`); закрыты все замечания P0-5 (21/21 тестов в обеих копиях, 3 исторических лога подтверждены); проверен P0-4 и PackOnly (`45 941 400` Б); в `final_build\system.apfs` установлен **только RB** (`0AF07E10…`), резерв R1 сохранён в `build/onyx-before-system-22d310b3-c8e8-4885-82b0-21722e23d28e`, архив P0 — в `build/onyx-p0-changes-22d310b3-c8e8-4885-82b0-21722e23d28e`, `rb-sa.apfs` оставлен в `build/`. Комплект RB готов к запуску пользователем через `final_build\start.bat` (Enter, 180 с).

## Исполнение очереди P0 · 21 декабря 2026

Начало работ по заявке «сделай все P0». Исходная редакция этого файла совпала с вложением по SHA-256 `724D1CEB4C61EEE4E73CAF9908CE61341D34CCE11FD5DEA45DF9105C2FF4B0B8`. Команды и критерии выше обязательны. Ниже уточнения по проверенным исходникам. Результаты каждого этапа записывать в [P0-RESULTS.md](P0-RESULTS.md), обновлять очередь по факту. До новых журналов статус аппаратной части открыт.

1. **P0-Repo.** HEAD e72c3edd61e1fde30a1588fabdfb6c00b97b861e. До правок сохранить исходные байты уже изменённого `darwin/tools/mkimage26.py` и трёх untracked в `tools` отдельно от diff. Проверить восстановление по списку и хешам в отдельном каталоге. При несовпадении концов строк сохранить побайтовую копию источника. Сбой удалённого ls-remote занести в отчёт, локальные работы продолжить. Не трогать пользовательский индекс. Подготовить независимый архив изменений P0 после проверки.
2. **P0-5.** Цепочка `main → parse_log_file → parse_log_lines → evaluate_strict`. На входе цикла убрать NUL через `line = line.replace("\x00", "")`. Перед continue для UI в блоке RE_EVENT сохранить в отдельном множестве пары (имя, PID) с origin=userabort, после цикла вычесть пары из обоих списков crash и ui_signal_exits. Остаток блокирует strict. Учитывать SIGKILL расширений отдельно как информацию. Сохранить подробности pc/lr UI. Перед печатью в main расширять strict_failures для --p0 и пересчитать strict_ok по итоговому списку.

   Для R1 порядок строк 1 < 14 < 21 < 5879 < 6606 < 7544. Точные маркеры `== XNULOADER run (usb) ==`, `cmdline:`, `== KERNEL LOG ==`, `--- loader_return_after expired ---`, `--- kernel message buffer ---`, `== END OF LOG ==`. Заголовок на 554 и boot-args на 1149 повторяют один запуск. Проверять параметры целиком по одной cmdline. Повтор run, пропуск, перестановка или лог live блокируют --p0. Для длительности брать уникальные t основной секции до expired. В тесте исключить добор длительности чужим хвостом. Проверить 179577140 мкс, 821 десятых на 2850, ограничение 7/17 на 7273, два нажатия и отсутствие подключения на 7536. Шаблоны для parse_log_lines

   ```python
   RE_FB_ERR = re.compile(r"(\d+) flushes not taken in 25 ms;\s*(\d+) underruns?")
   RE_LIMIT = re.compile(r"held back (\d+) of (\d+)")
   RE_POWER = re.compile(r"buttons: so far (\d+) presses of power")
   RE_NETWORK = re.compile(r"the network is (NOT )?joined\b")
   ```

   Для счётчиков брать максимум, сохранять оба значения flush и underrun. Отсутствие наблюдений хранить как None. Для joined проверять группу отрицания. Случай 7227 обязан дать источник userabort у safetyalertsd[302]. Проверить причины FAIL каждого старого лога и положительный синтетический прогон независимо.
3. **P0-4.** В дополнение к трём exit 1 из раздела выше считать отсутствующим также нулевой файл и live-секцию без полезной строки. На 105 проверить `if ($null -eq $lines -or -not (($lines -join '').Trim()))`. На ПК в отдельном процессе использовать подмену Invoke-Fastboot в памяти с журналом вызовов, без доступа к USB. Проверить отсутствие загрузчика, отказ oem, отсутствие/пустой staged, неверный маркер, пустую секцию, успешный снимок и повтор после отказа без -Once. Ограничить время имитации. Проверить обе копии

   ```powershell
   foreach ($p in 'tools/livelog.ps1','final_build/tools/livelog.ps1') {
       $tokens = $null
       $errors = $null
       [void][Management.Automation.Language.Parser]::ParseFile((Resolve-Path $p).Path,[ref]$tokens,[ref]$errors)
       if ($errors.Count) { throw ($errors | Out-String) }
       Get-FileHash $p
   }
   ```
4. **P0-6/7.** Вынести чтение и полную проверку профиля из примера в общий помощник. В main сразу после строки 511 вызвать `profile = onyx_profile(minimal)` до rmtree на 519. В selection на 251 использовать тот же помощник. Перед pool на 530 сверить обязательные пути после pruned. Проверить отказы с маркером в одноразовом WORK для неизвестного профиля, другой платы, --min, --metal и отсутствия --prune. Маркер должен сохраниться.

   ```python
   def onyx_profile(minimal):
       profile = os.environ.get('ONYX_RAM_PROFILE', '')
       if profile and (profile not in ('rb', 'rb-sa') or minimal or METAL
                       or not PRUNE or os.environ.get('BOARD') != 'onyx'):
           raise SystemExit('invalid onyx RAM profile')
       return profile
   ```

   В исходном bundle подтверждены все шесть записей из шага 4, en.lproj и haptics.plist. Сохранять весь разрешённый bundle. Для таблиц учитывать ключи en~iphone по правилу trim_loctable. Контроль и обе сборки выполнить командами выше в новых каталогах. Если jobs26 или stage0 отличаются от R1, применить описанную изолированную упаковку для обеих сборок на копиях исходного дерева. Проверять свободное место также на физическом томе WSL. Не писать через hard links. Не использовать готовый control вместо R1.
5. **P0-R, P0-1…3, P0-8.** Выполнить локальную сверку уже применённых патчей и всех четырёх файлов, тест упаковки и PackOnly. Зафиксировать резерв исходного манифеста до обновления инструментов. Установить проверенный RB, сохранить проверенный RB+SA в build до лога RB. Проверить, что пара размер/LastWriteTimeUtc нового system не совпадает с сохранённой меткой этапа 5, если она существует. Не изменять BAT. При совпадении обновить время только подготовленной копии до замены, повторить сверку. Задокументировать комплект, хеши, откат, список существующих логов и результаты локальных тестов. Не запускать устройство. При отсутствии нового журнала закончить этапом передачи RB. После каждого нового лога выполнить оставшиеся шаги соответствующего P0 по разделам выше. Не переносить драйверы до успешной серии.
