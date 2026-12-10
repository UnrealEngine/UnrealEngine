// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderExternalMapping.h -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -emit-pch -o %t.x64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -include-pch -Xclang %t.x64.pch -Xclang -autortfm-mappings -Xclang %S/Inputs/PrecompiledHeaderMappings.aem -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderExternalMapping.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -emit-pch -o %t.aarch64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -include-pch -Xclang %t.aarch64.pch -Xclang -autortfm-mappings -Xclang %S/Inputs/PrecompiledHeaderMappings.aem -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeaderExternalMapping.h /O2 -Xclang -emit-pch -o %t.win.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c %s /O2 -Xclang -include-pch -Xclang %t.win.pch -Xclang -autortfm-mappings -Xclang %S/Inputs/PrecompiledHeaderMappings.aem -Xclang -emit-llvm /Fo%t.win.ll 2>&1 | FileCheck %s %filecheck_options

// A -autortfm-mappings disable overrides a mode carried in a precompiled
// header.
//
// The header makes SettlesToEnable() enabled and the precompiled header carries
// that answer along. This translation unit is then handed a mappings file that
// disables the same name, and the mapping has to win, so that the precedence
// does not depend on the build system rebuilding precompiled headers whenever a
// mappings file changes.

// PREFIX-NOT: error
// PREFIX-NOT: warning

static_assert(AUTORTFM_MODE_OF(&SettlesToEnable) == autortfm_mode_disable,
              "an external mapping outranks a mode from a precompiled header");

// Which in turn makes calling it from enabled code an error, one the
// precompiled header build had no reason to report.
extern "C" void Use()
{
	SettlesToEnable();
}

// CHECK:      error:{{.*}}call to AutoRTFM-disabled function 'SettlesToEnable' from AutoRTFM-enabled function 'Use'
// CHECK:      1 error generated.
