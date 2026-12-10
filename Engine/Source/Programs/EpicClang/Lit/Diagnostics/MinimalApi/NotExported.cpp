// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A reflected type that is not exported from the module does not over-export
// anything, so MinimalAPI is not required and nothing is flagged.

// RUN: clang++ --target=x86_64-pc-windows-msvc -fms-extensions -fsyntax-only -Wunreal-engine-minimal-api -Xclang -verify %s
// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -Wunreal-engine-minimal-api -Xclang -verify %s
// expected-no-diagnostics

#define UCLASS(...)
#define GENERATED_BODY()

UCLASS()
class UMyObject
{
	GENERATED_BODY()
};
