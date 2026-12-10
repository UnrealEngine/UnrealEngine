// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -Xclang -autortfm-mappings -Xclang %S/DisableStampedOnFunction.aem -O0 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -Xclang -autortfm-mappings -Xclang %S/DisableStampedOnFunction.aem -O0 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm -Xclang -autortfm-mappings -Xclang %S/DisableStampedOnFunction.aem /Od /c -Xclang -emit-llvm /Fo%t_win.bc %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_win.bc

// Verifies that a `disable` entry in an external mapping file reaches the LLVM
// function as the `autortfm` attribute, and not only the frontend's own mode
// resolution.
//
// Only -O0 is exercised. What is being tested is what CodeGen stamps, which
// does not vary with the optimization level, and the unoptimized IR keeps the
// emission order the checks below rely on.

#include "AutoRTFM.h"

// Disabled by DisableStampedOnFunction.aem
extern "C" void ExternallyDisabledDefined() {}

// CHECK: ; Function Attrs:{{.*}}autortfm(1)
// CHECK-NEXT: define{{.*}}@ExternallyDisabledDefined(

// AutoRTFM enabled control, not part of the AEM file.
extern "C" void Enabled() {}

// CHECK: ; Function Attrs:
// CHECK-NOT: autortfm
// CHECK: define{{.*}}@Enabled(

// Disabled by DisableStampedOnFunction.aem
extern "C" void ExternallyDisabledDeclared();

// CHECK: declare{{.*}}@ExternallyDisabledDeclared(){{.*}}#[[DECL:[0-9]+]]
// CHECK: attributes #[[DECL]] = {{{.*}}autortfm(1){{.*}}}

AUTORTFM_DISABLE void CallsThem()
{
    ExternallyDisabledDefined();
    ExternallyDisabledDeclared();
    Enabled();
}
