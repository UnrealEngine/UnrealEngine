// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "VerseRuntimeTests.BasicVNI.my_imported_struct.gen.h"
#include "VerseRuntimeTests.BasicVNI.my_native_aro_struct.gen.h"
#include "VerseRuntimeTests.BasicVNI.my_native_box_class.gen.h"
#include "VerseRuntimeTests.BasicVNI.my_native_class.gen.h"
#include "VerseRuntimeTests.BasicVNI.my_native_implementation.gen.h"
#include "VerseRuntimeTests.BasicVNI.my_native_interface.gen.h"
#include "VerseRuntimeTests.BasicVNI.my_native_struct.gen.h"

#include "VNITests.generated.h"

USTRUCT()
struct FMyImportedStruct
{
	GENERATED_BODY()

	UPROPERTY()
	int64 MyCppInt;
};

namespace verse
{
class my_native_class : public UObject
{
	MY_NATIVE_CLASS_BODY()

public:
	// Verse API
	TVal<int64> MyNativeVal;
	TPtr<int64> MyNativeVar;
};

struct FNativeStructBase
{
	static uint32 ConstructCount;
	static std::atomic_uint DestructCount;

	FORCENOINLINE FNativeStructBase()
	{
		++ConstructCount;
	}

	FORCENOINLINE FNativeStructBase(const FNativeStructBase& Other)
	{
		++ConstructCount;
	}

	FORCENOINLINE FNativeStructBase(FNativeStructBase&& Other)
	{
		++ConstructCount;
	}

	FNativeStructBase& operator=(const FNativeStructBase& Other) = default;
	FNativeStructBase& operator=(FNativeStructBase&& Other) = default;

	FORCENOINLINE ~FNativeStructBase()
	{
		// Destruction happens on the GC thread, so we must be thread-safe here
		AutoRTFM::Open([] {
			++DestructCount;
		});
	}
};

struct my_native_struct : FNativeStructBase
{
	MY_NATIVE_STRUCT_BODY()

	FORCENOINLINE my_native_struct(int64 InMyCppInt = 0)
		: MyCppInt(InMyCppInt)
	{
	}

	int64 MyCppInt;

	// Verse API
	int64 MyNativeVal;
};

class my_native_box_class : public UObject
{
	MY_NATIVE_BOX_CLASS_BODY()

public:
	// Verse API
	TVal<FVerseValue> MyVValue{FVerseValue::EConstruct::UninitializedValue};
};

struct my_native_aro_struct : FNativeStructBase
{
	MY_NATIVE_ARO_STRUCT_BODY()

	FORCENOINLINE my_native_aro_struct()
	{
	}

	FORCENOINLINE my_native_aro_struct(my_native_box_class* Box)
		: MyBox(Box)
	{
	}

	// Verse API
	TNonNullPtr<my_native_box_class> MyBox{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
};

class my_native_implementation : public UObject
{
	MY_NATIVE_IMPLEMENTATION_BODY()

	// Verse API
	int64 GimmeANumber() const { return 42; }
};

} // namespace verse