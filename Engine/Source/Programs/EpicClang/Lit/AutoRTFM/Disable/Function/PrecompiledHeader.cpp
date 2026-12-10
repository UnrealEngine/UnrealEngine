// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -c -x c++-header %S/Inputs/PrecompiledHeader.h -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -emit-pch -o %t.x64.pch 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -c -x c++-header %S/Inputs/PrecompiledHeader.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -emit-pch -o %t.aarch64.pch 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeader.h /O2 -Xclang -emit-pch -o %t.win.pch 2>&1 | FileCheck %s %filecheck_options

// Building a precompiled header reports the violations in the bodies it
// contains, so they are caught once at that build rather than once in every
// translation unit that includes it.
//
// This file compiles nothing of its own; the RUN lines build
// Inputs/PrecompiledHeader.h.

// CHECK:      error:{{.*}}call to AutoRTFM-disabled function 'Disabled' from AutoRTFM-enabled function 'CallsDisabled'
// CHECK:      note:{{.*}}declaration of AutoRTFM-disabled function 'Disabled' here

// The enabled-to-enabled call in the same header must not be reported, so this
// is the only error.
// CHECK:      1 error generated.
