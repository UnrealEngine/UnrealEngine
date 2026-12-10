// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Exemptions are handled in source with the standard diagnostic pragma.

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

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunreal-engine-minimal-api"

UCLASS()
class MODULE_API USuppressedObject
{
	GENERATED_BODY()
};

#pragma clang diagnostic pop
