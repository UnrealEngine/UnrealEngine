// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: clang++ --target=x86_64-pc-windows-msvc -fms-extensions -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s
// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s

#if defined(_WIN32)
#define MODULE_API __declspec(dllexport)
#else
#define MODULE_API __attribute__((visibility("default")))
#endif

struct S
{
	// expected-warning@+1 {{inline functions do not require an export annotation}}
	MODULE_API void InlineDefined() {}

	// expected-warning@+1 {{inline functions do not require an export annotation}}
	MODULE_API inline void InlineKeyword();

	// Genuine out-of-line member: the annotation is needed, no warning.
	MODULE_API void OutOfLine();
};

inline void S::InlineKeyword() {}
void S::OutOfLine() {}
