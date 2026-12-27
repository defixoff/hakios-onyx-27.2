#!/bin/bash
set -eo pipefail
umask 077

if [ "$(id -u)" -ne 0 ]; then
	echo "error: must run as root in WSL" >&2
	exit 1
fi

REPO_ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$REPO_ROOT"

mkdir -p "$REPO_ROOT/build"
OUT=$(mktemp -d "$REPO_ROOT/build/onyx-metal27-v2.XXXXXX")
W=$(mktemp -d /root/onyx-metal27-v2.XXXXXX)

export XNU_SRC=/root/xnu-12377-darwin27
export XNUDEPS=/root/xnu-12377-hakios-deps
export THEOS=/root/theos
export IOS=/root/darwin27-24B119
export BOARD=onyx
export OBJ="$W/obj"
export DARWIN_LD=/nonexistent-use-lld

mkdir -p "$OBJ" "$OBJ/src"

# shellcheck source=../darwin/userland/env.sh
source "$REPO_ROOT/darwin/userland/env.sh"
test "$DARWIN_LLD" = 1

V="${M2V_OUT:-/root/m2v-v2/out}"
M="$REPO_ROOT/components/metal/plugin"
T="$W/tree"
BASE_APFS="$REPO_ROOT/build/root26-darwin.apfs"
ORIG_HM="$IOS/root26-darwin-tree/lib/HakiosMetal.bundle/HakiosMetal"
ORIG_TURNIP="$IOS/root26-darwin-tree/lib/libvulkan_freedreno.dylib"
SRC_HM="$M/plugin/HakiosMetalCA.m"

echo "OUT=$OUT"
echo "W=$W"
echo "V=$V"
echo "DARWIN_LLD=$DARWIN_LLD"

# 1. Verify private cache directory fix in HakiosMetalCA.m
SRC_SHA_BEFORE=$(sha256sum "$SRC_HM" | awk '{print $1}')
echo "SRC_SHA_BEFORE=$SRC_SHA_BEFORE"

CACHE_FIX_STATUS="old-cache-control"
if grep -q 'hm_own_cache_dir("/private/var/db/m2v")' "$SRC_HM" \
	&& grep -q '_CS_DARWIN_USER_TEMP_DIR' "$SRC_HM" \
	&& grep -q 'no private m2v cache directory' "$SRC_HM"; then
	CACHE_FIX_STATUS="fixed-private-cache"
fi
echo "CACHE_FIX_STATUS=$CACHE_FIX_STATUS"
if [ "$CACHE_FIX_STATUS" != "fixed-private-cache" ]; then
	echo "error: private m2v cache directory fix missing in $SRC_HM" >&2
	exit 1
fi

# 2. Verify new M2V frontend.o defines all 5 bridge symbols before linking
FRONTEND_SYMS="$OUT/frontend-symbols.txt"
llvm-nm --defined-only "$V/frontend.o" > "$FRONTEND_SYMS"
for sym in open first_problem formats status variant_hook; do
	if ! grep -Eq " [TDSB] _native_bridge_metal_${sym}$" "$FRONTEND_SYMS"; then
		echo "error: missing _native_bridge_metal_${sym} in $V/frontend.o" >&2
		exit 1
	fi
done
echo "FRONTEND_5_SYMS=ok"

# 3. Copy root26-darwin-tree to ext4 temp workspace and check secrets
cp -a "$IOS/root26-darwin-tree" "$T"
if [ -e "$T/fw/network" ] || [ -e "$T/etc/ssh/dropbear_ed25519_host_key" ]; then
	echo "error: secret file present in tree; aborting packaging" >&2
	exit 1
fi

# 4. Build control APFS and verify 107 files against build/root26-darwin.apfs
python3 -B "$REPO_ROOT/tools/apfs/mkapfs.py" -z --plain fw -o "$W/control.apfs" "hakios=$T"

CONTROL_STATUS="unknown"
if cmp -s "$W/control.apfs" "$BASE_APFS"; then
	CONTROL_STATUS="byte-identical"
	echo "CONTROL_APFS=byte-identical"
else
	echo "CONTROL_APFS=byte-diff; running full 7z content and metadata verification"
	EX_CTRL="$W/extract-control"
	EX_BASE="$W/extract-base"
	mkdir "$EX_CTRL" "$EX_BASE"
	7z x -y -o"$EX_CTRL" "$W/control.apfs" > "$OUT/7z-extract-control.log"
	7z x -y -o"$EX_BASE" "$BASE_APFS" > "$OUT/7z-extract-base.log"

	if ! diff -qr --no-dereference "$EX_CTRL" "$EX_BASE" > "$OUT/control-content-diff.txt"; then
		echo "error: control.apfs content differs from $BASE_APFS" >&2
		exit 1
	fi
	CONTROL_STATUS="content-and-meta-identical"
	echo "CONTROL_APFS=content-and-meta-identical"
fi

# 5. Compile and link HakiosMetal with M2V 13d88d6e + AdrenoMetal bfb49d4
# shellcheck disable=SC2086
$DYN -bundle \
	-framework Foundation \
	-framework IOKit \
	-framework IOSurface \
	-framework Metal \
	-framework CoreFoundation \
	-lobjc \
	-I"$M/include" \
	-I"$M/plugin" \
	-o "$OBJ/HakiosMetal" \
	"$SRC_HM" \
	"$M/plugin/ca_paths.c" \
	"$M/out/ios/libhakios-metal.a" \
	"$V/frontend.o" \
	"$V/libadreno_metal_bridge.a" \
	-lc++ -lz -lm \
	-Wl,-dead_strip

pac_strip "$OBJ/HakiosMetal"
"$LDID" -S "$OBJ/HakiosMetal"

FILE_OUT=$(file "$OBJ/HakiosMetal")
echo "FILE_OUT=$FILE_OUT"
echo "$FILE_OUT" | grep -q 'Mach-O 64-bit arm64e (caps: PAC00) bundle'

llvm-nm --defined-only "$OBJ/HakiosMetal" > "$OUT/symbols.txt"
for sym in open first_problem formats status variant_hook; do
	grep -E " [TDSB] _native_bridge_metal_${sym}$" "$OUT/symbols.txt"
done

llvm-nm -u "$OBJ/HakiosMetal" > "$OUT/undef-symbols.txt"
if grep -q '_native_bridge_metal_' "$OUT/undef-symbols.txt"; then
	echo "error: undefined _native_bridge_metal_ symbols remain in $OBJ/HakiosMetal" >&2
	exit 1
fi

llvm-objdump --macho --private-headers "$OBJ/HakiosMetal" > "$OUT/headers.txt"
grep -q 'LC_DYLD_CHAINED_FIXUPS' "$OUT/headers.txt"
grep -q 'LC_CODE_SIGNATURE' "$OUT/headers.txt"

llvm-objdump --macho --dylibs-used "$OBJ/HakiosMetal" > "$OUT/dylibs-used.txt"
if tail -n +2 "$OUT/dylibs-used.txt" | grep -Ev '^[[:space:]]+(/System/Library/|/usr/lib/)'; then
	echo "error: unexpected dylib path in dylibs-used" >&2
	cat "$OUT/dylibs-used.txt" >&2
	exit 1
fi

# 6. Build P1-3 & P1-5 userland dylibs (24B119)
cp "$US"/src/*.c "$OBJ/src/"
cp "$US"/src/*.h "$OBJ/src/"
cp -R "$US/src/board" "$OBJ/src/"
sed -i \
	-e 's/0x1c4bc8dfcUL/0x2274356b8UL/' \
	-e 's/0x1c4cdd3a4UL/0x22757d3fcUL/' \
	-e 's/0x1f1c91480UL/0x2b42c8d38UL/' \
	-e 's/0x1c4f6ab44UL/0x227922350UL/' \
	-e 's/0x1c507e0fcUL/0x2272817c4UL/' \
	-e 's/"SBMainDisplayPolicyAggregator"/"SBPolicyAggregator"/' \
	"$OBJ/src/inject_sb.c"
"$REPO_ROOT/tools/boards.py" gen --out "$OBJ/boards" > /dev/null

# shellcheck disable=SC2086
$DYN -DHAKIOS_IOS27 -DHAKIOS_POSTER_SWITCHER=1 -dynamiclib \
	-install_name /hakios/lib/libhakios-sb.dylib \
	-framework CoreFoundation -framework IOKit -lobjc \
	-F"$SDK/System/Library/PrivateFrameworks" -weak_framework CMPhoto \
	-o "$OBJ/libhakios-sb.dylib" \
	"$OBJ/src/inject_sb.c" -I"$OBJ/boards" \
	"$REPO_ROOT/components/statusbar/inject_statusbar.c" \
	"$REPO_ROOT/darwin/userland/heic_vt.c" \
	"$REPO_ROOT/components/power/sb_lowpower.c" \
	"$REPO_ROOT/components/bluetooth/sb_bluetooth.c"

# shellcheck disable=SC2086
$DYN -dynamiclib -install_name /hakios/lib/libhakios-heicpng.dylib \
	-framework CoreFoundation -framework ImageIO \
	-o "$OBJ/libhakios-heicpng.dylib" \
	"$REPO_ROOT/components/wallpaper/inject_heicpng.c"

# shellcheck disable=SC2086
$DYN -dynamiclib -install_name /hakios/lib/libhakios-storage.dylib \
	-o "$OBJ/libhakios-storage.dylib" \
	"$REPO_ROOT/components/storage/storage_sizes.c"

for f in "$OBJ/libhakios-sb.dylib" "$OBJ/libhakios-heicpng.dylib" "$OBJ/libhakios-storage.dylib"; do
	pac_strip "$f"
	"$LDID" -S "$f"
	echo "  $(basename "$f"): $(file -b "$f" | cut -c1-70)"
	file "$f" | grep -q 'Mach-O 64-bit arm64e (caps: PAC00) dynamically linked shared library'
done

# 7. Install updated binaries and inject.conf entries into candidate tree
install -m 0755 "$OBJ/HakiosMetal" "$OUT/HakiosMetal"
install -m 0755 "$OBJ/HakiosMetal" "$T/lib/HakiosMetal.bundle/HakiosMetal"
install -m 0755 "$OBJ/libhakios-sb.dylib" "$T/lib/libhakios-sb.dylib"
install -m 0755 "$OBJ/libhakios-heicpng.dylib" "$T/lib/libhakios-heicpng.dylib"
install -m 0755 "$OBJ/libhakios-storage.dylib" "$T/lib/libhakios-storage.dylib"

grep -qx '/hakios/lib/libhakios-heicpng.dylib PosterBoard PhotosPosterProvider' "$T/etc/inject.conf" \
	|| echo '/hakios/lib/libhakios-heicpng.dylib PosterBoard PhotosPosterProvider' >> "$T/etc/inject.conf"
grep -qx '/hakios/lib/libhakios-storage.dylib spaceattributiond' "$T/etc/inject.conf" \
	|| echo '/hakios/lib/libhakios-storage.dylib spaceattributiond' >> "$T/etc/inject.conf"

# 8. Package candidate APFS and verify integrity
python3 -B "$REPO_ROOT/tools/apfs/mkapfs.py" -z --plain fw -o "$W/new.apfs" "hakios=$T"

7z x -so "$W/new.apfs" lib/HakiosMetal.bundle/HakiosMetal | cmp - "$OUT/HakiosMetal"
7z x -so "$W/new.apfs" lib/libvulkan_freedreno.dylib | cmp - "$ORIG_TURNIP"
7z x -so "$W/new.apfs" lib/libhakios-sb.dylib | cmp - "$OBJ/libhakios-sb.dylib"
7z x -so "$W/new.apfs" lib/libhakios-heicpng.dylib | cmp - "$OBJ/libhakios-heicpng.dylib"
7z x -so "$W/new.apfs" lib/libhakios-storage.dylib | cmp - "$OBJ/libhakios-storage.dylib"

cp "$W/new.apfs" "$OUT/root26-darwin.apfs"

sha256sum \
	"$SRC_HM" \
	"$M/out/ios/libhakios-metal.a" \
	"$V/frontend.o" \
	"$V/libadreno_metal_bridge.a" \
	"$ORIG_TURNIP" \
	"$OUT/HakiosMetal" \
	"$OBJ/libhakios-sb.dylib" \
	"$OBJ/libhakios-heicpng.dylib" \
	"$OBJ/libhakios-storage.dylib" \
	"$BASE_APFS" \
	"$OUT/root26-darwin.apfs" > "$OUT/SHA256SUMS"

echo "DONE: $OUT/root26-darwin.apfs"
echo "DONE: $OUT/HakiosMetal"
echo "DONE: $OUT/SHA256SUMS"
