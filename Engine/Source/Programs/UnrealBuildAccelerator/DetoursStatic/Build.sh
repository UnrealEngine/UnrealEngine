#!/usr/bin/env bash
#
# Compile UbaStaticStub.S and produce the raw blob binary.
#
# Output lands at:
#   Engine/Binaries/Linux/UnrealBuildAccelerator/UbaStaticStub.bin
#
# UbaStaticPatcher reads this file at runtime, finds the sentinel
# 0xDEADBEEFCAFEBABE in it, and embeds the bytes into the target ELF
# after patching the sentinel to the target's original e_entry.
#
# Run manually whenever the .S source changes. The .bin is checked in
# to p4 alongside the other UBA Linux binaries.
#
# Invoke from Linux (or WSL):
#   bash Build.sh
#
# Environment overrides:
#   CLANG, CLANGXX, LD, OBJCOPY, LLVMNM  — toolchain paths
#     (default: AOSP prebuilt clang under ~/git/android/prebuilts/clang/;
#      set to system clang/lld/llvm binaries for a clean-machine build —
#      see Readme.txt).

set -euo pipefail

script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
engine_root=$(cd -- "$script_dir/../../../../.." && pwd)

src_s="$script_dir/UbaStaticStub.S"
src_cpp="$script_dir/UbaStaticStubCore.cpp"
core_private="$engine_root/Engine/Source/Programs/UnrealBuildAccelerator/Core/Private"
detours_private="$engine_root/Engine/Source/Programs/UnrealBuildAccelerator/Detours/Private"
src_hash="$core_private/UbaHash.cpp"
# Shared UBA core sources compiled into the stub. These provide MemoryBlock,
# Futex, CriticalSection, ReaderWriterLock, ParkingLot primitives used by
# DirectoryTable / MappedFileTable.
src_shared_core=(
    "$core_private/UbaMemory.cpp"
    "$core_private/UbaParkingLot.cpp"
    "$core_private/UbaStringBuffer.cpp"
    "$core_private/UbaSynchronization.cpp"
    "$detours_private/UbaDetoursFileMappingTable.cpp"
    "$detours_private/UbaDetoursShared.cpp"
)
# Intentionally NOT compiled for the stub:
#   - UbaSharedMemoryView.cpp — Linux impl is a stub; Rpc_*SharedMemory paths
#     in UbaDetoursFileMappingTable.cpp are Windows-only in practice.
#   - UbaEvent.cpp — pulls UbaEventPThread.inl which drags pthread types. The
#     stub provides its own SharedEvent::Set / SharedEvent::IsSet (tag-3 only)
#     since the session creates EventFutex for static-detoured children.
# BLAKE3 is recompiled from source (not the prebuilt libBLAKE3.a) with
# all SIMD variants disabled. Reason: the prebuilt .a contains the
# CPUID-based dispatcher in blake3_dispatch.c which reads a file-scope
# static `g_cpu_features = UNDEFINED (0x40000000)`. That sentinel lives
# in `.data`. When our linker script (UbaStaticStub.ld) packs
# .data into .text and `objcopy -O binary --only-section=.text` extracts
# the blob, the merge has worked fine at low stub_base addresses but
# failed reproducibly at high addresses (e.g. Go `compile` at 0x15d4000)
# with SIGSEGV/SI_KERNEL — suggesting an address-dependent resolution
# of something in the SIMD dispatcher or its embedded constants.
# Forcing the portable-only path (no g_cpu_features read, no SIMD
# dispatcher, no per-variant .rodata) eliminates the class of bugs.
blake3_inc="$engine_root/Engine/Source/ThirdParty/BLAKE3/1.3.1/c"
blake3_srcs=(
    "$blake3_inc/blake3.c"
    "$blake3_inc/blake3_dispatch.c"
    "$blake3_inc/blake3_portable.c"
)
# Defines that stub out each SIMD compile target inside blake3_dispatch.c.
# With all three NO_* set, the dispatcher's tail-jumps reduce to a single
# fall-through into the portable path and `g_cpu_features` is never read.
BLAKE3_NO_SIMD=(
    -DBLAKE3_NO_AVX512
    -DBLAKE3_NO_AVX2
    -DBLAKE3_NO_SSE41
    -DBLAKE3_NO_SSE2
    -DBLAKE3_USE_NEON=0
)
out_dir="$engine_root/Engine/Binaries/Linux/UnrealBuildAccelerator"
out_bin="$out_dir/UbaStaticStub.bin"

CLANG=${CLANG:-/home/honk/git/android/prebuilts/clang/host/linux-x86/clang-r547379/bin/clang}
CLANGXX=${CLANGXX:-/home/honk/git/android/prebuilts/clang/host/linux-x86/clang-r547379/bin/clang++}
LD=${LD:-/home/honk/git/android/prebuilts/clang/host/linux-x86/clang-r547379/bin/ld.lld}
OBJCOPY=${OBJCOPY:-/home/honk/git/android/prebuilts/clang/host/linux-x86/clang-r547379/bin/llvm-objcopy}
LLVMNM=${LLVMNM:-/home/honk/git/android/prebuilts/clang/host/linux-x86/clang-r547379/bin/llvm-nm}

for tool in "$CLANG" "$CLANGXX" "$LD" "$OBJCOPY"; do
    if [[ ! -x "$tool" ]]; then
        echo "ERROR: missing tool: $tool" >&2
        exit 1
    fi
done

mkdir -p "$out_dir"

tmp=$(mktemp -d)
if [[ "${STUB_KEEP_TMP:-0}" != "1" ]]; then
    trap 'rm -rf "$tmp"' EXIT
else
    echo "=== keeping tmp dir: $tmp ==="
fi

obj_s="$tmp/stub_entry.o"
obj_cpp="$tmp/stub_core.o"
obj_hash="$tmp/uba_hash.o"
elf="$tmp/stub.elf"

CFLAGS_COMMON=(
    -O2 -nostdlib -ffreestanding -fPIC -fno-stack-protector
    -mno-red-zone -fno-asynchronous-unwind-tables -fno-unwind-tables
    -fvisibility=hidden -fno-plt -Wa,--noexecstack
    # SSE kept ON so libstdc++ headers parse (they need long double etc.),
    # but force the compiler to emit a stack-realign prologue on every
    # function. This prevents the GPF we previously saw on `movaps` when
    # the Go syscall bridge re-entered the stub with a rsp that wasn't
    # 16-byte aligned. Also lie about incoming alignment so the compiler
    # doesn't assume 16-byte from the call site.
    -mstackrealign
    # Signal to shared UBA headers that they're being pulled into the
    # freestanding stub — gate heavy methods behind `#if !UBA_STUB_BUILD`.
    -DUBA_STUB_BUILD=1
    # Turn on the pretty detour log that LD_PRELOAD builds emit
    # (DEBUG_LOG_DETOURED / DEBUG_LOG_TRUE / DEBUG_LOG_PIPE) — not tied to
    # UBA_DEBUG so we don't drag in the full assert machinery.
    -DUBA_DEBUG_LOG_ENABLED=1
)

# C++-specific: disable exceptions, RTTI, and thread-safe statics so no
# glibc/libstdc++ symbols sneak in.
CXXFLAGS_STUB=(
    -std=c++20 -nostdlib++ -fno-exceptions -fno-rtti
    -fno-threadsafe-statics
)

echo "=== assemble entry ==="
"$CLANG" "${CFLAGS_COMMON[@]}" -c "$src_s" -o "$obj_s"

echo "=== compile core (c++) ==="
# UBA headers we want to share live under Engine/Source/Programs/UnrealBuildAccelerator/{Core,Common,Detours}/Public
UBA_INCLUDES=(
    -DPLATFORM_LINUX=1 -DPLATFORM_WINDOWS=0 -DPLATFORM_MAC=0
    -I"$engine_root/Engine/Source/Programs/UnrealBuildAccelerator/Core/Public"
    -I"$engine_root/Engine/Source/Programs/UnrealBuildAccelerator/Detours/Private"
    -I"$blake3_inc"
)
"$CLANGXX" "${CFLAGS_COMMON[@]}" "${CXXFLAGS_STUB[@]}" "${UBA_INCLUDES[@]}" -Wall -Werror -c "$src_cpp" -o "$obj_cpp"

echo "=== compile UbaHash.cpp (shared) ==="
"$CLANGXX" "${CFLAGS_COMMON[@]}" "${CXXFLAGS_STUB[@]}" "${UBA_INCLUDES[@]}" -Wall -Werror -c "$src_hash" -o "$obj_hash"

shared_core_objs=()
for src in "${src_shared_core[@]}"; do
    base=$(basename "$src" .cpp)
    out="$tmp/${base}.o"
    echo "=== compile $base.cpp (shared core) ==="
    "$CLANGXX" "${CFLAGS_COMMON[@]}" "${CXXFLAGS_STUB[@]}" "${UBA_INCLUDES[@]}" -Wall -c "$src" -o "$out"
    shared_core_objs+=("$out")
done

# BLAKE3 recompiled portable-only.
blake3_objs=()
for src in "${blake3_srcs[@]}"; do
    base=$(basename "$src" .c)
    out="$tmp/blake3_${base}.o"
    echo "=== compile BLAKE3 $base.c (portable-only) ==="
    "$CLANG" "${CFLAGS_COMMON[@]}" "${BLAKE3_NO_SIMD[@]}" -I"$blake3_inc" -Wall -c "$src" -o "$out"
    blake3_objs+=("$out")
done

echo "=== link (self-contained shared + custom script) ==="
"$LD" \
    -shared -Bsymbolic --no-dynamic-linker -nostdlib -z noexecstack \
    -e 0 \
    -T "$script_dir/UbaStaticStub.ld" \
    -o "$elf" "$obj_s" "$obj_cpp" "$obj_hash" \
    "${shared_core_objs[@]}" "${blake3_objs[@]}"

echo "=== verify uba_detour_init at offset 0 within .text ==="
if [[ -x "$LLVMNM" ]]; then
    init_off=$("$LLVMNM" "$elf" | awk '$3 == "uba_detour_init" { print $1 }' | head -1)
    text_addr=$("$OBJCOPY" --dump-section .text=/dev/null "$elf" 2>&1 >/dev/null || true)
    echo "  uba_detour_init virtual address: 0x${init_off}"
    echo "=== unresolved externs in final ELF ==="
    "$LLVMNM" -u "$elf" || true
fi

echo "=== extract raw .text bytes ==="
"$OBJCOPY" -O binary --only-section=.text "$elf" "$out_bin"

blob_size=$(stat -c '%s' "$out_bin")
echo "=== blob size: $blob_size bytes → $out_bin ==="

# Find the sentinel and report its byte offset, so a human can verify
# the patcher and this script agree on where to rewrite.
sentinel_hex="bebafecaefbeadde"  # 0xDEADBEEFCAFEBABE little-endian
sentinel_off=$(python3 - <<PY
import sys
data = open("$out_bin", "rb").read()
target = bytes.fromhex("$sentinel_hex")
idx = data.find(target)
print(idx)
PY
)

if [[ "$sentinel_off" == "-1" ]]; then
    echo "ERROR: sentinel 0xDEADBEEFCAFEBABE not found in blob" >&2
    exit 2
fi

echo "=== sentinel at byte offset $sentinel_off ==="
echo "=== done ==="
