// Copyright Epic Games, Inc. All Rights Reserved.

// A reflected type that already carries MinimalAPI exports only its reflected
// interface, so it is not flagged.

// RUN: clang++ --target=x86_64-pc-windows-msvc -fms-extensions -fsyntax-only -Wunreal-engine-minimal-api -Xclang -verify %s
// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -Wunreal-engine-minimal-api -Xclang -verify %s
// expected-no-diagnostics

#if defined(_WIN32)
#define MODULE_API __declspec(dllexport)
#else
#define MODULE_API __attribute__((visibility("default")))
#endif

#define UCLASS(...)
#define GENERATED_BODY()

UCLASS(MinimalAPI)
class MODULE_API UMyObject
{
	GENERATED_BODY()
};
