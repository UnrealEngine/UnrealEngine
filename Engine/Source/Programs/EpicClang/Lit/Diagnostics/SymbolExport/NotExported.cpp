// Copyright Epic Games, Inc. All Rights Reserved.

// A declaration that is not exported from this module must not be flagged:
// dllimport (consumed from another module) on Windows, hidden visibility
// (internal) on other platforms.

// RUN: clang++ --target=x86_64-pc-windows-msvc -fms-extensions -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s
// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s
// expected-no-diagnostics

#if defined(_WIN32)
#define NOT_EXPORTED __declspec(dllimport)
#else
#define NOT_EXPORTED __attribute__((visibility("hidden")))
#endif

class NOT_EXPORTED NotExportedClass
{
public:
	void Method();
};
