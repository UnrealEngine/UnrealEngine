// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A unity build compiles a generated file that includes the module's real source
// files, so a body in one of them is not in the file being compiled and yet is
// not one a consumer of the header sees either. Both kinds of body must keep
// their export. The header is parsed here as well, so its own expectations apply.

// RUN: clang++ --target=x86_64-pc-windows-msvc -fms-extensions -fsyntax-only -I %S/Inputs -Wunreal-engine-symbol-export -Xclang -verify %s
// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -I %S/Inputs -Wunreal-engine-symbol-export -Xclang -verify %s

#include "InlineInSource.cpp"

// The other body, in the generated file itself this time.
void HeaderDefined::OutOfLine() {}
