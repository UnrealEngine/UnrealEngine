// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: echo enable OuterModule %/S > %t.adm
// RUN: echo disable InnerModule Inputs >> %t.adm
// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderModuleDefault.h -fautortfm -fno-exceptions %linux_x64_options -O0 -Xclang -working-directory -Xclang %/S -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode -Xclang -emit-pch -o %t.x64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O0 -Xclang -include-pch -Xclang %t.x64.pch -Xclang -working-directory -Xclang %/S -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderModuleDefault.h -fautortfm -fno-exceptions %linux_aarch64_options -O0 -Xclang -working-directory -Xclang %/S -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode -Xclang -emit-pch -o %t.aarch64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O0 -Xclang -include-pch -Xclang %t.aarch64.pch -Xclang -working-directory -Xclang %/S -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeaderModuleDefault.h /Od -Xclang -working-directory -Xclang %/S -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode -Xclang -emit-pch -o %t.win.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c %s /Od -Xclang -include-pch -Xclang %t.win.pch -Xclang -working-directory -Xclang %/S -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode -Xclang -emit-llvm /Fo%t.win.ll 2>&1 | FileCheck %s %filecheck_options

// A declaration that reached this translation unit through a precompiled header
// keeps the module default of the directory it was written in, rather than the
// one of the directory the consumer was written in.
//
// The two spellings involved are deliberately different. A filename recorded in
// a precompiled header is absolute, because that is what ASTWriter writes for
// it, while a directory the build system declares is relative to the compiler's
// working directory. Both sides are resolved against that working directory
// before they are matched, so the header lands in the module that owns it.

#include "AutoRTFM.h"

static_assert(AUTORTFM_MODE_OF(&DefaultedInInnerModule) == autortfm_mode_disable,
              "a declaration from a precompiled header takes its own module's default");

void DefaultedInOuterModule() {}

static_assert(AUTORTFM_MODE_OF(&DefaultedInOuterModule) == autortfm_mode_enable,
              "the consumer's own directory still decides the consumer's default");

// Which makes the call an error, and the error is what proves the mode reached
// the validator rather than only the compile-time query.
extern "C" void CallsThroughPrecompiledHeader()
{
	DefaultedInInnerModule();
}

// PREFIX-NOT: error
// PREFIX-NOT: warning

// CHECK:      error:{{.*}}call to AutoRTFM-disabled function 'DefaultedInInnerModule' from AutoRTFM-enabled function 'CallsThroughPrecompiledHeader'
// CHECK:      note: AUTORTFM_DISABLE is the default AutoRTFM mode for module 'InnerModule'
// CHECK:      1 error generated.
