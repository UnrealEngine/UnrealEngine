// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// USTRUCT and UINTERFACE are reflected the same way as UCLASS. Two reflected
// types in one file also confirm each is matched to its own macro.

// RUN: clang++ --target=x86_64-pc-windows-msvc -fms-extensions -fsyntax-only -Wunreal-engine-minimal-api -Xclang -verify %s
// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -Wunreal-engine-minimal-api -Xclang -verify %s

#if defined(_WIN32)
#define MODULE_API __declspec(dllexport)
#else
#define MODULE_API __attribute__((visibility("default")))
#endif

#define USTRUCT(...)
#define UINTERFACE(...)
#define GENERATED_BODY()

USTRUCT()
// expected-warning@+1 {{is an exported reflected type; use the MinimalAPI specifier}}
struct MODULE_API FMyStruct
{
	GENERATED_BODY()
};

UINTERFACE(MinimalAPI)
class MODULE_API UMyInterface
{
	GENERATED_BODY()
};
