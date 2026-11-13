#!/bin/sh
cd "$(dirname "$0")"

EXTRA_FLAGS="-O2 -DNDEBUG -I../Core/Public"

if [ -d "/usr/include/wine/wine/windows" ]; then
    EXTRA_FLAGS="$EXTRA_FLAGS -I/usr/include/wine/wine/windows"
fi

if [ -f ../../../../../Build/BatchFiles/RunUBT.sh ]; then
    OUT_DIR=../../../../../Binaries/Win64/UnrealBuildAccelerator/x64
else
    OUT_DIR=../../Binaries/Win64/UnrealBuildAccelerator/x64
fi
mkdir -p "$OUT_DIR"

winegcc -shared -m64 -Wno-changes-meaning $EXTRA_FLAGS UbaWineWindows.cpp UbaWineLinux.cpp UbaWineFileSystemLinux.cpp UbaWineWindows.def -o "$OUT_DIR/UbaWine.dll.so"