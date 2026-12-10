// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderMappedCalleeClean.h -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -autortfm-mappings -Xclang %S/Inputs/PrecompiledHeaderMappedCallee.aem -Xclang -emit-pch -o %t.x64.pch
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -include-pch -Xclang %t.x64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderMappedCalleeClean.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -autortfm-mappings -Xclang %S/Inputs/PrecompiledHeaderMappedCallee.aem -Xclang -emit-pch -o %t.aarch64.pch
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -include-pch -Xclang %t.aarch64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeaderMappedCalleeClean.h /O2 -Xclang -autortfm-mappings -Xclang %S/Inputs/PrecompiledHeaderMappedCallee.aem -Xclang -emit-pch -o %t.win.pch
// RUN: clang-cl %windows_options -fautortfm /c %s /O2 -Xclang -include-pch -Xclang %t.win.pch -Xclang -emit-llvm /Fo%t.win.ll 2>&1 | FileCheck %s --allow-empty %filecheck_options

// A -autortfm-mappings disable must not be written into a precompiled header.
//
// This is the inverse of PrecompiledHeaderExternalMapping.cpp, which gives the
// mappings file to the consumer only. Here the precompiled header is built with it
// and the consumer is not, which is what happens to any translation unit compiled
// with a narrower mapping set than the header it includes.
//
// A mapping is a property of a command line rather than of the source, and unlike
// an inferred mode it is not something a consumer would derive the same way. So it
// is not one of the facts a precompiled header carries. Mapped() is AUTORTFM_INFER
// over an empty body, which to the stamping pass looks exactly like a mode
// inference derived, and stamping the mapping's answer there would hold this
// translation unit to a disable its own command line never asked for and which it
// cannot rebuild the precompiled header to escape.

static_assert(AUTORTFM_MODE_OF(&Mapped) == autortfm_mode_enable,
              "a mapping the consumer was not given must not reach it through "
              "the precompiled header");

// And so calling it from enabled code is legitimate here, however the build of the
// precompiled header saw it.
extern "C" void Use()
{
	Mapped();
}

// CHECK-NOT: error
// CHECK-NOT: warning
