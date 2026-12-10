// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ --target=x86_64-pc-windows-msvc -fms-extensions -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s
// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s

#if defined(_WIN32)
#define MODULE_API __declspec(dllexport)
#else
#define MODULE_API __attribute__((visibility("default")))
#endif

struct Base
{
	// Exported pure virtual destructor: defined out of line, not flagged.
	MODULE_API virtual ~Base() = 0;

	// Exported pure virtual non-destructor: flagged.
	// expected-warning@+1 {{pure virtual functions do not require an export annotation}}
	MODULE_API virtual void F() = 0;
};
