// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: echo disable OuterModule %/S > %t.adm
// RUN: echo enable InnerModule %/S/Inputs >> %t.adm
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_x64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode %linux_aarch64_options -S -emit-llvm -O0 -o - %s
// RUN: clang-cl %windows_options -fautortfm -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-autortfm-undeclared-default-mode /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s

// A directory nested inside another declared directory claims the files under it,
// so the module that owns the deeper directory decides their mode.

#include "AutoRTFM.h"
#include "Inputs/InnerModuleHeader.h"

void DeclaredInOuterModule() {}

static_assert(AUTORTFM_MODE_OF(&DeclaredInOuterModule) == autortfm_mode_disable);
static_assert(AUTORTFM_MODE_OF(&DeclaredInInnerModule) == autortfm_mode_enable);
