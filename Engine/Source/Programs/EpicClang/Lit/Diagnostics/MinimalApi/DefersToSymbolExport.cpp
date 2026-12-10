// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// With both groups enabled, a reflected type is reported only by the MinimalAPI
// check (-Wunreal-engine-minimal-api), not also by the whole-type export check (-Wunreal-engine-symbol-export). A
// non-reflected exported class is still reported by -Wunreal-engine-symbol-export. This also
// confirms each reflection macro is consumed once, so the later non-reflected
// class does not borrow the earlier UCLASS.

// RUN: clang++ --target=x86_64-pc-windows-msvc -fms-extensions -fsyntax-only -Wunreal-engine-symbol-export -Wunreal-engine-minimal-api -Xclang -verify %s
// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -Wunreal-engine-symbol-export -Wunreal-engine-minimal-api -Xclang -verify %s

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

// expected-warning@+1 {{should not be exported; export its individual members instead}}
class MODULE_API PlainClass
{
public:
	void Method();
};
