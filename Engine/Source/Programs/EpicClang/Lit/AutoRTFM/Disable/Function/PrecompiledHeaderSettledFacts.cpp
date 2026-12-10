// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderClean.h -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -emit-pch -o %t.x64.pch
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -include-pch -Xclang %t.x64.pch -Xclang -ast-dump -Xclang -ast-dump-filter -Xclang Infers -fsyntax-only 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderClean.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -emit-pch -o %t.aarch64.pch
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -include-pch -Xclang %t.aarch64.pch -Xclang -ast-dump -Xclang -ast-dump-filter -Xclang Infers -fsyntax-only 2>&1 | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeaderClean.h /O2 -Xclang -emit-pch -o %t.win.pch
// RUN: clang-cl %windows_options -fautortfm %s /O2 -Xclang -include-pch -Xclang %t.win.pch -Xclang -ast-dump -Xclang -ast-dump-filter -Xclang Infers -fsyntax-only 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderClean.h -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -mllvm -Xclang -autortfm-no-validate-caller-must-be-enabled -Xclang -emit-pch -o %t.unmarked.pch
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -include-pch -Xclang %t.unmarked.pch -Xclang -ast-dump -Xclang -ast-dump-filter -Xclang Infers -fsyntax-only 2>&1 | FileCheck %s --check-prefix=UNMARKED --implicit-check-not=AutoRTFMValidatedAttr %filecheck_options

// A precompiled header carries what it worked out to the translation units that
// include it, rather than each of them working it out again.
//
// Three attributes do that. AutoRTFMResolvedMode carries an inferred mode, which
// a declaration cannot express on its own. AutoRTFMInferredDisableReason names
// the callee that made an inferred mode disable, which is what a diagnostic has
// to follow to reach the cause. AutoRTFMValidated says the body has already been
// checked, and that the same is true of everything it calls, so a consumer can
// skip it. All three are implicit attributes with no spelling, so they travel on
// the declarations themselves.
//
// The last pair of RUN lines builds the precompiled header with a validator
// switched off. AutoRTFMValidated would then claim a check that never ran, so
// nothing is marked; the resolved modes do not depend on any validator and are
// carried across either way. --implicit-check-not covers the whole output rather
// than only the tail after the last match, so a mark on either function fails.

extern "C" void Use()
{
	InfersToEnable();
}

// InfersToEnable() reaches nothing disabled, so it settled on enable (0), and
// InfersToDisable() calls a disabled function unguarded, so it settled on
// disable (1) with Disabled() recorded as the reason. Both are also fully
// checked, everything they reach living in the same header.

// CHECK:      FunctionDecl {{.*}} InfersToEnable
// CHECK-DAG:    AutoRTFMResolvedModeAttr {{.*}} 0
// CHECK-DAG:    AutoRTFMValidatedAttr
// CHECK:      FunctionDecl {{.*}} InfersToDisable
// CHECK-DAG:    AutoRTFMResolvedModeAttr {{.*}} 1
// CHECK-DAG:    AutoRTFMInferredDisableReasonAttr
// CHECK-DAG:    AutoRTFMValidatedAttr

// An inferred mode is carried whether or not the validators ran, so both
// functions still have theirs. Neither may be marked.
// UNMARKED:     FunctionDecl {{.*}} InfersToEnable
// UNMARKED:       AutoRTFMResolvedModeAttr {{.*}} 0
// UNMARKED:     FunctionDecl {{.*}} InfersToDisable
// UNMARKED:       AutoRTFMResolvedModeAttr {{.*}} 1
