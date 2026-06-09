// Copyright Epic Games, Inc. All Rights Reserved.

// RUN:     clang++ -c %s            -fno-exceptions %linux_x64_options -Xclang -emit-pch -o %t.pch
// RUN: not clang++ -c %s -fautortfm -fno-exceptions %linux_x64_options -Xclang -include-pch -Xclang %t.pch 2>&1 | FileCheck %s %filecheck_options

// CHECK: {{(error: AutoRTFM was disabled in PCH file but is currently enabled|error: AutoRTFM was disabled in AST file)}}
static int AutoRTFMEnabled = __AUTORTFM_ENABLED;
