// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: echo disable ModuleUnderTest %/S > %t.adm
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s
// RUN: FileCheck %s %filecheck_options < %t_winOd.ll

// A declaration in a directory the build system published as `disable` gets that
// mode when nothing else decides it, and an AUTORTFM_* attribute on the
// declaration or on its enclosing class still outranks it.

#include "AutoRTFM.h"

void DefaultedToDisable() {}
AUTORTFM_ENABLE void EnabledByAttribute() {}
AUTORTFM_OPEN void OpenByAttribute() {}

struct AUTORTFM_ENABLE EnabledClass
{
	void MethodOfEnabledClass() {}
};

struct StructDefaultedToDisable
{
	void MethodOfDefaultedStruct() {}
};

static_assert(AUTORTFM_MODE_OF(&DefaultedToDisable) == autortfm_mode_disable);
static_assert(AUTORTFM_MODE_OF(&EnabledByAttribute) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&OpenByAttribute) == autortfm_mode_open);
static_assert(AUTORTFM_MODE_OF(EnabledClass) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&EnabledClass::MethodOfEnabledClass) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(StructDefaultedToDisable) == autortfm_mode_disable);
static_assert(AUTORTFM_MODE_OF(&StructDefaultedToDisable::MethodOfDefaultedStruct) == autortfm_mode_disable);

// CHECK-DAG: __RTFM.{{.*}}EnabledByAttribute
// CHECK-NOT: __RTFM.{{.*}}DefaultedToDisable
// CHECK-NOT: __RTFM.{{.*}}MethodOfDefaultedStruct
