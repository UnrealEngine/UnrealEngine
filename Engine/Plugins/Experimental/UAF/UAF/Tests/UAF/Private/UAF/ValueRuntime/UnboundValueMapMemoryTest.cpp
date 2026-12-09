// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "Animation/BuiltInAttributeTypes.h"
#include "TestStructs.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/ValueRuntime/DynamicUnboundValueMap.h"
#include "UAF/ValueRuntime/UnboundValueMap.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::Tests
{
	namespace
	{
		// Bytes currently allocated through CountingUnboundValueMapRealloc
		int64 UnboundValueMapLiveBytes = 0;

		uint8* CountingUnboundValueMapRealloc(uint8* OldPtr, size_t OldSize, size_t NewSize)
		{
			if (OldPtr != nullptr)
			{
				UnboundValueMapLiveBytes -= static_cast<int64>(OldSize);
			}

			UnboundValueMapLiveBytes += static_cast<int64>(NewSize);
			return FAllocatorTypeTrait<FDefaultAllocator>::Realloc(OldPtr, OldSize, NewSize);
		}

		template <typename AttributeType>
		TUnboundValueMap<AttributeType>* MakeCountedMap(TConstArrayView<AttributeType> Values)
		{
			TUnboundValueMap<AttributeType>* Map = MakeUnboundValueMap<AttributeType>(&CountingUnboundValueMapRealloc);

			// Enough values to grow the buffer more than once
			const FName Names[] = { TEXT("TestValue0"), TEXT("TestValue1"), TEXT("TestValueA"), TEXT("TestValueB"), TEXT("TestValueC") };
			for (int32 Index = 0; Index < Values.Num(); ++Index)
			{
				Map->Add(Names[Index], Values[Index]);
			}

			return Map;
		}

		void CheckNoLiveBytes(const TCHAR* Label)
		{
			CHECK_MESSAGE(FString::Format(TEXT("{0}: {1} bytes were not freed"), { Label, UnboundValueMapLiveBytes }), UnboundValueMapLiveBytes == 0);
			UnboundValueMapLiveBytes = 0;
		}

		template <typename AttributeType>
		void CheckReleaseFreesAllMemory(TConstArrayView<AttributeType> Values, const TCHAR* TypeName)
		{
			INFO(TypeName);
			UnboundValueMapLiveBytes = 0;

			{
				TUnboundValueMap<AttributeType>* Map = MakeUnboundValueMap<AttributeType>(&CountingUnboundValueMapRealloc);
				ReleaseUnboundValueMap(Map);
				CheckNoLiveBytes(TEXT("Empty map"));
			}

			{
				TUnboundValueMap<AttributeType>* Map = MakeCountedMap<AttributeType>(Values);
				REQUIRE_MESSAGE("The map should hold every value", Map->Num() == Values.Num());
				ReleaseUnboundValueMap(Map);
				CheckNoLiveBytes(TEXT("Populated map"));
			}

			{
				TUnboundValueMap<AttributeType>* Map = MakeCountedMap<AttributeType>(Values);
				FUnboundValueMap* Copy = Map->Duplicate(&CountingUnboundValueMapRealloc);
				ReleaseUnboundValueMap(Copy);
				ReleaseUnboundValueMap(Map);
				CheckNoLiveBytes(TEXT("Duplicated map"));
			}

			{
				TUnboundValueMap<AttributeType>* Map = MakeCountedMap<AttributeType>(Values);
				TUnboundValueMap<AttributeType>* Other = MakeCountedMap<AttributeType>(Values.Left(2));
				Map->CopyTo(*Other);
				ReleaseUnboundValueMap(Other);
				ReleaseUnboundValueMap(Map);
				CheckNoLiveBytes(TEXT("Copied map"));
			}

			{
				TUnboundValueMap<AttributeType>* Map = MakeCountedMap<AttributeType>(Values);
				TUnboundValueMap<AttributeType>* Other = MakeCountedMap<AttributeType>(Values.Left(2));
				Map->MoveTo(*Other);
				ReleaseUnboundValueMap(Other);
				ReleaseUnboundValueMap(Map);
				CheckNoLiveBytes(TEXT("Moved map"));
			}
		}
	}

	TEST_CASE("UAF.ValueRuntime.UnboundValueMap.ReleaseFreesMemory", "[UAF][unit][MustPass]")
	{
		const FFloatAnimationAttribute Floats[] = { { 1.0f }, { 2.0f }, { 3.0f }, { 4.0f }, { 5.0f } };
		CheckReleaseFreesAllMemory<FFloatAnimationAttribute>(Floats, TEXT("Float"));

		const FStringAnimationAttribute Strings[] = { { TEXT("FooBar") }, { TEXT("Sweet123") }, { TEXT("someValue154") }, { TEXT("moreValj190") }, { TEXT("test914") } };
		CheckReleaseFreesAllMemory<FStringAnimationAttribute>(Strings, TEXT("String"));

		// The dynamic map already freed its buffer, it is checked so both map kinds keep the same contract
		{
			INFO("Dynamic");
			UnboundValueMapLiveBytes = 0;

			FDynamicUnboundValueMap* Map = MakeDynamicUnboundValueMap(FUAFTestAttribute::StaticStruct(), &CountingUnboundValueMapRealloc);
			const FUAFTestAttribute Values[] = { { 1 }, { 2 }, { 3 }, { 4 }, { 5 } };
			const FName Names[] = { TEXT("TestValue0"), TEXT("TestValue1"), TEXT("TestValueA"), TEXT("TestValueB"), TEXT("TestValueC") };
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(Values); ++Index)
			{
				Map->Add(Names[Index], FConstStructView::Make(Values[Index]));
			}

			ReleaseUnboundValueMap(Map);
			CheckNoLiveBytes(TEXT("Dynamic map"));
		}
	}
}
