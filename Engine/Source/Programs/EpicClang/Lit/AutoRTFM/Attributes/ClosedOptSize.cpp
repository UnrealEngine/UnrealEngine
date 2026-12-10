// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -Xclang -autortfm-mappings -Xclang %S/../ExternalMappings/Mappings.aem -O3 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -Xclang -autortfm-mappings -Xclang %S/../ExternalMappings/Mappings.aem -O3 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O0 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options --check-prefix=O0
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O0 -S -emit-llvm -o - %s | FileCheck %s %filecheck_options --check-prefix=O0
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O3 -c -o %t.x64.o %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O3 -c -o %t.arm64.o %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O0 -c -o %t.x64.o0.o %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O0 -c -o %t.arm64.o0.o %s

// Optimized closed definitions receive optsize without minsize, while their open
// counterparts stay unchanged. Unoptimized definitions retain optnone.
// Mappings.aem maps Open to Closed at O3. Both explicitly mapped functions retain
// their original attributes; neither is a newly instrumented clone.

extern "C" __attribute__((noinline)) int Update(int* Value)
{
    return ++*Value;
}

extern "C" __attribute__((noinline)) int Open(int* Value)
{
    return ++*Value;
}

extern "C" __attribute__((noinline)) int Closed(int* Value)
{
    return ++*Value;
}

// CHECK-DAG: define {{[^@]*}}@Update(ptr {{[^)]*}}) {{[^#]*}}#[[OPEN:[0-9]+]]
// CHECK-DAG: define {{[^@]*}}@__RTFM.Update(ptr {{[^)]*}}) {{[^#]*}}#[[CLOSED:[0-9]+]]
// CHECK-DAG: define {{[^@]*}}@Open(ptr {{[^)]*}}) {{[^#]*}}#[[OPEN]]
// CHECK-DAG: define {{[^@]*}}@Closed(ptr {{[^)]*}}) {{[^#]*}}#[[OPEN]]
// CHECK-DAG: attributes #[[OPEN]] = { {{(mustprogress |nofree )*}}noinline {{(norecurse |nosync )*}}nounwind {{(willreturn |memory\([^)]*\) |uwtable )*}}"{{[^}]*}} }
// CHECK-DAG: attributes #[[CLOSED]] = { {{(mustprogress |nofree )*}}noinline {{(norecurse |nosync )*}}nounwind optsize {{[^}]*}} }
// O0-DAG: define {{[^@]*}}@Update(ptr {{[^)]*}}) {{[^#]*}}#[[NONE:[0-9]+]]
// O0-DAG: define {{[^@]*}}@__RTFM.Update(ptr {{[^)]*}}) {{[^#]*}}#[[NONE]]
// O0-DAG: attributes #[[NONE]] = { {{(mustprogress )?}}noinline nounwind optnone {{(uwtable )?}}"{{[^}]*}} }
