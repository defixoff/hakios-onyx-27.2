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
OUT=$(mktemp -d "$REPO_ROOT/build/onyx-metal27.XXXXXX")
W=$(mktemp -d /root/onyx-metal27.XXXXXX)

export XNU_SRC=/root/xnu-12377-darwin27
export XNUDEPS=/root/xnu-12377-hakios-deps
export THEOS=/root/theos
export IOS=/root/darwin27-24B119
export BOARD=onyx
export OBJ="$W/obj"
export DARWIN_LD=/nonexistent-use-lld

mkdir "$OBJ"

# shellcheck source=../darwin/userland/env.sh
source "$REPO_ROOT/darwin/userland/env.sh"
test "$DARWIN_LLD" = 1

V=/root/metroid-kern/xnu-deps/build/m2v/out
M="$REPO_ROOT/components/metal/plugin"
T="$W/tree"
BASE_APFS="$REPO_ROOT/build/root26-darwin.apfs"
ORIG_HM="$IOS/root26-darwin-tree/lib/HakiosMetal.bundle/HakiosMetal"
ORIG_TURNIP="$IOS/root26-darwin-tree/lib/libvulkan_freedreno.dylib"
SRC_HM="$M/plugin/HakiosMetalCA.m"

echo "OUT=$OUT"
echo "W=$W"
echo "DARWIN_LLD=$DARWIN_LLD"
echo "DYN=$DYN"

# 1. Record source SHA256 before build and detect private cache directory fix
SRC_SHA_BEFORE=$(sha256sum "$SRC_HM" | awk '{print $1}')
echo "SRC_SHA_BEFORE=$SRC_SHA_BEFORE"

CACHE_FIX_STATUS="old-cache-control"
if grep -q 'hm_own_cache_dir("/private/var/db/m2v")' "$SRC_HM" \
	&& grep -q '_CS_DARWIN_USER_TEMP_DIR' "$SRC_HM" \
	&& grep -q 'no private m2v cache directory' "$SRC_HM"; then
	CACHE_FIX_STATUS="fixed-private-cache"
fi
echo "CACHE_FIX_STATUS=$CACHE_FIX_STATUS"

# 2. Verify M2V frontend.o defines all 5 bridge symbols before linking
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
	echo "error: secret file present in tree (fw/network or etc/ssh/dropbear_ed25519_host_key); aborting packaging" >&2
	exit 1
fi

# 4. Build control APFS and compare with build/root26-darwin.apfs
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
		echo "error: control.apfs content differs from $BASE_APFS (see $OUT/control-content-diff.txt)" >&2
		CONTROL_STATUS="content-mismatch"
	else
		7z l -slt "$W/control.apfs" > "$OUT/control-slt.txt"
		7z l -slt "$BASE_APFS" > "$OUT/base-slt.txt"
		python3 - "$OUT/control-slt.txt" "$OUT/base-slt.txt" > "$OUT/control-meta-diff.txt" <<'PY'
import sys

def parse_slt(path):
    entries = {}
    cur = {}
    in_list = False
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for raw in f:
            line = raw.rstrip("\r\n")
            if line == "----------":
                in_list = True
                continue
            if not in_list:
                continue
            if not line:
                if "Path" in cur:
                    entries[cur["Path"]] = cur
                cur = {}
                continue
            if " = " in line:
                k, v = line.split(" = ", 1)
                cur[k] = v
    if "Path" in cur:
        entries[cur["Path"]] = cur
    return entries

a = parse_slt(sys.argv[1])
b = parse_slt(sys.argv[2])
keys_to_check = ("Folder", "Size", "Mode", "User", "Group", "Symbolic Link", "Attributes")
diffs = []
all_paths = sorted(set(a) | set(b))
for p in all_paths:
    if p not in a:
        diffs.append(f"MISSING_IN_CTRL: {p}")
        continue
    if p not in b:
        diffs.append(f"EXTRA_IN_CTRL: {p}")
        continue
    for k in keys_to_check:
        va = a[p].get(k, "")
        vb = b[p].get(k, "")
        if va != vb:
            diffs.append(f"META_DIFF {p} [{k}]: ctrl={va!r} base={vb!r}")
if diffs:
    print("\n".join(diffs))
    sys.exit(1)
print("META_OK: all paths, sizes, modes, owners, and symlinks match")
PY
		if [ $? -eq 0 ] && diff -qr --no-dereference "$EX_CTRL/fw" "$EX_BASE/fw" > /dev/null; then
			CONTROL_STATUS="content-and-meta-identical"
			echo "CONTROL_APFS=content-and-meta-identical"
		else
			CONTROL_STATUS="meta-mismatch"
			echo "error: control.apfs metadata differs from $BASE_APFS (see $OUT/control-meta-diff.txt)" >&2
		fi
	fi
fi

# 5. Compile and link HakiosMetal with M2V (Variant B)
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

# Verify source did not change during build
SRC_SHA_AFTER=$(sha256sum "$SRC_HM" | awk '{print $1}')
echo "SRC_SHA_AFTER=$SRC_SHA_AFTER"
if [ "$SRC_SHA_BEFORE" != "$SRC_SHA_AFTER" ]; then
	echo "error: $SRC_HM changed during build ($SRC_SHA_BEFORE -> $SRC_SHA_AFTER)" >&2
	exit 1
fi

# 6. Verify Mach-O type, PAC00, symbols, load commands, and dylibs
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
	grep '_native_bridge_metal_' "$OUT/undef-symbols.txt" >&2
	exit 1
fi

llvm-objdump --macho --private-headers "$OBJ/HakiosMetal" > "$OUT/headers.txt"
grep -q 'LC_DYLD_CHAINED_FIXUPS' "$OUT/headers.txt"
grep -q 'LC_CODE_SIGNATURE' "$OUT/headers.txt"

llvm-objdump --macho --dylibs-used "$OBJ/HakiosMetal" > "$OUT/dylibs-used.txt"
llvm-objdump --macho --dylibs-used "$ORIG_HM" > "$OUT/dylibs-orig.txt"
if tail -n +2 "$OUT/dylibs-used.txt" | grep -Ev '^[[:space:]]+(/System/Library/|/usr/lib/)'; then
	echo "error: unexpected dylib path in dylibs-used" >&2
	cat "$OUT/dylibs-used.txt" >&2
	exit 1
fi
diff -u <(tail -n +2 "$OUT/dylibs-orig.txt" | sort) <(tail -n +2 "$OUT/dylibs-used.txt" | sort) > "$OUT/dylibs-diff.txt" || true

# Export standalone HakiosMetal module to OUT
install -m 0755 "$OBJ/HakiosMetal" "$OUT/HakiosMetal"

# 7. Package candidate APFS only if control verification succeeded
if [ "$CONTROL_STATUS" != "byte-identical" ] && [ "$CONTROL_STATUS" != "content-and-meta-identical" ]; then
	echo "error: control APFS check failed ($CONTROL_STATUS); refusing to emit candidate APFS" >&2
	exit 1
fi

install -m 0755 "$OUT/HakiosMetal" "$T/lib/HakiosMetal.bundle/HakiosMetal"

python3 -B "$REPO_ROOT/tools/apfs/mkapfs.py" -z --plain fw -o "$W/new.apfs" "hakios=$T"

7z x -so "$W/new.apfs" lib/HakiosMetal.bundle/HakiosMetal | cmp - "$OUT/HakiosMetal"
7z x -so "$W/new.apfs" lib/libvulkan_freedreno.dylib | cmp - "$ORIG_TURNIP"

cp "$W/new.apfs" "$OUT/root26-darwin.apfs"

sha256sum \
	"$SRC_HM" \
	"$M/out/ios/libhakios-metal.a" \
	"$V/frontend.o" \
	"$V/libadreno_metal_bridge.a" \
	"$ORIG_TURNIP" \
	"$OUT/HakiosMetal" \
	"$BASE_APFS" \
	"$OUT/root26-darwin.apfs" > "$OUT/SHA256SUMS"

echo "DONE: $OUT/root26-darwin.apfs"
echo "DONE: $OUT/HakiosMetal"
echo "DONE: $OUT/SHA256SUMS"
