#!/bin/sh
cd "$(dirname "$0")"
winegcc -shared -m64 UbaWineWindows.cpp UbaWineLinux.cpp UbaWineWindows.def -o ../../../../Binaries/Win64/UnrealBuildAccelerator/x64/UbaWine.dll.so