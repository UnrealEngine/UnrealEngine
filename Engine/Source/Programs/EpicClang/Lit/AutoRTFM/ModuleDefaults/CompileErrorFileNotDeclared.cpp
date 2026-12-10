// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: echo enable AutoRTFM %autortfm_public_dir > %t.adm
// RUN: not clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm -Xclang -autortfm-module-defaults -Xclang %t.adm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_x64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-error=autortfm-undeclared-default-mode %linux_x64_options -S -emit-llvm -O0 -o - %s

// Asking for the default mode of a declaration in a file that no declared module
// owns is a build-system error, not a source error: the compiler has been handed
// a description of what this translation unit can see, and this file is not in
// it.

#include "AutoRTFM.h"

void DeclaredInAnUndeclaredFile() {}

// CHECK: error: no AutoRTFM module default mode is declared for '{{.*}}CompileErrorFileNotDeclared.cpp'
// CHECK: note: this file is not part of any known module definition
