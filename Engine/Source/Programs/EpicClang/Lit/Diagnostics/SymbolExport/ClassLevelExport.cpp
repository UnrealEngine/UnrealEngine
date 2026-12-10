// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ --target=x86_64-pc-windows-msvc -fms-extensions -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s
// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s

#if defined(_WIN32)
#define MODULE_API __declspec(dllexport)
#else
#define MODULE_API __attribute__((visibility("default")))
#endif

// expected-warning@+1 {{class 'ExportedClass' should not be exported; export its individual members instead}}
class MODULE_API ExportedClass
{
public:
	void Method();
};

// expected-warning@+1 {{struct 'ExportedStruct' should not be exported; export its individual members instead}}
struct MODULE_API ExportedStruct
{
	void Method();
};

// expected-warning@+1 {{union 'ExportedUnion' should not be exported; export its individual members instead}}
union MODULE_API ExportedUnion
{
	int Value;
	void Method();
};
