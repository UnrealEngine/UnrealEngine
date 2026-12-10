// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// An inline specifier is written on the declaration and says nothing about where
// the body is. Only a body that whoever sees the declaration also gets makes the
// export redundant, so a declaration with no body in the translation unit keeps
// its export. The companion tests cover the two split cases: a header carrying
// both the declaration and the body in InlineDefinedInHeader.cpp, and a body in
// a source file the header does not see in InlineDefinedInUnityBuild.cpp.

// RUN: clang++ --target=x86_64-pc-windows-msvc -fms-extensions -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s
// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s

#if defined(_WIN32)
#define MODULE_API __declspec(dllexport)
#define FORCEINLINE __forceinline
#else
#define MODULE_API __attribute__((visibility("default")))
#define FORCEINLINE inline __attribute__((always_inline))
#endif

struct S
{
	// A body written in the class is visible to every consumer, so the export
	// adds nothing. Known as soon as the class completes.
	// expected-warning@+1 {{inline functions do not require an export annotation}}
	MODULE_API void InlineDefined() {}

	// Declared inline and defined further down the same file that declares the
	// class, so nothing that can name the class lacks the body and the export
	// adds nothing.
	// expected-warning@+1 {{inline functions do not require an export annotation}}
	MODULE_API inline void DefinedInThisFile();

	// The Engine's FORCEINLINE spelling, declared with no body and defined in a
	// separate source file, so no definition appears in this translation unit at
	// all. This is the LandscapeEdit.h shape and must not be flagged.
	MODULE_API FORCEINLINE int DefinedElsewhere(int A);

	// Genuine out-of-line member: the annotation is needed, no warning.
	MODULE_API void OutOfLine();
};

void S::DefinedInThisFile() {}
void S::OutOfLine() {}
