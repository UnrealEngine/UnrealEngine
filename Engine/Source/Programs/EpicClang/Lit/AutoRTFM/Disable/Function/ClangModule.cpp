// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: rm -rf %t.x64.cache
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -fmodules -fmodules-cache-path=%t.x64.cache -fmodule-map-file=%S/Inputs/ClangModule.modulemap -I %S/Inputs -Xclang -ast-dump -Xclang -ast-dump-filter -Xclang Infers -fsyntax-only 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -fmodules -fmodules-cache-path=%t.x64.cache -fmodule-map-file=%S/Inputs/ClangModule.modulemap -I %S/Inputs -DUSE_DISABLED -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s --check-prefix=CALL %filecheck_options
// RUN: rm -rf %t.aarch64.cache
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -fmodules -fmodules-cache-path=%t.aarch64.cache -fmodule-map-file=%S/Inputs/ClangModule.modulemap -I %S/Inputs -Xclang -ast-dump -Xclang -ast-dump-filter -Xclang Infers -fsyntax-only 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -fmodules -fmodules-cache-path=%t.aarch64.cache -fmodule-map-file=%S/Inputs/ClangModule.modulemap -I %S/Inputs -DUSE_DISABLED -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s --check-prefix=CALL %filecheck_options

// A clang module carries the settled facts to its consumers, exactly as a
// precompiled header does.
//
// A clang module is the other kind of AST file the mode tracker writes into, the
// difference from a precompiled header being that a module build reports
// TU_ClangModule rather than TU_Prefix and so has always run the validators.
// What is worth checking here is the stamping: the modes below are settled while
// the module is built, and this translation unit reads them off the imported
// declarations instead of rebuilding the module's call graph.
//
// Restricted to the Linux targets. The code path is target-independent, and
// clang-cl reaches the same options only through -Xclang, which buys the test
// nothing.

#include "ClangModule.h"

// Disabled, so this call is legitimate. It is here so that InfersToDisable is
// referenced and its declaration deserialized, imported declarations being
// deserialized lazily and the dump below needing it to have happened.
extern "C" AUTORTFM_DISABLE void UseFromDisabled()
{
	InfersToDisable();
}

extern "C" void Use()
{
	InfersToEnable();
#ifdef USE_DISABLED
	// Enabled code calling the module's inferred-disable function. The chain of
	// notes has to reach Disabled(), which means following the reason the module
	// recorded rather than one this translation unit derived, there being none:
	// InfersToDisable is marked as validated and so is never re-recorded here.
	InfersToDisable();
#endif
}

// Both modes were inferred while the module was built and travel on the imported
// declarations. Everything either function reaches lives in the module's header,
// so both are fully checked too. InfersToDisable additionally carries the callee
// that made it disable.
// CHECK:      FunctionDecl {{.*}} imported in AutoRTFMClangModule {{.*}} InfersToDisable
// CHECK-DAG:    AutoRTFMResolvedModeAttr {{.*}} 1
// CHECK-DAG:    AutoRTFMInferredDisableReasonAttr
// CHECK-DAG:    AutoRTFMValidatedAttr
// CHECK:      FunctionDecl {{.*}} imported in AutoRTFMClangModule {{.*}} InfersToEnable
// CHECK-DAG:    AutoRTFMResolvedModeAttr {{.*}} 0
// CHECK-DAG:    AutoRTFMValidatedAttr

// CALL:      error:{{.*}}call to AutoRTFM-disabled function 'InfersToDisable' from AutoRTFM-enabled function 'Use'
// CALL:      note:{{.*}}via AutoRTFM-inferred function 'InfersToDisable'
// CALL:      note:{{.*}}declaration of AutoRTFM-disabled function 'Disabled' here
// CALL:      1 error generated.
