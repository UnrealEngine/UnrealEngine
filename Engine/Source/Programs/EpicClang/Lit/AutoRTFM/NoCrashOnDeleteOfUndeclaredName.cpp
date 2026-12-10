// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Regression test for an AutoRTFM frontend crash. When a function body
// contains `delete <undeclared-name>`, Sema turns the operand into a
// RecoveryExpr whose type is dependent and not a pointer.
// CXXDeleteExpr::getDestroyedType() returns a null QualType in that case,
// and ModeTracker's BodyPreScan walked the function body unconditionally,
// dereferencing the null QualType. The expected behavior is a clean
// diagnostic, not a compiler crash.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c -Xclang -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options

// CHECK: error: use of undeclared identifier 'undeclared_variable'
// CHECK-NOT: PLEASE submit a bug report
// CHECK-NOT: Stack dump

void Crashtest()
{
    delete undeclared_variable;
}
