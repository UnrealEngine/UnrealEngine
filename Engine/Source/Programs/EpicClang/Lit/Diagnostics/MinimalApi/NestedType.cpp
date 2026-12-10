// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A reflected type that contains a nested type is still recognised as reflected.
// Records are matched to their reflection macro as each one completes, and a
// nested record completes before the record enclosing it, so the nested record
// must not claim the enclosing record's macro. When it did, the enclosing type
// looked unreflected and was reported by -Wunreal-engine-symbol-export as a
// whole-type export instead of by -Wunreal-engine-minimal-api.

// RUN: clang++ --target=x86_64-pc-windows-msvc -fms-extensions -fsyntax-only -Wunreal-engine-symbol-export -Wunreal-engine-minimal-api -Xclang -verify %s
// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -Wunreal-engine-symbol-export -Wunreal-engine-minimal-api -Xclang -verify %s

#if defined(_WIN32)
#define MODULE_API __declspec(dllexport)
#else
#define MODULE_API __attribute__((visibility("default")))
#endif

#define UCLASS(...)
#define USTRUCT(...)
#define GENERATED_BODY()

UCLASS()
// expected-warning@+1 {{is an exported reflected type; use the MinimalAPI specifier}}
class MODULE_API UWithNestedStruct
{
	GENERATED_BODY()

	struct FNested
	{
		int Value;
	};
};

UCLASS()
// expected-warning@+1 {{is an exported reflected type; use the MinimalAPI specifier}}
class MODULE_API UWithNestedClass
{
	GENERATED_BODY()

	class FDeep
	{
		class FDeeper
		{
			int Value;
		};
	};
};

// A nested reflected type claims its own macro, and the enclosing type still
// claims the macro that precedes it.
UCLASS()
// expected-warning@+1 {{is an exported reflected type; use the MinimalAPI specifier}}
class MODULE_API UOuterReflected
{
	GENERATED_BODY()

	USTRUCT()
	struct FInnerReflected
	{
		GENERATED_BODY()
		int Value;
	};
};

// MinimalAPI on the enclosing type is still seen when it contains a nested type.
UCLASS(MinimalAPI)
class MODULE_API UMinimalWithNested
{
	GENERATED_BODY()

	struct FNested
	{
		int Value;
	};
};

// A non-reflected exported class that contains a nested type is unaffected: it
// still belongs to the whole-type export check.
// expected-warning@+1 {{should not be exported; export its individual members instead}}
class MODULE_API PlainWithNested
{
public:
	struct FNested
	{
		int Value;
	};

	void Method();
};
