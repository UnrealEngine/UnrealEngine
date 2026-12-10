// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s

#include "AutoRTFM.h"

AUTORTFM_DISABLE void DisabledFunction() {}
void EnabledFunction() {}
AUTORTFM_OPEN void OpenFunction() {}
AUTORTFM_INFER void InferFunction() {}
AUTORTFM_DISABLE void OverloadedFunction(bool) {}
void OverloadedFunction(int) {}
AUTORTFM_OPEN void OverloadedFunction(float) {}
AUTORTFM_INFER void OverloadedFunction(double) {}

static_assert(AUTORTFM_MODE_OF(&DisabledFunction) == autortfm_mode_disable);
static_assert(AUTORTFM_MODE_OF(&EnabledFunction) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF(&OpenFunction) == autortfm_mode_open);
static_assert(AUTORTFM_MODE_OF(&InferFunction) == autortfm_mode_enable);

static_assert(AUTORTFM_MODE_OF_CALL(DisabledFunction()) == autortfm_mode_disable);
static_assert(AUTORTFM_MODE_OF_CALL(EnabledFunction()) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF_CALL(OpenFunction()) == autortfm_mode_open);
static_assert(AUTORTFM_MODE_OF_CALL(InferFunction()) == autortfm_mode_enable);

static_assert(AUTORTFM_MODE_OF_CALL(OverloadedFunction(true)) == autortfm_mode_disable);
static_assert(AUTORTFM_MODE_OF_CALL(OverloadedFunction(1)) == autortfm_mode_enable);
static_assert(AUTORTFM_MODE_OF_CALL(OverloadedFunction(4.2f)) == autortfm_mode_open);
static_assert(AUTORTFM_MODE_OF_CALL(OverloadedFunction(4.2)) == autortfm_mode_enable);
