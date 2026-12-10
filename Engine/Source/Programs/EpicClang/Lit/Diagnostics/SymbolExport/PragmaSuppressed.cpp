// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Exemptions are handled in source with the standard diagnostic pragma.

// RUN: clang++ --target=x86_64-pc-windows-msvc -fms-extensions -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s
// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s
// expected-no-diagnostics

#if defined(_WIN32)
#define MODULE_API __declspec(dllexport)
#else
#define MODULE_API __attribute__((visibility("default")))
#endif

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunreal-engine-symbol-export"

// A whole-type export (warn_export_entire_type) is suppressed here.
class MODULE_API SuppressedType
{
public:
	void Method();
};

// An unneeded member export (warn_export_unneeded_member) is suppressed here.
struct SuppressedMember
{
	MODULE_API void Inline() {}
};

#pragma clang diagnostic pop
