// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderMappedCallee.h -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -autortfm-mappings -Xclang %S/Inputs/PrecompiledHeaderMappedCallee.aem -Xclang -emit-pch -o %t.x64.pch 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -autortfm-mappings -Xclang %S/Inputs/PrecompiledHeaderMappedCallee.aem -DINCLUDE_DIRECTLY -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -autortfm-mappings -Xclang %S/Inputs/PrecompiledHeaderMappedCallee.aem -DINCLUDE_DIRECTLY -fsyntax-only 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderMappedCallee.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -autortfm-mappings -Xclang %S/Inputs/PrecompiledHeaderMappedCallee.aem -Xclang -emit-pch -o %t.aarch64.pch 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -autortfm-mappings -Xclang %S/Inputs/PrecompiledHeaderMappedCallee.aem -DINCLUDE_DIRECTLY -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeaderMappedCallee.h /O2 -Xclang -autortfm-mappings -Xclang %S/Inputs/PrecompiledHeaderMappedCallee.aem -Xclang -emit-pch -o %t.win.pch 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c %s /O2 -Xclang -autortfm-mappings -Xclang %S/Inputs/PrecompiledHeaderMappedCallee.aem /DINCLUDE_DIRECTLY -Xclang -emit-llvm /Fo%t.win.direct.ll 2>&1 | FileCheck %s %filecheck_options

// A -autortfm-mappings disable decides a function's mode wherever it is asked
// about, and does not depend on some other pass having asked first.
//
// Mapped() is AUTORTFM_INFER with an empty body, so inference on its own settles
// it as enable and the mapping is the only thing that makes it disable. Inference
// therefore must not treat it as one of its own to decide, because the
// ResolvedModes is consulted ahead of the mappings and whatever inference
// writes there would stand.
//
// The three configurations below are the ones that used to disagree. Building a
// precompiled header and -fsyntax-only never run CodeGen, so nothing queries the
// mode before end of translation unit; an ordinary compilation emits Mapped()
// only after it, because EnabledCaller() is inline and its body is deferred. All
// three must report the violation.

#ifdef INCLUDE_DIRECTLY
#include "Inputs/PrecompiledHeaderMappedCallee.h"
#endif

extern "C" void Use()
{
	EnabledCaller();
}

// CHECK:      error:{{.*}}call to AutoRTFM-disabled function 'Mapped' from AutoRTFM-enabled function 'EnabledCaller'
// CHECK:      1 error generated.
