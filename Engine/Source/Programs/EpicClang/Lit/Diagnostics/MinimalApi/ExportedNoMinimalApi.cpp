// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// An exported reflected type (UCLASS) that omits the MinimalAPI specifier is
// flagged: it exports the whole type across the module boundary.

// RUN: clang++ --target=x86_64-pc-windows-msvc -fms-extensions -fsyntax-only -Wunreal-engine-minimal-api -Xclang -verify %s
// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -Wunreal-engine-minimal-api -Xclang -verify %s

#if defined(_WIN32)
#define MODULE_API __declspec(dllexport)
#else
#define MODULE_API __attribute__((visibility("default")))
#endif

#define UCLASS(...)
#define GENERATED_BODY()

UCLASS()
// expected-warning@+1 {{is an exported reflected type; use the MinimalAPI specifier}}
class MODULE_API UMyObject
{
	GENERATED_BODY()
};
