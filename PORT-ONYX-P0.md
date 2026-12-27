# Onyx SM8735 • Darwin 27.2 • первый этап стабилизации

20 декабря 2026. Исполнитель Gemini 4 Neon Medium. Рабочее дерево D:\onyxios\darwin-27.2, common e72c3ed с локальным портом. Выполнить P0. Последующие этапы зависят от результатов P0. Исходные образы оставить рабочими. Только RAM-only, без операций с телефоном в этом задании.

## Что удалось установить

[MIGRATION-ONYX.md](MIGRATION-ONYX.md) фиксирует первый запуск. Для проверки взять logs/darwin27-2026-12-07_*.log. Суффиксы и номера строк ниже относятся к этому набору. У файла несколько секций, включая дубли kept lines и kernel message buffer. Конец текстового файла не задаёт порядок событий.

* 15-41-38:4746 и 19-37-12:5078 содержат `--- loader_return_after expired ---` с таймерами 180 и 120 с соответственно. В 19-37-12:5079–5083 есть снятие IRQ и ответ GMU на slumber. Ребут именно от перегрева или нехватки RAM этими сессиями не доказан. Штатный таймер совместим с падением отдельного процесса.
* 19-37-12:100,144,127–129,519–524,1348–1349,1420 подтверждают PMIC v7 896 каналов и опрос, три кадра по 14336 KiB, DCS, TSENS, инициализацию радио без подключения, Adreno 825 у backboardd. Удержание частоты видно на 6218. В 6145 swap 5 при 730.959 с, примерно через 56 с от первых доступных сообщений 675.298 с (5425). Это маркер кадра, не время готовности UI. Доказательств стабильных 120 Гц и ассоциации Wi-Fi здесь нет.
* Уже внесены изменения в drivers/board/spmi.h:58–60,127, drivers/iokit/MiniIOMobileFramebuffer.cpp:1115–1129, arch/arm64/boot/dts/onyx/{board.dts:14,soc.dtsi:71}, init/init.c:2471. Сохранить. Папка платы игнорируется Git, чистый checkout не воспроизводит эту конфигурацию.
* 19-37-12:6390–6448 при 770.740–786.099 с, минимум 512 отказов RAMFS, spare 0 при 14301/253920. На 6440 free 54 MB, available 1619 MB. В 4376–4379 SQLite 13 у Photos.sqlite. В 19-20-04:8208 тот же отказ при 9768/253920. Когда счётчик печатается на степенях двойки, берём максимум, не сумму. В ramfs_store при незаполненной квоте провал означает отсутствие предоставленной страницы. Причину внутри аллокатора ещё надо измерить. До первой телеметрии не объявлять исчерпание виртуальных адресов установленным.
* 19-37-12:4519–4552 один SIGABRT SpringBoard PID 30. NSInvalidArgumentException в NSURL initFileURLWithPath: при nil. Вычитание slide 0x1d0b8000 из адресов First throw и проверка локальных символов /root/darwin27-24B119/dyld/dyld_shared_cache_arm64e.symbols даёт SBWallpaperController _updateForLockScreenPosterConfiguration:homeScreenPosterConfiguration: (0x227601b38) → PBUIPosterVariantViewController _setupCachesIfNeeded (0x203b84d4c) → PUIMappedImageCacheManager defaultCacheManager block (0x1b4550b00) → PFPathProvider scopedSystemContainerForCurrentProcess (0x1c64c0b94) → BSSystemContainerForCurrentProcessPathProvider defaultPath (0x18fe298f8) → NSURL fileURLWithPath: (0x180b595e0). Причина отсутствия пути ещё открыта. На 4565 повторный запуск. Не менять глобально NSURL, sandbox или политику запуска. Не отключать обои.
* 19-37-12:2762 iconservicesagent отказывается от M2V из-за PermissionDenied в /private/var/tmp/m2v/v1. Это отдельный отказ. В 19-33-39:1886 реальная паника vm_kern.c:870 от KMA_PAGEABLE | KMA_DATA. Не воспроизводить эту комбинацию.

## Донор и границы

Зафиксированный [ios-hyper aae0eb9](https://github.com/melvincarroz/ios-hyper/tree/aae0eb9a1d82a385d076d07f4d13fe14fef70aec) предназначен для POPSICLE. Из [ramfs.c, 303–366](https://github.com/melvincarroz/ios-hyper/blob/aae0eb9a1d82a385d076d07f4d13fe14fef70aec/fs/ramfs/ramfs.c#L303-L366) использовать принцип раздельного учёта отказов и ограничения запасного диапазона. У донора отдельные wired-страницы KMA_KOBJECT, здесь pageable slabs по 128 страниц. Из [HakiosMetalCA.m, 3135–3161](https://github.com/melvincarroz/ios-hyper/blob/aae0eb9a1d82a385d076d07f4d13fe14fef70aec/components/metal/plugin/plugin/HakiosMetalCA.m#L3135-L3161) использовать выбор доступного каталога на процесс. Не переносить MMIO, прошивки, GPU 840, DSU или конфигурацию другого телефона.

## P0.1. RAMFS и диагностическое ядро

Только fs/ramfs/ramfs.c. За основу взять именно локальный файл SHA256 4be3c165678f7da7fa7b8dd9947e3e6d798819e06bddfe0752a3cdc10f5ac6d8. В /root/xnu-12377-darwin27/bsd/miscfs/ramfs/ramfs.c была идентичная копия. Писать в репозиторий, сборка обновит копию сама.

1. В ramfs_page_alloc:334–393 разнести объединённый if на три случая. Сразу после kalloc_type при NULL вызвать счётчик meta и выйти. Выделение выполнять вне ramfs_slab_lock. Запомнить kern_return_t kr. На окончательной неудаче освободить slab ровно один раз. В ветви more == NULL на 361 после unlock, kmem_free и kfree_type учесть table. Для невозможного NULL на 385 учесть empty. Для каждого события отдельный static _Atomic uint64_t, только relaxed. Шаблон функции до ramfs_page_alloc

```c
static void
ramfs_alloc_event(_Atomic uint64_t *counter, const char *why, bool wait, kern_return_t kr)
{
    uint64_t n = os_atomic_inc(counter, relaxed);
    if ((n & (n - 1)) == 0) {
        printf("ramfs: alloc kind=%s wait=%d kr=%d count=%llu\n",
            why, (int)wait, (int)kr, (unsigned long long)n);
    }
}
```

2. Ограниченный повтор только при KERN_NO_SPACE. В /root/xnu-12377-darwin27/osfmk/vm/vm_kern.c:740–760 флаг KMA_DATA_SHARED выбирает отдельный диапазон. Не добавлять KMA_DATA, KMA_KOBJECT и wired-память. В struct ramfs_slab:265–270 добавить bool shared_retry (изначально false благодаря Z_ZERO). Ограничить одновременно удерживаемые запасные slabs 32 штуками, 64 MiB при 16 KiB на страницу. Это начальный экспериментальный предел. Добавить static uint32_t ramfs_shared_retries под ramfs_slab_lock. Точно один повтор, тот же wait. Следующая вставка после проверки slab != NULL заменяет исходный kmem_alloc на 347–348. Объявить счётчики ramfs_primary_errors, ramfs_retry_errors, ramfs_retry_ok как выше.

```c
kma_flags_t flags = KMA_PAGEABLE | (wait ? KMA_NONE : KMA_NOPAGEWAIT);
kern_return_t kr = kmem_alloc(kernel_map, &base, RAMFS_SLAB_PAGES * PAGE_SIZE,
    flags, VM_KERN_MEMORY_FILE);
if (kr != KERN_SUCCESS) {
    ramfs_alloc_event(&ramfs_primary_errors, "primary", wait, kr);
}
if (kr == KERN_NO_SPACE) {
    lck_mtx_lock(&ramfs_slab_lock);
    if (ramfs_shared_retries < 32u) {
        ramfs_shared_retries++;
        slab->shared_retry = true;
    }
    lck_mtx_unlock(&ramfs_slab_lock);
    if (slab->shared_retry) {
        base = 0;
        kr = kmem_alloc(kernel_map, &base, RAMFS_SLAB_PAGES * PAGE_SIZE,
            flags | KMA_DATA_SHARED, VM_KERN_MEMORY_FILE);
        if (kr == KERN_SUCCESS) {
            ramfs_alloc_event(&ramfs_retry_ok, "shared-ok", wait, kr);
        } else {
            ramfs_alloc_event(&ramfs_retry_errors, "shared-fail", wait, kr);
        }
    }
}
```

Освобождение резерва обязательно во всех трёх точках. Добавить helper ramfs_release_retry(struct ramfs_slab *slab), который при shared_retry берёт ramfs_slab_lock, делает assert(ramfs_shared_retries > 0), --ramfs_shared_retries, снимает lock. Вызывать строго СНАРУЖИ lock перед kfree_type самого slab при kr != KERN_SUCCESS, при more == NULL после kmem_free, в ramfs_page_free:419–421 после kmem_free для gone. Не держать блокировку на kmem_alloc/free, printf или bzero. Не менять ramfs_slab_bytes, сортировку, refcount, текущий режим try-lock и UPL commit/abort. Не добавлять ожиданий на пути pageout.

3. В ramfs_pageout:2567–2575 заменить строку подготовки spare и вызов ramfs_store блоком ниже. Для нулевой страницы в дырке не расходовать untouched-слот. Сохранить штатную обработку нулей существующей страницы и размер файла. В ramfs_store:895 добавить последний параметр bool zeros, на 904 заменить ramfs_zeros(src, len) на zeros. В ramfs_write:2180 передать последним аргументом ramfs_zeros(bounce, len). Не менять семантику параллельного write и повторного чтения rn_pages под lock.

```c
const void *src = (const void *)(addr + done);
bool zeros = ramfs_zeros(src, len);
bool present = index < node->rn_nslots && node->rn_pages[index] != NULL;
void *spare = (present || zeros) ? NULL : ramfs_page_alloc(false);
error = ramfs_store(node, off + done, src, len, &spare, false, zeros);
```

На 927 сохранить префикс page allocation failed и прежние числа, дописать wait=%d quota=%d с (int)can_wait, (int)(rm->rm_pages >= rm->rm_max_pages). Не печатать адрес spare, вывести 0/1 по *spare != NULL. Сохранить ENOSPC и прежнее восстановление uio. Проверить оба вызова ramfs_store и все пути возврата резерва. При первой сборке с ошибкой типа сверить с локальными заголовками XNU. Не менять заголовки.

## P0.2. Кэш Metal

components/metal/plugin/plugin/HakiosMetalCA.m:3078–3107,3185–3187,3275–3278. Сохранить hm_own_cache_dir и hm_shared_cache_parent. Вместо mkdir + access и общего tmp подготовить приватный путь. Для временного каталога использовать системный confstr когда доступен. Проверить возвращаемую длину, lstat и uid до использования. Пример для участка перед if (device != nil)

```objc
char mine[96], own[1024];
const char *cache = NULL;
snprintf(mine, sizeof(mine), "/private/var/tmp/m2v-%u", (unsigned)geteuid());
if (hm_own_cache_dir("/private/var/db/m2v")) {
    cache = "/private/var/db/m2v";
}
#ifdef _CS_DARWIN_USER_TEMP_DIR
if (cache == NULL) {
    size_t n = confstr(_CS_DARWIN_USER_TEMP_DIR, own, sizeof(own));
    if (n > 1 && n <= sizeof(own) && own[0] == '/' &&
        strlcat(own, "/m2v", sizeof(own)) < sizeof(own) && hm_own_cache_dir(own)) {
        cache = own;
    }
}
#endif
if (cache == NULL && hm_shared_cache_parent("/private/var/tmp") && hm_own_cache_dir(mine)) {
    cache = mine;
}
id device = cache ? native_bridge_metal_open(HM_IMAGE_ROOT "/lib/libvulkan_freedreno.dylib",
    cache, 0, hm_m2v_missing) : nil;
```

На ветви !device читать native_bridge_metal_first_problem только при cache != NULL, иначе писать "no private m2v cache directory" в problem. Сохранить fallback hakios-metal. Не расширять права каталога чужого UID, не использовать общий m2v/v1, не передавать NULL в native bridge. Не менять ABI, Rust, Turnip, 0x7d и vm_bind. Проверить компиляцию объекта arm64e отдельно. Штатный darwin/userland/metal.sh:28–37 оставляет weak imports, сам по себе полноценного M2V не даёт. Не подменять им рабочий bundle. /root/darwin27-24B119/root26-darwin.apfs отличается по размеру от build/root26-darwin.apfs. Нельзя подставлять старый образ. Для включения правки потребуются подтверждённая линковка native_bridge_metal_open и точное воспроизведение актуального root. При отсутствии этих входов зафиксировать «изменение только в исходнике» и точный пробел.

## P0.3. Автоматический отчёт по логу

Новый tools/onyx_d27_report.py, стандартная библиотека Python 3, без USB. Аргументы один или несколько путей, --json и --strict. Отдельная запись на файл. Проверить все секции. Обязательные поля timer_sec из cmdline, expired, end_marker, panic (panic(cpu или Kernel panic), springboard_crashes и backboardd_crashes (уникальные кортежи процесс, PID, signal, pc, lr из hakios: crash, исключить повторы kept lines), nil_url, ramfs_failures_min (максимум N из page allocation failed (N total)), ramfs_events (максимум count по kind, не суммировать), sqlite_full, m2v_denied, adreno825_backboardd, thermal_sample, flip_buffers, swap5, wifi_radio. Для отсутствующих метрик использовать null/false. Выход --strict ненулевой при panic, падении любого из двух процессов, nil_url, отказе RAMFS, SQLite full, PermissionDenied M2V, отсутствии таймера/его истечения, END OF LOG, Adreno у backboardd, thermal или swap5. Не считать shared-ok провалом, вывести предупреждение при primary. Не выводить идентификаторы телефона и строки окружения. Написать компактные тесты в tools/test_onyx_d27_report.py с искусственной строкой дубликата, panic+таймером, неполным логом, валидным случаем и двумя файлами.

## Сборка и приёмка исполнителем

PowerShell, проверка доступности RTK через Get-Command rtk. На момент исследования rtk отсутствует в PATH и WSL. Если доступен, применять как префикс. Из D:\onyxios\darwin-27.2

```powershell
git status --short -- fs/ramfs/ramfs.c components/metal/plugin/plugin/HakiosMetalCA.m tools/onyx_d27_report.py tools/test_onyx_d27_report.py
git diff --check -- fs/ramfs/ramfs.c components/metal/plugin/plugin/HakiosMetalCA.m
wsl.exe -u root -e bash
```

В WSL отдельными шагами, ошибки не скрывать. Каталог для результатов новый. При отличии сохранённого BUILD/obj/hakios-arch от эффективной конфигурации не допускать удаления предыдущего BUILD/obj скриптом kernel/build.sh:233–237. Использовать текущие параметры из build.config.arm64. Проверить перед запуском. Без --discard, reset, clean, обновления зависимостей сторонних проектов и без команды git add -A.

```bash
set -eo pipefail
cd /mnt/d/onyxios/darwin-27.2
export XNU_SRC=/root/xnu-12377-darwin27 XNUDEPS=/root/xnu-12377-hakios-deps THEOS=/root/theos
export IOS=/root/darwin27-24B119 BOARD=onyx
OUT=$(mktemp -d "$PWD/build/onyx-p0.XXXXXX")
echo "$OUT"
python3 tools/boards.py check
python3 -B -m unittest discover -s tools -p 'test_onyx_d27_report.py'
python3 -B tools/onyx_d27_report.py --json logs/darwin27-2026-12-07_{15-41-38,19-20-04,19-33-39,19-37-12}.log
cat "$XNU_SRC/BUILD/obj/hakios-arch"
( source kernel/env.sh; echo "$XNU_ARCH ${XNU_CPU_FLAGS:-}" )
kernel/build.sh 2>&1 | tee "$OUT/kernel.log"
cmp fs/ramfs/ramfs.c "$XNU_SRC/bsd/miscfs/ramfs/ramfs.c"
cp "$XNU_SRC/BUILD/obj/mach.development.bcm2837" "$OUT/"
file "$OUT/mach.development.bcm2837"
sha256sum build/mach.development.bcm2837 "$OUT/mach.development.bcm2837"
( source darwin/userland/env.sh
  M=$PWD/components/metal/plugin
  xnu-clang -arch arm64e -isysroot "$SDK" -O1 -mios-version-min=16.0 -I"$M/include" -I"$M/plugin" -c "$M/plugin/HakiosMetalCA.m" -o "$OUT/HakiosMetalCA.o"
  file "$OUT/HakiosMetalCA.o" )
```

19-37-12 должен дать expired=true, 1 падение SpringBoard, 512, nil_url, SQLite full, отказ M2V. 19-33-39 должен дать panic. 15-41-38 ожидаем expired и 4. При сбое отдельного шага довести независимые проверки. Не изменять штатный набор build, /root/darwin27-24B119, final_build и базу iOS 16.5. Не коммитить посторонние правки. Дать отчёт с путями и хешами, отдельным списком непроверенное.

## Результаты P0.1–3 и приёмка 20 декабря

Исполнитель сообщил об успешных 6 тестах анализатора, проверке 3 плат и 3 SoC. Проверены diff, журнал и SHA256. Кандидат ядра [build/onyx-p0.SaRugN/mach.development.bcm2837](build/onyx-p0.SaRugN/mach.development.bcm2837) весит 20 141 288 байт, SHA256 `5fdb62d88713c7fffb7f742f930ea7f2c1856ef9092db02b6624911667fa23ce`. Контрольное ядро `b1c31d225b7835edbcb4c5fc96c28abd707a7d5d7e3102992d66621c5f3f06b8`. [Журнал сборки](build/onyx-p0.SaRugN/kernel.log). Скомпилированный объект HakiosMetalCA.o не включён в штатный root. [Отдельная сборка Metal](ONYX-METAL27.md) имеет собственную приёмку.

В 19-20-04:8355 минимум 8192 отказа до достижения 4% квоты. В 19-37-12 минимум 512 отказов и один SIGABRT. Это исходные данные старого ядра. При проверке кандидата [анализатор](tools/onyx_d27_report.py) показывает максимумы счётчиков по kind. Для диагностики читать также исходные строки с wait и kr. Наличие primary требует проверки кодов даже при успешном --strict. Обнаруженный sql full не доказывает первопричину nil_url.

## P0.4. Выбор кандидата при запуске и проверка упаковки без USB

Только boot-onyx-d27.ps1 и новый tools/test-onyx-d27-pack.ps1. В этой задаче запрещены реальный вызов fastboot, сборка ядра, замена файлов build, редактирование кода P0.1–3 и Metal. Применяется вместо ручного копирования комплекта ниже.

* В param на 10–16 добавить [string]$KernelPath, [string]$RootPath и [string]$PackOnly без обязательности. Если параметры путей не заданы, сохранить старые имена на 26–30 и поведение BAT. Если переданы, Resolve-Path -LiteralPath с обязательным существованием обычного файла, проверить размер и сигнатуру ядра Mach-O 64 (CF FA ED FE), root APFS (NXSB по смещению 32). При недопустимом входе завершить до USB. Объекты .o нельзя принять за ядро, сверить filetype со штатным по смещению 12 и CPU type ARM64. Напечатать полные пути и SHA256 выбранного ядра и root перед упаковкой. Большой system не хешировать заново при каждом запуске.
* На 30 вместо общего временного имени создать уникальный путь через [Guid]::NewGuid().ToString('N') под TEMP. -PackOnly принимает явный новый путь к выходному .bin, использовать [IO.Path]::GetFullPath и [IO.FileMode]::CreateNew на 118 для обоих вариантов. Не разрешать запись поверх существующего файла даже при гонке. Обернуть блок поиска fastboot на 33–44 и строку 149 в if (-not $PackOnly). На 212 немедленно после успешной упаковки при $PackOnly выполнить return до строк 215 и ниже. В этой ветке не запускать USB, не удалять результат. Не менять формат Write-XnupPayload, набор bootargs, чтение прошивок, способ передачи или таймер.
* Для запуска с явным KernelPath или RootPath добавить защиту перед первой операцией boot/stop/stage. В цикле 217–229 при нескольких устройствах прервать операцию. На 231–251 при пустом или неизвестном product остановиться. Разрешить только stock product=onyx либо product=xnuloader с getvar board равным onyx (сверить фактический формат loader при необходимости). Для уже запущенной сессии с результатом running отказаться от автоматического oem stop для кандидата. После boot, строка 268, также сверить board до stage. Ничего не прошивать. Не расширять список fastboot команд. Если невозможно подтвердить плату, не отправлять новый payload.
* В tools/test-onyx-d27-pack.ps1 для Windows PowerShell 5.1 и выше сделать локальную проверку с двумя входами. Анализировать бинарник через BinaryReader. Проверить magic 0x50554E58, длину body = длина файла минус 8, по порядку kernel, ramdisk, cmdline, их нулевые reserved, padding каждого DATA до 16, 24 нулевых байта терминатора и EOF. SHA256 извлечённых kernel и ramdisk сравнить с выбранными файлами. Убедиться, что loader_return_after=120 один раз и cpus=7. Отрицательные случаи — .o вместо ядра и повторное имя файла, неизменность существующего файла. Передавать -PackOnly во ВСЕХ вызовах. Временные файлы удалять только свои по проверенным путям в finally. Проверить синтаксис до выполнения. Не запускать реальный boot.
* Команды проверки из darwin-27.2

```powershell
powershell.exe -NoProfile -File .\tools\test-onyx-d27-pack.ps1 -KernelPath .\build\onyx-p0.SaRugN\mach.development.bcm2837
```

Команда приёмки B для будущего запуска на телефоне после подключения, исполнителю её НЕ выполнять

```powershell
powershell.exe -NoProfile -File .\boot-onyx-d27.ps1 -KernelPath .\build\onyx-p0.SaRugN\mach.development.bcm2837 -SessionSec 120 -Cpus 7 -ForceSystem
```

Для A выбрать тем же способом штатное ядро. Для C добавить к уже проверенной конфигурации B только `-RootPath .\build\onyx-metal27.5LDAtS\root26-darwin.apfs` из [результатов Metal](ONYX-METAL27.md). На телефоне ни один новый вариант ещё не подтверждён.

## После P0

1. A/B на onyx при физическом подключении. Сохранить базовое ядро. Сделать изолированную копию boot-onyx-d27.ps1 с соседним build и файлами исходного комплекта, заменить только копию ядра. Из каждой директории запустить `powershell.exe -NoProfile -File .\boot-onyx-d27.ps1 -SessionSec 120 -Cpus 7 -ForceSystem`. Между сериями одинаковая температура, одинаковый сценарий обоев, блокировки и разблокировки. После чистого короткого прогона повторить на 300 с трижды. Любая паника, провал TSENS, отсутствие ответов UI или ошибка записи останавливает переход к нагрузке. Прогнать `python3 tools/onyx_d27_report.py --strict <лог>`. Отдельно проверить реальные нажатия кнопок, касания, регулировку яркости, ассоциацию и трафик Wi-Fi. Без записи разделов.
2. Если primary не KERN_NO_SPACE, не увеличивать лимит. При meta/table исследовать Z_NOWAIT и подготовку метаданных заранее вне pageout. При shared-fail или исчерпании резерва зафиксировать kr, wait и нагрузку, сравнить размещение VM с исходным. Если nil_url остался при чистой RAMFS, проверить создание и доступность системного контейнера SpringBoard для mobile на 24B119 и журнал containermanagerd_system до первого вызова PosterFoundation. Не считать одну временную корреляцию исправлением.
3. Отдельный образ с проверенной сборкой M2V и приватными путями. Сравнить холодный старт по общим меткам, кэш привязать к версии M2V, драйверу и GPU. Только после этого измерять direct scanout, 60/120 Гц и frame pacing. Переносить результаты v59/v60 лишь с новым A/B на 27.2.
4. Следом вести матрицу по функциям. Заряд и датчик батареи с независимой проверкой, сон и пробуждение с TSENS, аудио и микрофон, Wi-Fi reconnect и Bluetooth, вибрация и датчики, камеры, модем. Для каждого фиксировать конкретное железо onyx, зависимость прошивки, тест, лог и откат. Постоянное хранилище и dual boot потребуют отдельного решения пользователя, резервной копии и проверки восстановления. Не переносить таблицы разделов POPSICLE.
