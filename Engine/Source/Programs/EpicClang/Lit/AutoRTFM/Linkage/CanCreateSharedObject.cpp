// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ --driver-mode=g++ -fautortfm -fno-exceptions %linux_x64_options -fvisibility-ms-compat -fvisibility-inlines-hidden -fPIC -c -O0 -o %t1_visibility_x64.o %s
// RUN: clang++ --driver-mode=g++ -fautortfm -fno-exceptions %linux_x64_options -fvisibility-ms-compat -fvisibility-inlines-hidden -fPIC -c -O0 -DOTHER -o %t2_visibility_x64.o %s
// RUN: clang++ %linux_x64_options -shared -fuse-ld=lld -v -o %t_visibility_x64.so %t1_visibility_x64.o %t2_visibility_x64.o

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fPIC -c -O0 -o %t1_pic_x64.o %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fPIC -c -O0 -DOTHER -o %t2_pic_x64.o %s
// RUN: clang++ %linux_x64_options -fPIC -shared -fuse-ld=lld -v -o %t_pic_x64.so %t1_pic_x64.o %t2_pic_x64.o

// RUN: clang++ -fautortfm %linux_x64_options -fPIC -c -O0 -o %t1_exceptions_x64.o %s
// RUN: clang++ -fautortfm %linux_x64_options -fPIC -c -O0 -DOTHER -o %t2_exceptions_x64.o %s
// RUN: clang++ %linux_x64_options -fPIC -shared -fuse-ld=lld -v -o %t_exceptions_x64.so %t1_exceptions_x64.o %t2_exceptions_x64.o

// RUN: clang++ -fautortfm %linux_x64_options -fvisibility-ms-compat -fvisibility-inlines-hidden -S -emit-llvm -O0 -o %t_linx64.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_linx64.ll

// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fvisibility-ms-compat -fvisibility-inlines-hidden -S -emit-llvm -O0 -o %t_linaarch64.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_linaarch64.ll

#include "AutoRTFM.h"

#ifndef OTHER
#define NAME(x) x
#else
#define NAME(x) x ## Other
#endif

extern int FromClosed;
extern int FromOpen;

// CHECK: define hidden noundef i32 @_Z8Externalv()
// CHECK: define hidden noundef i32 @__RTFM._Z8Externalv()
int NAME(External)()
{
	return AutoRTFM::IsClosed() ? FromClosed : FromOpen;
}

// CHECK: define internal noundef i32 @_ZL6Staticv()
// CHECK: define internal noundef i32 @__RTFM._ZL6Staticv()
[[clang::noinline]] static int Static()
{
	return AutoRTFM::IsClosed() ? FromClosed : FromOpen;
}

int NAME(UseStatic)()
{
	return Static();
}

[[clang::noinline]] inline int Inline()
{
	return AutoRTFM::IsClosed() ? FromClosed : FromOpen;
}

int NAME(UseInline)()
{
	return Inline();
}

template<typename T> [[clang::noinline]] T Template()
{
	return AutoRTFM::IsClosed() ? T(FromClosed) : T(FromOpen);
}

int NAME(UseTemplate)()
{
	return Template<int>();
}

struct Struct
{
	template<bool bThing> int Templated()
	{
		return AutoRTFM::IsClosed() ? (bThing ? 42 : FromClosed) : FromOpen;
	}

	// By declaring this here and then defining it later, it gets `weak_odr` linkage
	// instead of the usual `linkonce_odr` linkage, which requires different handling.
	template<bool bThing> [[clang::noinline]] int WeakTemplated();
};

template<bool bThing> int Struct::WeakTemplated()
{
	return AutoRTFM::IsClosed() ? (bThing ? 42 : FromClosed) : FromOpen;
}

template int Struct::WeakTemplated<true>();
template int Struct::WeakTemplated<false>();

template<typename T> struct Templated
{
	[[clang::noinline]] T Method()
	{
		return AutoRTFM::IsClosed() ? T(FromClosed) : T(FromOpen);
	}

	[[clang::noinline]] static T Static();

	[[clang::noinline]] inline T Inline()
	{
		return AutoRTFM::IsClosed() ? T(FromClosed) : T(FromOpen);
	}

	struct InTemplated
	{
		[[clang::noinline]] T Method()
		{
			return AutoRTFM::IsClosed() ? T(FromClosed) : T(FromOpen);
		}
	};
};

template<typename T> T Templated<T>::Static()
{
	return AutoRTFM::IsClosed() ? T(FromClosed) : T(FromOpen);
}

int NAME(UseTemplatedMethod)()
{
	Templated<int> Thing;
	return Thing.Method();
}

int NAME(UseTemplatedStatic)()
{
	return Templated<int>::Static();
}

int NAME(UseTemplatedInline)()
{
	Templated<int> Thing;
	return Thing.Inline();
}

int NAME(UseTemplatedInTemplatedMethod)()
{
	Templated<int>::InTemplated Thing;
	return Thing.Method();
}

__attribute__((visibility("default"))) int NAME(DefaultVisibility)()
{
	return AutoRTFM::IsClosed() ? FromClosed : FromOpen;
}

__attribute__((visibility("hidden"))) int NAME(HiddenVisibility)()
{
	return AutoRTFM::IsClosed() ? FromClosed : FromOpen;
}

struct Base
{
	virtual int Virtual() = 0;
};

struct Middle : public Base
{
	virtual int AnotherVirtual() = 0;

	int Virtual() final
	{
		return AnotherVirtual();
	}	
};

struct Last final : public Middle
{
	int AnotherVirtual() final
	{
		return AutoRTFM::IsClosed() ? FromClosed : FromOpen;
	}
};

int NAME(UseBase)(Base* const Thing)
{
	return Thing->Virtual();
}

int NAME(UseMiddle)(Middle* const Thing)
{
	return Thing->Virtual();
}

int NAME(UseLast)()
{
	Last Thing;
	return Thing.Virtual();
}

struct OtherBase
{
	virtual int AnotherVirtual() = 0;
};

struct DoubleInheritance : Base, OtherBase
{
	int Virtual() override
	{
		return AutoRTFM::IsClosed() ? FromClosed : FromOpen;
	}

	int AnotherVirtual() override;
};

#ifndef OTHER
int DoubleInheritance::AnotherVirtual()
{
	return AutoRTFM::IsClosed() ? FromClosed : FromOpen;
}
#endif

int NAME(UseDoubleInheritance)()
{
	DoubleInheritance Thing;
	return Thing.Virtual() + Thing.AnotherVirtual();
}
