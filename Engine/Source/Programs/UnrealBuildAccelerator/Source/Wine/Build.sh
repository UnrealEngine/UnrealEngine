#!/bin/sh
cd "$(dirname "$0")"

EXTRA_FLAGS="-O2 -DNDEBUG -I../Core/Public"

if [ -d "/usr/include/wine/wine/windows" ]; then
    EXTRA_FLAGS="$EXTRA_FLAGS -I/usr/include/wine/wine/windows"
fi

case "$(uname -m)" in
    aarch64|arm64)
        ARCH_FLAGS=""
        ARCH_DIR="arm64"
        ;;
    x86_64)
        ARCH_FLAGS="-m64"
        ARCH_DIR="x64"
        ;;
    *)
        echo "Unsupported architecture: $(uname -m)" >&2
        exit 1
        ;;
esac

if [ -f ../../../../../Build/BatchFiles/RunUBT.sh ]; then
    OUT_DIR=../../../../../Binaries/Win64/UnrealBuildAccelerator/$ARCH_DIR
else
    OUT_DIR=../../Binaries/Win64/UnrealBuildAccelerator/$ARCH_DIR
fi
mkdir -p "$OUT_DIR"

winegcc -shared $ARCH_FLAGS -Wno-changes-meaning $EXTRA_FLAGS UbaWineWindows.cpp UbaWineLinux.cpp UbaWineFileSystemLinux.cpp UbaWineWindows.def -o "$OUT_DIR/UbaWine.dll.so"