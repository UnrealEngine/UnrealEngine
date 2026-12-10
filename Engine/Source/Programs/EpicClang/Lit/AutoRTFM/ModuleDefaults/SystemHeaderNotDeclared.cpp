// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: echo disable ModuleUnderTest %/S > %t.adm
// RUN: echo enable AutoRTFM %autortfm_public_dir >> %t.adm
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm -Xclang -autortfm-module-defaults -Xclang %t.adm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s
// RUN: FileCheck %s %filecheck_options < %t_winOd.ll

// A system header belongs to no module, so its declarations keep the plain enable
// default rather than the mode of the module that included them. The toolchain
// headers, the platform SDK and every ThirdParty tree arrive this way, whether
// through -isystem, through /imsvc, or through a `#pragma GCC system_header` of
// their own, and none of them has a .Build.cs to publish a mode from.
//
// The module under test is published `disable`, and the only directories declared
// are its own and the AutoRTFM runtime headers, so the standard library is both
// undeclared and system. The diagnostic is left at its default error severity,
// which is what makes the compile succeeding a check in its own right: an
// undeclared system header is exempt rather than reported.

#include "AutoRTFM.h"
#include <string.h>

void DeclaredInModuleUnderTest() {}

// Without this the rest of the file would pass just as well with no module
// default in effect at all.
static_assert(AUTORTFM_MODE_OF(&DeclaredInModuleUnderTest) == autortfm_mode_disable,
              "the module under test publishes disable");

static_assert(AUTORTFM_MODE_OF(&strlen) == autortfm_mode_enable,
              "a standard library function keeps the enable default");
static_assert(AUTORTFM_MODE_OF(&strcmp) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&memcmp) == autortfm_mode_enable);

// Staying enabled is what lets transactional code in a disable-by-default module
// call the standard library, so the calls below compiling is the observable half
// of what the static_asserts above state. Were the exemption to go, these would
// be rejected as calls to disabled functions.
AUTORTFM_ENABLE size_t EnabledCallerUsesStdLib(const char* Left, const char* Right)
{
	if (strcmp(Left, Right) == 0 && memcmp(Left, Right, 1) == 0)
	{
		return strlen(Left);
	}
	return 0;
}

// CHECK-DAG: __RTFM.{{.*}}EnabledCallerUsesStdLib
// CHECK-NOT: __RTFM.{{.*}}DeclaredInModuleUnderTest
