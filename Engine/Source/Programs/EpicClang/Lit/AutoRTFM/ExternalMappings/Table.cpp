// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s && FileCheck %s %filecheck_options --input-file=%t_winOd.ll
// RUN: clang-cl %windows_options -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO1.ll
// RUN: clang-cl %windows_options -fautortfm -Xclang -autortfm-mappings -Xclang %S/Mappings.aem /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll

#include "AutoRTFM.h"

// CHECK: @autortfm_open_to_closed_mappings = private constant [{{[0-9]+}} x ptr] [
// CHECK:    ptr @Open, ptr @Closed, ptr @Same, ptr @Same
// CHECK: @autortfm_external_mappings = private global %autortfm_open_to_closed_table { ptr @autortfm_open_to_closed_mappings, ptr null, ptr null } 
extern "C" autortfm_open_to_closed_table autortfm_external_mappings;

AUTORTFM_DISABLE void Register()
{
	autortfm_register_open_to_closed_functions(&autortfm_external_mappings);
}
