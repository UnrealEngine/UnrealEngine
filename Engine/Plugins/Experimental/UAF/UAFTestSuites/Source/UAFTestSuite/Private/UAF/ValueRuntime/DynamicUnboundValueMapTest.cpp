// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Find.h"
#include "AnimNextTest.h"
#include "TestStructs.h"
#include "UAF/ValueRuntime/DynamicUnboundValueMap.h"
#include "UAF/ValueRuntime/IteratorTestUtils.h"
#include "UAF/ValueRuntime/UnboundValueMap.h"

namespace UE::UAF::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDynamicUnboundValueMapTest, "Animation.UAF.ValueRuntime.DynamicUnboundValueMap", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDynamicUnboundValueMapTest::RunTest(const FString& InParameters)
	{
		FReallocFun Allocator = &FAllocatorTypeTrait<FDefaultAllocator>::Realloc;

		// Attr value
		{
			FDynamicUnboundValueMap* AttrMap = MakeDynamicUnboundValueMap(FUAFTestAttribute::StaticStruct(), Allocator);

			AddErrorIfFalse(AttrMap->IsEmpty(), TEXT("Attribute map should be empty"));
			AddErrorIfFalse(AttrMap->Num() == 0, TEXT("Unexpected map size"));
			AddErrorIfFalse(AttrMap->Max() == 0, TEXT("Unexpected map capacity"));
			AddErrorIfFalse(AttrMap->GetValueType() == FUAFTestAttribute::StaticStruct(), TEXT("Unexpected map value type"));

			AddErrorIfFalse(!AttrMap->Contains(TEXT("TestValue0")), TEXT("Attribute map should be empty"));
			AddErrorIfFalse(AttrMap->IndexOf(TEXT("TestValue0")) == INDEX_NONE, TEXT("Attribute map should be empty"));
			AddErrorIfFalse(AttrMap->Find(TEXT("TestValue0")) == nullptr, TEXT("Attribute map should be empty"));

			bool bSuccess = true;

			auto AddAttr = [&](FName Name, FUAFTestAttribute& Value) -> bool
			{
				return AttrMap->AddWithSetter(Name, [&](UScriptStruct* ValueType, uint8* OutValuePtr)
				{
					if (AddErrorIfFalse(ValueType == FUAFTestAttribute::StaticStruct(), TEXT("Attribute map unexpected type")))
					{
						*reinterpret_cast<FUAFTestAttribute*>(OutValuePtr) = Value;
					}
				});
			};

			// Helper to read a typed value from a raw pointer returned by Find/iterator
			auto AsAttr = [](const uint8* Ptr) -> const FUAFTestAttribute&
			{
				return *reinterpret_cast<const FUAFTestAttribute*>(Ptr);
			};

			FUAFTestAttribute Value0{ 10 };
			FUAFTestAttribute Value1{ 20 };
			bSuccess &= AddAttr(TEXT("TestValue0"), Value0);
			bSuccess &= AddAttr(TEXT("TestValue1"), Value1);

			// Add a few more to trigger reallocation
			FUAFTestAttribute ValueA{ 30 };
			FUAFTestAttribute ValueB{ 40 };
			FUAFTestAttribute ValueC{ 50 };
			bSuccess &= AddAttr(TEXT("TestValueA"), ValueA);
			bSuccess &= AddAttr(TEXT("TestValueB"), ValueB);
			bSuccess &= AddAttr(TEXT("TestValueC"), ValueC);

			AddErrorIfFalse(bSuccess, TEXT("Failed to add values to map"));
			AddErrorIfFalse(AttrMap->Contains(TEXT("TestValue0")), TEXT("Failed to add value to map"));
			AddErrorIfFalse(AttrMap->Contains(TEXT("TestValue1")), TEXT("Failed to add value to map"));
			AddErrorIfFalse(AttrMap->Contains(TEXT("TestValueA")), TEXT("Failed to add value to map"));
			AddErrorIfFalse(AttrMap->Contains(TEXT("TestValueB")), TEXT("Failed to add value to map"));
			AddErrorIfFalse(AttrMap->Contains(TEXT("TestValueC")), TEXT("Failed to add value to map"));
			UE_RETURN_ON_ERROR(AttrMap->IndexOf(TEXT("TestValue0")) != INDEX_NONE, TEXT("Failed to add value to map"));
			UE_RETURN_ON_ERROR(AttrMap->IndexOf(TEXT("TestValue1")) != INDEX_NONE, TEXT("Failed to add value to map"));
			UE_RETURN_ON_ERROR(AttrMap->IndexOf(TEXT("TestValueA")) != INDEX_NONE, TEXT("Failed to add value to map"));
			UE_RETURN_ON_ERROR(AttrMap->IndexOf(TEXT("TestValueB")) != INDEX_NONE, TEXT("Failed to add value to map"));
			UE_RETURN_ON_ERROR(AttrMap->IndexOf(TEXT("TestValueC")) != INDEX_NONE, TEXT("Failed to add value to map"));
			AddErrorIfFalse(AttrMap->Find(TEXT("TestValue0")) != nullptr, TEXT("Failed to add value to map"));
			AddErrorIfFalse(AttrMap->Find(TEXT("TestValue1")) != nullptr, TEXT("Failed to add value to map"));
			AddErrorIfFalse(AttrMap->Find(TEXT("TestValueA")) != nullptr, TEXT("Failed to add value to map"));
			AddErrorIfFalse(AttrMap->Find(TEXT("TestValueB")) != nullptr, TEXT("Failed to add value to map"));
			AddErrorIfFalse(AttrMap->Find(TEXT("TestValueC")) != nullptr, TEXT("Failed to add value to map"));
			AddErrorIfFalse(AttrMap->GetName(AttrMap->IndexOf(TEXT("TestValue0"))) == TEXT("TestValue0"), TEXT("Unexpected mapped value"));
			AddErrorIfFalse(AttrMap->GetName(AttrMap->IndexOf(TEXT("TestValue1"))) == TEXT("TestValue1"), TEXT("Unexpected mapped value"));
			AddErrorIfFalse(AttrMap->GetName(AttrMap->IndexOf(TEXT("TestValueA"))) == TEXT("TestValueA"), TEXT("Unexpected mapped value"));
			AddErrorIfFalse(AttrMap->GetName(AttrMap->IndexOf(TEXT("TestValueB"))) == TEXT("TestValueB"), TEXT("Unexpected mapped value"));
			AddErrorIfFalse(AttrMap->GetName(AttrMap->IndexOf(TEXT("TestValueC"))) == TEXT("TestValueC"), TEXT("Unexpected mapped value"));
			AddErrorIfFalse(AsAttr(AttrMap->Find(TEXT("TestValue0"))).Value == Value0.Value, TEXT("Unexpected mapped value"));
			AddErrorIfFalse(AsAttr(AttrMap->Find(TEXT("TestValue1"))).Value == Value1.Value, TEXT("Unexpected mapped value"));
			AddErrorIfFalse(AsAttr(AttrMap->Find(TEXT("TestValueA"))).Value == ValueA.Value, TEXT("Unexpected mapped value"));
			AddErrorIfFalse(AsAttr(AttrMap->Find(TEXT("TestValueB"))).Value == ValueB.Value, TEXT("Unexpected mapped value"));
			AddErrorIfFalse(AsAttr(AttrMap->Find(TEXT("TestValueC"))).Value == ValueC.Value, TEXT("Unexpected mapped value"));

			// Add duplicate
			bSuccess = AddAttr(TEXT("TestValue0"), Value0);

			AddErrorIfFalse(!bSuccess, TEXT("Did not failed to add duplicate value to map"));
			AddErrorIfFalse(AttrMap->Contains(TEXT("TestValue0")), TEXT("Failed to add value to map"));

			FUAFTestAttribute Value2{ -20 };
			bSuccess = AddAttr(TEXT("TestValue2"), Value2);

			AddErrorIfFalse(bSuccess, TEXT("Failed to add values to map"));
			AddErrorIfFalse(AttrMap->Contains(TEXT("TestValue2")), TEXT("Failed to add value to map"));

			bSuccess = AttrMap->Remove(TEXT("TestValue2"));

			AddErrorIfFalse(bSuccess, TEXT("Failed to remove value from map"));
			AddErrorIfFalse(!AttrMap->Contains(TEXT("TestValue2")), TEXT("Failed to remove value from map"));

			// Remove value not contained

			bSuccess = AttrMap->Remove(TEXT("TestValue2"));

			AddErrorIfFalse(!bSuccess, TEXT("Did not failed to remove missing value from map"));
			AddErrorIfFalse(!AttrMap->Contains(TEXT("TestValue2")), TEXT("Failed to remove value from map"));

			// Copy
			{
				FDynamicUnboundValueMap* AttrMapCopy = MakeDynamicUnboundValueMap(FUAFTestAttribute::StaticStruct(), Allocator);
				AttrMap->CopyTo(*AttrMapCopy);

				AddErrorIfFalse(!AttrMapCopy->IsEmpty(), TEXT("Attribute map should not be empty"));
				AddErrorIfFalse(AttrMapCopy->Num() == AttrMap->Num(), TEXT("Unexpected map size"));
				AddErrorIfFalse(AttrMapCopy->Max() == AttrMap->Num(), TEXT("Unexpected map capacity"));
				AddErrorIfFalse(AttrMapCopy->GetValueType() == AttrMap->GetValueType(), TEXT("Unexpected map value type"));

				AddErrorIfFalse(AttrMapCopy->Contains(TEXT("TestValue0")), TEXT("Failed to copy map"));
				AddErrorIfFalse(AttrMapCopy->Contains(TEXT("TestValue1")), TEXT("Failed to copy map"));
				UE_RETURN_ON_ERROR(AttrMapCopy->IndexOf(TEXT("TestValue0")) != INDEX_NONE, TEXT("Failed to copy map"));
				UE_RETURN_ON_ERROR(AttrMapCopy->IndexOf(TEXT("TestValue1")) != INDEX_NONE, TEXT("Failed to copy map"));
				AddErrorIfFalse(AttrMapCopy->Find(TEXT("TestValue0")) != nullptr, TEXT("Failed to add value to map"));
				AddErrorIfFalse(AttrMapCopy->Find(TEXT("TestValue1")) != nullptr, TEXT("Failed to add value to map"));
				AddErrorIfFalse(AttrMapCopy->GetName(AttrMapCopy->IndexOf(TEXT("TestValue0"))) == TEXT("TestValue0"), TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AttrMapCopy->GetName(AttrMapCopy->IndexOf(TEXT("TestValue1"))) == TEXT("TestValue1"), TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AsAttr(AttrMapCopy->Find(TEXT("TestValue0"))).Value == Value0.Value, TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AsAttr(AttrMapCopy->Find(TEXT("TestValue1"))).Value == Value1.Value, TEXT("Unexpected mapped value"));

				ReleaseUnboundValueMap(AttrMapCopy);
			}

			// Move
			{
				const int32 NumValues = AttrMap->Num();
				const int32 MaxValues = AttrMap->Max();

				FDynamicUnboundValueMap* AttrMapMoved = MakeDynamicUnboundValueMap(FUAFTestAttribute::StaticStruct(), Allocator);
				AttrMap->MoveTo(*AttrMapMoved);

				AddErrorIfFalse(!AttrMapMoved->IsEmpty(), TEXT("Attribute map should not be empty"));
				AddErrorIfFalse(AttrMapMoved->Num() == NumValues, TEXT("Unexpected map size"));
				AddErrorIfFalse(AttrMapMoved->Max() == MaxValues, TEXT("Unexpected map capacity"));
				AddErrorIfFalse(AttrMapMoved->GetValueType() == AttrMap->GetValueType(), TEXT("Unexpected map value type"));

				AddErrorIfFalse(AttrMap->IsEmpty(), TEXT("Attribute map should be empty"));
				AddErrorIfFalse(AttrMap->Num() == 0, TEXT("Unexpected map size"));
				AddErrorIfFalse(AttrMap->Max() == 0, TEXT("Unexpected map size"));

				AddErrorIfFalse(AttrMapMoved->Contains(TEXT("TestValue0")), TEXT("Failed to move map"));
				AddErrorIfFalse(AttrMapMoved->Contains(TEXT("TestValue1")), TEXT("Failed to move map"));
				UE_RETURN_ON_ERROR(AttrMapMoved->IndexOf(TEXT("TestValue0")) != INDEX_NONE, TEXT("Failed to move map"));
				UE_RETURN_ON_ERROR(AttrMapMoved->IndexOf(TEXT("TestValue1")) != INDEX_NONE, TEXT("Failed to move map"));
				AddErrorIfFalse(AttrMapMoved->Find(TEXT("TestValue0")) != nullptr, TEXT("Failed to add value to map"));
				AddErrorIfFalse(AttrMapMoved->Find(TEXT("TestValue1")) != nullptr, TEXT("Failed to add value to map"));
				AddErrorIfFalse(AttrMapMoved->GetName(AttrMapMoved->IndexOf(TEXT("TestValue0"))) == TEXT("TestValue0"), TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AttrMapMoved->GetName(AttrMapMoved->IndexOf(TEXT("TestValue1"))) == TEXT("TestValue1"), TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AsAttr(AttrMapMoved->Find(TEXT("TestValue0"))).Value == Value0.Value, TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AsAttr(AttrMapMoved->Find(TEXT("TestValue1"))).Value == Value1.Value, TEXT("Unexpected mapped value"));

				// Move it back to restore the original
				AttrMapMoved->MoveTo(*AttrMap);

				AddErrorIfFalse(AttrMapMoved->IsEmpty(), TEXT("Attribute map should be empty"));
				AddErrorIfFalse(AttrMapMoved->Num() == 0, TEXT("Unexpected map size"));
				AddErrorIfFalse(AttrMapMoved->Max() == 0, TEXT("Unexpected map capacity"));

				AddErrorIfFalse(!AttrMap->IsEmpty(), TEXT("Attribute map should not be empty"));
				AddErrorIfFalse(AttrMap->Num() == NumValues, TEXT("Unexpected map size"));
				AddErrorIfFalse(AttrMap->Max() == MaxValues, TEXT("Unexpected map capacity"));

				ReleaseUnboundValueMap(AttrMapMoved);
			}

			// Duplicate
			{
				FDynamicUnboundValueMap* AttrMapCopy = static_cast<FDynamicUnboundValueMap*>(AttrMap->Duplicate(Allocator));

				AddErrorIfFalse(!AttrMapCopy->IsEmpty(), TEXT("Attribute map should not be empty"));
				AddErrorIfFalse(AttrMapCopy->Num() == AttrMap->Num(), TEXT("Unexpected map size"));
				AddErrorIfFalse(AttrMapCopy->Max() == AttrMap->Num(), TEXT("Unexpected map capacity"));
				AddErrorIfFalse(AttrMapCopy->GetValueType() == AttrMap->GetValueType(), TEXT("Unexpected map value type"));

				AddErrorIfFalse(AttrMapCopy->Contains(TEXT("TestValue0")), TEXT("Failed to copy map"));
				AddErrorIfFalse(AttrMapCopy->Contains(TEXT("TestValue1")), TEXT("Failed to copy map"));
				UE_RETURN_ON_ERROR(AttrMapCopy->IndexOf(TEXT("TestValue0")) != INDEX_NONE, TEXT("Failed to copy map"));
				UE_RETURN_ON_ERROR(AttrMapCopy->IndexOf(TEXT("TestValue1")) != INDEX_NONE, TEXT("Failed to copy map"));
				AddErrorIfFalse(AttrMapCopy->Find(TEXT("TestValue0")) != nullptr, TEXT("Failed to add value to map"));
				AddErrorIfFalse(AttrMapCopy->Find(TEXT("TestValue1")) != nullptr, TEXT("Failed to add value to map"));
				AddErrorIfFalse(AttrMapCopy->GetName(AttrMapCopy->IndexOf(TEXT("TestValue0"))) == TEXT("TestValue0"), TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AttrMapCopy->GetName(AttrMapCopy->IndexOf(TEXT("TestValue1"))) == TEXT("TestValue1"), TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AsAttr(AttrMapCopy->Find(TEXT("TestValue0"))).Value == Value0.Value, TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AsAttr(AttrMapCopy->Find(TEXT("TestValue1"))).Value == Value1.Value, TEXT("Unexpected mapped value"));

				ReleaseUnboundValueMap(AttrMapCopy);
			}

			// Set sorted
			{
				FDynamicUnboundValueMap* AttrMapCopy = MakeDynamicUnboundValueMap(FUAFTestAttribute::StaticStruct(), Allocator);

				AttrMapCopy->SetSorted(
					AttrMap->Num(),
					[&AttrMap](int32 Index) { return AttrMap->GetName(Index); },
					[&AttrMap](int32 Index) { return AttrMap->GetValueView(Index); });

				AddErrorIfFalse(!AttrMapCopy->IsEmpty(), TEXT("Attribute map should not be empty"));
				AddErrorIfFalse(AttrMapCopy->Num() == AttrMap->Num(), TEXT("Unexpected map size"));
				AddErrorIfFalse(AttrMapCopy->Max() == AttrMap->Num(), TEXT("Unexpected map capacity"));
				AddErrorIfFalse(AttrMapCopy->GetValueType() == AttrMap->GetValueType(), TEXT("Unexpected map value type"));

				AddErrorIfFalse(AttrMapCopy->Contains(TEXT("TestValue0")), TEXT("Failed to copy map"));
				AddErrorIfFalse(AttrMapCopy->Contains(TEXT("TestValue1")), TEXT("Failed to copy map"));
				UE_RETURN_ON_ERROR(AttrMapCopy->IndexOf(TEXT("TestValue0")) != INDEX_NONE, TEXT("Failed to copy map"));
				UE_RETURN_ON_ERROR(AttrMapCopy->IndexOf(TEXT("TestValue1")) != INDEX_NONE, TEXT("Failed to copy map"));
				AddErrorIfFalse(AttrMapCopy->Find(TEXT("TestValue0")) != nullptr, TEXT("Failed to add value to map"));
				AddErrorIfFalse(AttrMapCopy->Find(TEXT("TestValue1")) != nullptr, TEXT("Failed to add value to map"));
				AddErrorIfFalse(AttrMapCopy->GetName(AttrMapCopy->IndexOf(TEXT("TestValue0"))) == TEXT("TestValue0"), TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AttrMapCopy->GetName(AttrMapCopy->IndexOf(TEXT("TestValue1"))) == TEXT("TestValue1"), TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AsAttr(AttrMapCopy->Find(TEXT("TestValue0"))).Value == Value0.Value, TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AsAttr(AttrMapCopy->Find(TEXT("TestValue1"))).Value == Value1.Value, TEXT("Unexpected mapped value"));

				ReleaseUnboundValueMap(AttrMapCopy);
			}

			// Set unsorted
			{
				FDynamicUnboundValueMap* AttrMapCopy = MakeDynamicUnboundValueMap(FUAFTestAttribute::StaticStruct(), Allocator);

				AttrMapCopy->SetUnsorted(
					AttrMap->Num(),
					[&AttrMap](int32 Index) { return AttrMap->GetName(AttrMap->Num() - Index - 1); },
					[&AttrMap](int32 Index) { return AttrMap->GetValueView(AttrMap->Num() - Index - 1); });

				AddErrorIfFalse(!AttrMapCopy->IsEmpty(), TEXT("Attribute map should not be empty"));
				AddErrorIfFalse(AttrMapCopy->Num() == AttrMap->Num(), TEXT("Unexpected map size"));
				AddErrorIfFalse(AttrMapCopy->Max() == AttrMap->Num(), TEXT("Unexpected map capacity"));
				AddErrorIfFalse(AttrMapCopy->GetValueType() == AttrMap->GetValueType(), TEXT("Unexpected map value type"));

				AddErrorIfFalse(AttrMapCopy->Contains(TEXT("TestValue0")), TEXT("Failed to copy map"));
				AddErrorIfFalse(AttrMapCopy->Contains(TEXT("TestValue1")), TEXT("Failed to copy map"));
				UE_RETURN_ON_ERROR(AttrMapCopy->IndexOf(TEXT("TestValue0")) != INDEX_NONE, TEXT("Failed to copy map"));
				UE_RETURN_ON_ERROR(AttrMapCopy->IndexOf(TEXT("TestValue1")) != INDEX_NONE, TEXT("Failed to copy map"));
				AddErrorIfFalse(AttrMapCopy->Find(TEXT("TestValue0")) != nullptr, TEXT("Failed to add value to map"));
				AddErrorIfFalse(AttrMapCopy->Find(TEXT("TestValue1")) != nullptr, TEXT("Failed to add value to map"));
				AddErrorIfFalse(AttrMapCopy->GetName(AttrMapCopy->IndexOf(TEXT("TestValue0"))) == TEXT("TestValue0"), TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AttrMapCopy->GetName(AttrMapCopy->IndexOf(TEXT("TestValue1"))) == TEXT("TestValue1"), TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AsAttr(AttrMapCopy->Find(TEXT("TestValue0"))).Value == Value0.Value, TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AsAttr(AttrMapCopy->Find(TEXT("TestValue1"))).Value == Value1.Value, TEXT("Unexpected mapped value"));

				ReleaseUnboundValueMap(AttrMapCopy);
			}

			// Append
			{
				FDynamicUnboundValueMap* AttrMapCopy = MakeDynamicUnboundValueMap(FUAFTestAttribute::StaticStruct(), Allocator);

				for (int32 Index = 0; Index < AttrMap->Num(); ++Index)
				{
					const bool bAppendSuccess = AttrMapCopy->Append(AttrMap->GetName(Index), AttrMap->GetValueView(Index));
					AddErrorIfFalse(bAppendSuccess, TEXT("Failed to append"));
				}

				AddErrorIfFalse(!AttrMapCopy->IsEmpty(), TEXT("Attribute map should not be empty"));
				AddErrorIfFalse(AttrMapCopy->Num() == AttrMap->Num(), TEXT("Unexpected map size"));
				AddErrorIfFalse(AttrMapCopy->GetValueType() == AttrMap->GetValueType(), TEXT("Unexpected map value type"));

				AddErrorIfFalse(AttrMapCopy->Contains(TEXT("TestValue0")), TEXT("Failed to copy map"));
				AddErrorIfFalse(AttrMapCopy->Contains(TEXT("TestValue1")), TEXT("Failed to copy map"));
				UE_RETURN_ON_ERROR(AttrMapCopy->IndexOf(TEXT("TestValue0")) != INDEX_NONE, TEXT("Failed to copy map"));
				UE_RETURN_ON_ERROR(AttrMapCopy->IndexOf(TEXT("TestValue1")) != INDEX_NONE, TEXT("Failed to copy map"));
				AddErrorIfFalse(AttrMapCopy->Find(TEXT("TestValue0")) != nullptr, TEXT("Failed to add value to map"));
				AddErrorIfFalse(AttrMapCopy->Find(TEXT("TestValue1")) != nullptr, TEXT("Failed to add value to map"));
				AddErrorIfFalse(AttrMapCopy->GetName(AttrMapCopy->IndexOf(TEXT("TestValue0"))) == TEXT("TestValue0"), TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AttrMapCopy->GetName(AttrMapCopy->IndexOf(TEXT("TestValue1"))) == TEXT("TestValue1"), TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AsAttr(AttrMapCopy->Find(TEXT("TestValue0"))).Value == Value0.Value, TEXT("Unexpected mapped value"));
				AddErrorIfFalse(AsAttr(AttrMapCopy->Find(TEXT("TestValue1"))).Value == Value1.Value, TEXT("Unexpected mapped value"));

				ReleaseUnboundValueMap(AttrMapCopy);
			}

			// Iterators
			{
				const auto GetNameProjection = [](const FDynamicUnboundValueMap::FIterator& It) { return It.GetName(); };
				const auto GetNameProjectionConst = [](const FDynamicUnboundValueMap::FConstIterator& It) { return It.GetName(); };
				const auto GetValueProjection = [](const FDynamicUnboundValueMap::FIterator& It)
				{
					return *reinterpret_cast<const FUAFTestAttribute*>(It.GetValue());
				};
				const auto GetValueProjectionConst = [](const FDynamicUnboundValueMap::FConstIterator& It)
				{
					return *reinterpret_cast<const FUAFTestAttribute*>(It.GetValue());
				};
				const auto TestValuePredicate = [](const FUAFTestAttribute& LHS, const FUAFTestAttribute& RHS) { return LHS.Value == RHS.Value; };

				AddErrorIfFalse(IteratorSize(AttrMap->CreateIterator()) == 5, TEXT("Iterator did not have expected size"));
				AddErrorIfFalse(IteratorSize(AttrMap->CreateConstIterator()) == 5, TEXT("Iterator did not have expected size"));

				AddErrorIfFalse(IteratorSortedByPredicate(AttrMap->CreateIterator(), GetNameProjection, FNameFastLess()), TEXT("Iterator should be sorted"));
				AddErrorIfFalse(IteratorSortedByPredicate(AttrMap->CreateConstIterator(), GetNameProjectionConst, FNameFastLess()), TEXT("Iterator should be sorted"));

				AddErrorIfFalse(FindWithBy(AttrMap->CreateIterator(), FName(TEXT("TestValue0")), GetNameProjection), TEXT("Iterator did not contain expected name"));
				AddErrorIfFalse(FindWithBy(AttrMap->CreateIterator(), FName(TEXT("TestValue1")), GetNameProjection), TEXT("Iterator did not contain expected name"));
				AddErrorIfFalse(FindWithBy(AttrMap->CreateIterator(), FName(TEXT("TestValueA")), GetNameProjection), TEXT("Iterator did not contain expected name"));
				AddErrorIfFalse(FindWithBy(AttrMap->CreateIterator(), FName(TEXT("TestValueB")), GetNameProjection), TEXT("Iterator did not contain expected name"));
				AddErrorIfFalse(FindWithBy(AttrMap->CreateIterator(), FName(TEXT("TestValueC")), GetNameProjection), TEXT("Iterator did not contain expected name"));

				AddErrorIfFalse(FindWithByPredicate(AttrMap->CreateIterator(), Value0, GetValueProjection, TestValuePredicate), TEXT("Iterator did not contain expected value"));
				AddErrorIfFalse(FindWithByPredicate(AttrMap->CreateIterator(), Value1, GetValueProjection, TestValuePredicate), TEXT("Iterator did not contain expected value"));
				AddErrorIfFalse(FindWithByPredicate(AttrMap->CreateIterator(), ValueA, GetValueProjection, TestValuePredicate), TEXT("Iterator did not contain expected value"));
				AddErrorIfFalse(FindWithByPredicate(AttrMap->CreateIterator(), ValueB, GetValueProjection, TestValuePredicate), TEXT("Iterator did not contain expected value"));
				AddErrorIfFalse(FindWithByPredicate(AttrMap->CreateIterator(), ValueC, GetValueProjection, TestValuePredicate), TEXT("Iterator did not contain expected value"));

				AddErrorIfFalse(FindWithBy(AttrMap->CreateConstIterator(), FName(TEXT("TestValue0")), GetNameProjectionConst), TEXT("Iterator did not contain expected name"));
				AddErrorIfFalse(FindWithBy(AttrMap->CreateConstIterator(), FName(TEXT("TestValue1")), GetNameProjectionConst), TEXT("Iterator did not contain expected name"));
				AddErrorIfFalse(FindWithBy(AttrMap->CreateConstIterator(), FName(TEXT("TestValueA")), GetNameProjectionConst), TEXT("Iterator did not contain expected name"));
				AddErrorIfFalse(FindWithBy(AttrMap->CreateConstIterator(), FName(TEXT("TestValueB")), GetNameProjectionConst), TEXT("Iterator did not contain expected name"));
				AddErrorIfFalse(FindWithBy(AttrMap->CreateConstIterator(), FName(TEXT("TestValueC")), GetNameProjectionConst), TEXT("Iterator did not contain expected name"));

				AddErrorIfFalse(FindWithByPredicate(AttrMap->CreateConstIterator(), Value0, GetValueProjectionConst, TestValuePredicate), TEXT("Iterator did not contain expected value"));
				AddErrorIfFalse(FindWithByPredicate(AttrMap->CreateConstIterator(), Value1, GetValueProjectionConst, TestValuePredicate), TEXT("Iterator did not contain expected value"));
				AddErrorIfFalse(FindWithByPredicate(AttrMap->CreateConstIterator(), ValueA, GetValueProjectionConst, TestValuePredicate), TEXT("Iterator did not contain expected value"));
				AddErrorIfFalse(FindWithByPredicate(AttrMap->CreateConstIterator(), ValueB, GetValueProjectionConst, TestValuePredicate), TEXT("Iterator did not contain expected value"));
				AddErrorIfFalse(FindWithByPredicate(AttrMap->CreateConstIterator(), ValueC, GetValueProjectionConst, TestValuePredicate), TEXT("Iterator did not contain expected value"));
			}

			// Reset
			{
				const int32 PreResetMax = AttrMap->Max();
				UScriptStruct* PreResetValueType = AttrMap->GetValueType();

				AddErrorIfFalse(!AttrMap->IsEmpty(), TEXT("Map should not be empty before reset"));
				AddErrorIfFalse(AttrMap->Num() == 5, TEXT("Unexpected map size before reset"));
				AddErrorIfFalse(PreResetMax >= 5, TEXT("Unexpected map capacity before reset"));

				AttrMap->Reset();

				AddErrorIfFalse(AttrMap->IsEmpty(), TEXT("Map should be empty after reset"));
				AddErrorIfFalse(AttrMap->Num() == 0, TEXT("Unexpected map size after reset"));
				AddErrorIfFalse(AttrMap->Max() == PreResetMax, TEXT("Reset should preserve reserved capacity"));
				AddErrorIfFalse(AttrMap->GetValueType() == PreResetValueType, TEXT("Reset should preserve value type"));

				AddErrorIfFalse(!AttrMap->Contains(TEXT("TestValue0")), TEXT("Map should not contain values after reset"));
				AddErrorIfFalse(!AttrMap->Contains(TEXT("TestValue1")), TEXT("Map should not contain values after reset"));
				AddErrorIfFalse(!AttrMap->Contains(TEXT("TestValueA")), TEXT("Map should not contain values after reset"));
				AddErrorIfFalse(!AttrMap->Contains(TEXT("TestValueB")), TEXT("Map should not contain values after reset"));
				AddErrorIfFalse(!AttrMap->Contains(TEXT("TestValueC")), TEXT("Map should not contain values after reset"));

				AddErrorIfFalse(AttrMap->IndexOf(TEXT("TestValue0")) == INDEX_NONE, TEXT("Map should not contain values after reset"));
				AddErrorIfFalse(AttrMap->Find(TEXT("TestValue0")) == nullptr, TEXT("Map should not contain values after reset"));

				AddErrorIfFalse(IteratorSize(AttrMap->CreateIterator()) == 0, TEXT("Iterator should be empty after reset"));
				AddErrorIfFalse(IteratorSize(AttrMap->CreateConstIterator()) == 0, TEXT("Iterator should be empty after reset"));

				// Re-adding after reset should work and reuse the preserved capacity
				bSuccess = true;
				bSuccess &= AddAttr(TEXT("TestValue0"), Value0);
				bSuccess &= AddAttr(TEXT("TestValue1"), Value1);

				AddErrorIfFalse(bSuccess, TEXT("Failed to add values to map after reset"));
				AddErrorIfFalse(AttrMap->Num() == 2, TEXT("Unexpected map size after re-adding"));
				AddErrorIfFalse(AttrMap->Max() == PreResetMax, TEXT("Reset should preserve reserved capacity for re-adding"));
				AddErrorIfFalse(AttrMap->Contains(TEXT("TestValue0")), TEXT("Failed to add value to map after reset"));
				AddErrorIfFalse(AttrMap->Contains(TEXT("TestValue1")), TEXT("Failed to add value to map after reset"));
				UE_RETURN_ON_ERROR(AttrMap->Find(TEXT("TestValue0")) != nullptr, TEXT("Failed to add value to map after reset"));
				UE_RETURN_ON_ERROR(AttrMap->Find(TEXT("TestValue1")) != nullptr, TEXT("Failed to add value to map after reset"));
				AddErrorIfFalse(AsAttr(AttrMap->Find(TEXT("TestValue0"))).Value == Value0.Value, TEXT("Unexpected mapped value after reset"));
				AddErrorIfFalse(AsAttr(AttrMap->Find(TEXT("TestValue1"))).Value == Value1.Value, TEXT("Unexpected mapped value after reset"));

				// Reset again, then reset on an already empty map to verify idempotency
				AttrMap->Reset();

				AddErrorIfFalse(AttrMap->IsEmpty(), TEXT("Map should be empty after second reset"));
				AddErrorIfFalse(AttrMap->Num() == 0, TEXT("Unexpected map size after second reset"));
				AddErrorIfFalse(AttrMap->Max() == PreResetMax, TEXT("Reset should preserve reserved capacity"));

				AttrMap->Reset();

				AddErrorIfFalse(AttrMap->IsEmpty(), TEXT("Map should be empty after reset on empty map"));
				AddErrorIfFalse(AttrMap->Num() == 0, TEXT("Unexpected map size after reset on empty map"));
				AddErrorIfFalse(AttrMap->Max() == PreResetMax, TEXT("Reset on empty map should preserve reserved capacity"));
			}

			ReleaseUnboundValueMap(AttrMap);
		}

		return true;
	}
}

#endif	// WITH_DEV_AUTOMATION_TESTS
