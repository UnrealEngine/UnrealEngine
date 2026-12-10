// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: echo disable ModuleUnderTest %/S > %t.adm
// RUN: not clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s 2>&1 | FileCheck %s %filecheck_options

// Calling a function whose mode came from its module's published default is
// rejected exactly as one marked AUTORTFM_DISABLE.
// The error message names the module responsible.

#include "AutoRTFM.h"

void DisabledByModuleDefault();

AUTORTFM_ENABLE void EnabledCaller()
{
	DisabledByModuleDefault();
}

// CHECK: error: call to AutoRTFM-disabled function 'DisabledByModuleDefault' from AutoRTFM-enabled function 'EnabledCaller'
// CHECK: note: AUTORTFM_DISABLE is the default AutoRTFM mode for module 'ModuleUnderTest'
