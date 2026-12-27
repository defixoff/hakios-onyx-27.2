#!/bin/bash
# external/redwood/build.sh: the nx789j userland pieces the Apple ID / iCloud port and its anisette use, built on
# Linux for ios/arm64e, into $OBJ (darwin/userland/root26-darwin.sh picks each up when it is present):
#   $OBJ/libhakios-icloud.dylib  the real Apple ID / iCloud / GSA / CloudKit / APNs hooks (nx789j
#                                userland/inject_store26.m); inject.conf loads it into akd accountsd cloudd bird ...
#   $OBJ/redwood_anisetted       the device anisette server on 127.0.0.1:6969 that sapd reads (nx789j
#                                userland/redwood_anisetted.mm), with apple-auth and Mbed-TLS
#
# Sources (fetched): https://github.com/GIT-LINCC/nx789j-hakios-ios26 at 2399474 (its userland/); apple-auth v0.1.3
# 98c862f (MIT) with nx789j's own patches/apple-auth-store-v1-md.patch (adds the uint64 store_dsid
# ProvisioningSession constructor redwood_anisetted uses); Mbed-TLS v3.6.2 (Apache-2.0 OR GPL-2.0-or-later), its
# release tarball, which carries the generated sources a git checkout does not. Nothing of these projects is kept
# here. (onyx, 2026-12-23) Signing in alone, login-only.patch: no FairPlay helper is built and the anisette server's part
# that ran it, with its requests, is taken out; both do nothing without boot-arg apple_id=1; an account's number is not
# logged; what Apple answered (host, path, numbers) is said on the screen's log.
set -euo pipefail
# shellcheck source=../lib.sh
source "$(dirname "${BASH_SOURCE[0]}")/../lib.sh"
ext_need sdk ldid git curl
[ -x "$DARWIN_LD" ] || ext_die "no ld64 at $DARWIN_LD (theos' toolchain, or DARWIN_LD=FILE)"
EXT=${REDWOOD_EXT:-$IOS_REPO/build/external}   # (onyx: beside the other downloads of this tree)
W=$EXT/redwood
mkdir -p "$W" "$OBJ"
AR=$LLVM/llvm-ar

NX_REV=2399474bf91ca7bde0b535b628e609440dfd3cf6        # nx789j-hakios-ios26
AA_REV=98c862f7bebc8283a9b87f1578e703f0765dc81d        # apple-auth v0.1.3
MB_VER=3.6.2
MB_SHA=8b54fb9bcf4d5a7078028e0520acddefb7900b3e66fec7f7175bb5b7d85ccdca

# --- sources ---------------------------------------------------------------
NX=$W/nx789j
ext_git https://github.com/GIT-LINCC/nx789j-hakios-ios26.git "$NX_REV" "$NX" "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/login-only.patch"
US=$NX/userland
AA=$W/apple-auth
ext_git https://github.com/apple-auth/apple-auth.git "$AA_REV" "$AA" "$NX/patches/apple-auth-store-v1-md.patch"
MB_TB=$W/mbedtls-$MB_VER.tar.bz2
ext_file "https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$MB_VER/mbedtls-$MB_VER.tar.bz2" "$MB_SHA" "$MB_TB"
MB=$W/mbedtls
if [ ! -f "$MB/.unpacked" ]; then rm -rf "$MB"; mkdir -p "$MB"; tar -xjf "$MB_TB" -C "$MB" --strip-components=1; : > "$MB/.unpacked"; fi

# The arm64e compile darwin/userland/inj26.sh uses for the other libhakios dylibs (env.sh's $DYN): -arch arm64e brings
# the pointer-authentication ABI, -isysroot the theos iPhoneOS 16.5 SDK, the link through theos' ld64.
CC="xnu-clang -arch arm64e -isysroot $SDK -mios-version-min=16.0 --ld-path=$DARWIN_LD -Os"
CXX="xnu-clang++ -arch arm64e -isysroot $SDK -mios-version-min=16.0 --ld-path=$DARWIN_LD -Os -std=c++20 -DNDEBUG"

# --- 1. libhakios-icloud.dylib (inject_store26.m) --------------------------
# Hooks by Objective-C class/selector name only (no addresses), so the 16.5 SDK builds the same library iOS 27 loads.
$CC -fobjc-arc -fblocks -dynamiclib -install_name /hakios/lib/libhakios-icloud.dylib \
	-framework Foundation -framework CoreFoundation -framework Security -lobjc \
	-Wl,-dead_strip -Wl,-x -o "$OBJ/libhakios-icloud.dylib" "$US/inject_store26.m"
pac_strip "$OBJ/libhakios-icloud.dylib"
"$LDID" -S "$OBJ/libhakios-icloud.dylib"
echo "  libhakios-icloud.dylib: $(stat -c %s "$OBJ/libhakios-icloud.dylib") bytes"

# --- 3. redwood_anisetted (redwood_anisetted.mm + apple-auth + Mbed-TLS) ----
# Mbed-TLS: the release tarball's library/*.c, one static archive (crypto + x509 + tls; redwood needs crypto/x509).
MBOBJ=$W/mbedtls-obj; rm -rf "$MBOBJ"; mkdir -p "$MBOBJ"
for c in "$MB"/library/*.c; do
	$CC -I"$MB/include" -I"$MB/library" -c "$c" -o "$MBOBJ/$(basename "$c" .c).o"
done
"$AR" rcs "$W/libmbed_arm64e.a" "$MBOBJ"/*.o

# apple-auth: the export header CMake's generate_export_header would make (static build -> the macros are empty),
# then the core library's own source list (its CMakeLists' apple_auth target) plus src/store/core.cpp, which holds
# generate_kbsync and is header-only but for crypto:: (already in the core); CMake compiles it only with TestFlight on.
cat > "$AA/include/apple_auth/export.h" <<'EOF'
#ifndef APPLE_AUTH_EXPORT_H
#define APPLE_AUTH_EXPORT_H
#ifdef APPLE_AUTH_STATIC_DEFINE
#  define APPLE_AUTH_EXPORT
#  define APPLE_AUTH_NO_EXPORT
#else
#  define APPLE_AUTH_EXPORT __attribute__((visibility("default")))
#  define APPLE_AUTH_NO_EXPORT __attribute__((visibility("hidden")))
#endif
#ifndef APPLE_AUTH_DEPRECATED
#  define APPLE_AUTH_DEPRECATED __attribute__((__deprecated__))
#endif
#ifndef APPLE_AUTH_DEPRECATED_EXPORT
#  define APPLE_AUTH_DEPRECATED_EXPORT APPLE_AUTH_EXPORT APPLE_AUTH_DEPRECATED
#endif
#ifndef APPLE_AUTH_DEPRECATED_NO_EXPORT
#  define APPLE_AUTH_DEPRECATED_NO_EXPORT APPLE_AUTH_NO_EXPORT APPLE_AUTH_DEPRECATED
#endif
#endif
EOF
AA_SRCS="adi/core adi/key_derivation adi/file_key/mutation adi/state adi/otp adi/mac adi/android adi/parameters adi/provisioning adi/provisioning/mixer adi/provisioning/seed api/c_api crypto/crypto crypto/session_crypto crypto/srp sap/session sap/certificate store/core"
AAOBJ=$W/apple-auth-obj; rm -rf "$AAOBJ"; mkdir -p "$AAOBJ"
for s in $AA_SRCS; do
	$CXX -fvisibility=hidden -fvisibility-inlines-hidden -DAPPLE_AUTH_STATIC_DEFINE \
		-I"$AA/include" -I"$AA/src" -I"$MB/include" \
		-c "$AA/src/$s.cpp" -o "$AAOBJ/$(echo "$s" | tr '/' '_').o"
done
"$AR" rcs "$W/libapple_auth_arm64e.a" "$AAOBJ"/*.o

$CXX -fobjc-arc -I"$AA/include" -I"$MB/include" \
	"$US/redwood_anisetted.mm" "$W/libapple_auth_arm64e.a" "$W/libmbed_arm64e.a" \
	-framework Foundation -framework Security -lobjc \
	-Wl,-dead_strip -Wl,-x -o "$OBJ/redwood_anisetted"
"$LDID" -Cadhoc -S "$OBJ/redwood_anisetted"
echo "  redwood_anisetted: $(stat -c %s "$OBJ/redwood_anisetted") bytes"
