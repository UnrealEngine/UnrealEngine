// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ --target=x86_64-pc-windows-msvc -fms-extensions -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s
// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s

#if defined(_WIN32)
#define MODULE_API __declspec(dllexport)
#else
#define MODULE_API __attribute__((visibility("default")))
#endif

template <typename T>
struct TS
{
	// Inline member of a class template: flagged.
	// expected-warning@+1 {{template functions do not require an export annotation}}
	MODULE_API void Inline() {}

	// Non-inline member of a class template: exported deliberately, not flagged.
	MODULE_API void OutOfLine();
};

template <typename T>
void TS<T>::OutOfLine() {}
