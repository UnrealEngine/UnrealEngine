// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN:     clang++ -c %s            -fno-exceptions %linux_x64_options -Xclang -emit-pch -o %t.pch
// RUN: not clang++ -c %s -fautortfm -fno-exceptions %linux_x64_options -Xclang -include-pch -Xclang %t.pch 2>&1 | FileCheck %s %filecheck_options

// CHECK: error: AutoRTFM was disabled in {{(PCH file but is currently enabled|AST file|precompiled file .* but is currently enabled)}}
static int AutoRTFMEnabled = __AUTORTFM__;
