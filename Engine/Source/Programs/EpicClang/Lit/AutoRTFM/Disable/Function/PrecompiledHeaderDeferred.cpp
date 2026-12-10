// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderDeferred.h -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -emit-pch -o %t.x64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -include-pch -Xclang %t.x64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderDeferred.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -emit-pch -o %t.aarch64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -include-pch -Xclang %t.aarch64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeaderDeferred.h /O2 -Xclang -emit-pch -o %t.win.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c %s /O2 -Xclang -include-pch -Xclang %t.win.pch -Xclang -emit-llvm /Fo%t.win.ll 2>&1 | FileCheck %s %filecheck_options

// A violation the precompiled header could not judge on its own is still
// reported by the translation unit that includes it.
//
// The header's CallsUndecided() calls ResolvedByConsumer(), which the header
// declares AUTORTFM_INFER with no body. Whether that call is legal depends on
// the definition, which arrives below. Building the precompiled header must
// therefore report nothing, and this translation unit must report the
// violation once the definition makes ResolvedByConsumer() disabled.

// PREFIX-NOT: error
// PREFIX-NOT: warning

// The definition the header lacked. Its unguarded call to a disabled function
// makes it disabled in turn, which is what turns the header's CallsUndecided()
// into an enabled-to-disabled violation.
AUTORTFM_INFER void ResolvedByConsumer()
{
	Disabled();
}

extern "C" void Use()
{
	CallsUndecided();
	CallsUndecidedGuarded();
}

// CHECK:      error:{{.*}}call to AutoRTFM-disabled function 'ResolvedByConsumer' from AutoRTFM-enabled function 'CallsUndecided'
// CHECK:      note:{{.*}}via AutoRTFM-inferred function 'ResolvedByConsumer'
// CHECK:      note:{{.*}}declaration of AutoRTFM-disabled function 'Disabled' here

// CallsUndecidedGuarded() makes the same call behind a guard, which is not a
// violation, so this is the only error.
// CHECK:      1 error generated.
