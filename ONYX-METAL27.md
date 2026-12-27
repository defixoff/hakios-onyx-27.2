# Воспроизводимый кандидат Metal для Darwin 27.2 на onyx

## Результат 20 декабря 2026 года

[Скрипт](tools/onyx-metal27-candidate.sh) собрал [кандидат APFS](build/onyx-metal27.5LDAtS/root26-darwin.apfs) размером 25 776 128 байт. SHA256 `c49430c32b313ce4bfa9b60a3e1376f2db86149ac7568c4b9cb5b889924fc0e8`. [Модуль](build/onyx-metal27.5LDAtS/HakiosMetal) весит 26 869 312 байт. [Контрольные суммы](build/onyx-metal27.5LDAtS/SHA256SUMS) включают использованные объекты M2V. Каталог onyx-metal27.zSmrAu относится к незавершённой попытке, рабочий результат лежит в onyx-metal27.5LDAtS.

* При восстановлении контрольного контейнера из WSL полный образ отличался побайтно. Извлечённые файлы и проверенные метаданные совпали. Дополнительное сравнение штатного и итогового APFS по 107 путям и SHA256 извлечённого содержимого выявило одно изменение, `lib/HakiosMetal.bundle/HakiosMetal`. Встроенный Turnip имеет прежний SHA256 `4cc7d2a2efcefb756faf990c90ba7b4685c498747b89a0925d9c2095e782dfd6`.
* В модуле есть пять определений M2V и команды LC_DYLD_CHAINED_FIXUPS, LC_CODE_SIGNATURE. Дополнительная зависимость /usr/lib/libz.1.dylib найдена в таблицах образов обоих локальных кэшей dyld и dyld-strip для 24B119. Это статическая проверка. Фактическая загрузка плагина в backboardd и iconservicesagent требует прогона.
* В сборку вошли приватный каталог кэша и мост M2V от 20 декабря. Turnip остался от 7 декабря. Возможны несовпадения версий. Изменения поведения нельзя приписывать одному исправлению каталога.
* Для приёмки использовать варианты A, B и C из [плана P0](PORT-ONYX-P0.md). Сравнение B и C оставляет одно ядро. При проблеме C вернуться к штатному root и тому же ядру. Проверить, что у iconservicesagent действительно создано устройство M2V, поскольку одно отсутствие PermissionDenied этого не доказывает.

Дополнение к [PORT-ONYX-P0.md](PORT-ONYX-P0.md). Отдельная задача для исполнителя сборки. Не редактировать исходники P0.1–3. Только новый tools/onyx-metal27-candidate.sh и собственный новый каталог build/onyx-metal27.XXXXXX. Не запускать на телефоне. Не менять старые образы и деревья WSL.

## Основание и входы

Штатный darwin/userland/metal.sh:28–37 оставляет weak imports. В [ios-hyper, metal27.sh](https://github.com/melvincarroz/ios-hyper/blob/aae0eb9a1d82a385d076d07f4d13fe14fef70aec/darwin/userland/metal27.sh) нужная для iOS 27 схема линковки arm64 + ld64.lld с chained fixups и M2V. Рабочий /root/darwin27-24B119/obj/HakiosMetal имеет тип arm64e PAC00, определяет _native_bridge_metal_open. Локальный /root/ref/ios-hyper имеет другой SHA 22771e1, только для чтения. Не запускать его автоматический rebuild.

Базовый build/root26-darwin.apfs имеет SHA256 de196c977f6918b679a9fe28afdc25aad1fb7c0174c7e2a8ee0a45696d2f4fb6. Для /root/darwin27-24B119/root26-darwin-tree подтверждены 107 совпадающих элементов по имени и длине, побайтно совпали init, var.skel, wpss.b06, libhakios-sb.dylib, HakiosMetal и libvulkan_freedreno.dylib. Ранее сделанный /root/darwin27-24B119/root26-darwin.apfs с другим хешем не использовать. Собрать контрольную копию из дерева и проверить, прежде чем заменять модуль.

## Реализация

1. Создать bash-скрипт, set -eo pipefail, umask 077. Работать в WSL от root, сохранять пути в кавычках. Определять корень из BASH_SOURCE. Создать OUT через mktemp -d "$PWD/build/onyx-metal27.XXXXXX", временный W через mktemp -d /root/onyx-metal27.XXXXXX на ext4. Не сохранять образы в общем доступе при наличии fw/network или etc/ssh/dropbear_ed25519_host_key, прекратить упаковку в этом случае. Не запускать root26-darwin.sh, он меняет IOS. Не использовать rm -rf, git restore или reset. Не менять соседние каталоги.

2. В скрипте использовать существующие объекты без модификации. Исходник компонента берётся из текущего darwin-27.2, исполнитель P0 владеет им. Сохранить его SHA256 до и после сборки и проверить, что исходник не менялся по ходу команды. Отметить результат как исправленный кэш только при наличии кода приватного каталога. Если имеется лишь исходный вариант, собрать вариант для контроля, явно указать, что там старый код. Повторный запуск скрипта делает новый каталог.

```bash
export XNU_SRC=/root/xnu-12377-darwin27 XNUDEPS=/root/xnu-12377-hakios-deps THEOS=/root/theos
export IOS=/root/darwin27-24B119 BOARD=onyx OBJ="$W/obj" DARWIN_LD=/nonexistent-use-lld
mkdir "$OBJ"
source darwin/userland/env.sh
test "$DARWIN_LLD" = 1
V=/root/metroid-kern/xnu-deps/build/m2v/out
M=$PWD/components/metal/plugin
T="$W/tree"
cp -a "$IOS/root26-darwin-tree" "$T"
python3 -B tools/apfs/mkapfs.py -z --plain fw -o "$W/control.apfs" hakios="$T"
cmp "$W/control.apfs" build/root26-darwin.apfs
```

Если cmp не совпал, разрешён другой уровень сжатия только при полном сравнении содержимого. Извлечь оба через 7z x в ДВА НОВЫХ каталога внутри W и сравнить diff -qr --no-dereference, нормализовать только документированные различия метаданных APFS, не содержимое. Проверить права, владельца, symlinks по 7z l -slt, неизменность fw. Если не подтверждено, довести линковку, не выдавать новый APFS как готовый.

3. Не использовать бинарник iOS 16.5. Использовать два объекта моста от onyx для варианта B. Это новая версия M2V, самостоятельное изменение относительно 7 декабря. Нельзя приписывать весь эффект кэшу. Подтвердить наличие пяти определений в frontend.o и в результате, исключить символы U. Взять локальную arm64 библиотеку 7 декабря, compiler.o по nm не требует nir/ir3. При неопределённом символе установить точную зависимость. Не маскировать ошибку разрешением неопределённых символов. Не подменять библиотеку POPSICLE. При необходимости использовать -Wl,-u,_native_bridge_metal_open и аналогично для остальных четырёх, если dead_strip их убрал. Рецепт на основе darwin/userland/env.sh:45–52,73–82

```bash
$DYN -bundle -framework Foundation -framework IOKit -framework IOSurface -framework Metal -framework CoreFoundation -lobjc \
  -I"$M/include" -I"$M/plugin" -o "$OBJ/HakiosMetal" "$M/plugin/HakiosMetalCA.m" "$M/plugin/ca_paths.c" \
  "$M/out/ios/libhakios-metal.a" "$V/frontend.o" "$V/libadreno_metal_bridge.a" -lc++ -lz -lm -Wl,-dead_strip
pac_strip "$OBJ/HakiosMetal"
"$LDID" -S "$OBJ/HakiosMetal"
file "$OBJ/HakiosMetal"
llvm-nm --defined-only "$OBJ/HakiosMetal" > "$OUT/symbols.txt"
for sym in open first_problem formats status variant_hook; do
  grep -E " [TDSB] _native_bridge_metal_${sym}$" "$OUT/symbols.txt"
done
llvm-objdump --macho --private-headers "$OBJ/HakiosMetal" > "$OUT/headers.txt"
grep LC_DYLD_CHAINED_FIXUPS "$OUT/headers.txt"
grep LC_CODE_SIGNATURE "$OUT/headers.txt"
```

Проверить file arm64e PAC00 и сравнить llvm-objdump --macho --dylibs-used с исходным модулем, исключить неожиданные пути хоста. Экспортировать отдельный модуль в OUT. Заменить только T/lib/HakiosMetal.bundle/HakiosMetal через install -m 0755, исходный Turnip оставить. По darwin/userland/root26-darwin.sh:622 выполнить

```bash
python3 -B tools/apfs/mkapfs.py -z --plain fw -o "$W/new.apfs" hakios="$T"
7z x -so "$W/new.apfs" lib/HakiosMetal.bundle/HakiosMetal | cmp - "$OBJ/HakiosMetal"
7z x -so "$W/new.apfs" lib/libvulkan_freedreno.dylib | cmp - "$IOS/root26-darwin-tree/lib/libvulkan_freedreno.dylib"
cp "$W/new.apfs" "$OUT/root26-darwin.apfs"
sha256sum "$M/plugin/HakiosMetalCA.m" "$M/out/ios/libhakios-metal.a" "$V/frontend.o" "$V/libadreno_metal_bridge.a" "$OBJ/HakiosMetal" build/root26-darwin.apfs "$OUT/root26-darwin.apfs" > "$OUT/SHA256SUMS"
```

Сохранить в SHA256SUMS постоянный путь на копию модуля в OUT вместо временного OBJ. Включить хеш исходного Turnip. Проверки из корня darwin-27.2 в WSL

```bash
bash -n tools/onyx-metal27-candidate.sh
bash tools/onyx-metal27-candidate.sh
```

В отчёте указать путь кандидата, статус сравнения, флаги, пять символов, наличие исправления приватного каталога, риски совместимости M2V со старым Turnip и отсутствие прогона на телефоне. Этот образ тестируется отдельно на штатном ядре после стабилизации RAMFS. Не подменять запуск по умолчанию.
