// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsanitize=autortfm -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsanitize=autortfm -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsanitize=autortfm -S -emit-llvm -O1 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsanitize=autortfm -S -emit-llvm -O1 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsanitize=autortfm -S -emit-llvm -O2 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsanitize=autortfm -S -emit-llvm -O2 -o - %s
// RUN: clang-cl %windows_options -fautortfm /c -fsanitize=autortfm -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s
// RUN: clang-cl %windows_options -fautortfm /c -fsanitize=autortfm -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s
// RUN: clang-cl %windows_options -fautortfm /c -fsanitize=autortfm -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s

#if !__has_feature(autortfm_sanitizer)
#error "missing autortfm_sanitizer feature"
#endif
