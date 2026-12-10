// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options --check-prefixes "CHECK,LINCHECK"
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options --check-prefixes "CHECK,LINCHECK"
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s 2>&1 | FileCheck %s %filecheck_options --check-prefixes "CHECK,LINCHECK"
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s 2>&1 | FileCheck %s %filecheck_options --check-prefixes "CHECK,LINCHECK"
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s 2>&1 | FileCheck %s %filecheck_options --check-prefixes "CHECK,LINCHECK"
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s 2>&1 | FileCheck %s %filecheck_options --check-prefixes "CHECK,LINCHECK"
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options --check-prefixes "CHECK,LINCHECK"
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options --check-prefixes "CHECK,LINCHECK"
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s && FileCheck %s %filecheck_options --input-file=%t_winOd.ll --check-prefixes "CHECK,WINCHECK"
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO1.ll --check-prefixes "CHECK,WINCHECK"
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll --check-prefixes "CHECK,WINCHECK"

// Tests that we correctly forward open-aliased functions to the underlying closed variant of the aliasee.

// LINCHECK: @_ZN7DerivedD1Ev = dso_local unnamed_addr alias void (ptr), ptr @_ZN7DerivedD2Ev
void External(int);

struct Base
{
    [[clang::noinline]] virtual ~Base();
};

Base::~Base() { External(0); }

struct Derived final : Base
{
    [[clang::noinline]] ~Derived() override;
};

Derived::~Derived() { External(1); }

// CHECK-LABEL: define dso_local void @__RTFM.Test1
// WINCHECK: call void @"__RTFM.??1Derived@@UEAA@XZ"(
// LINCHECK: call void @__RTFM._ZN7DerivedD2Ev(
extern "C" void Test1(Derived* Instance)
{
    delete Instance;
}
