// Copyright Epic Games, Inc. All Rights Reserved.

// =============================================================================
// PCG Property Accessor Tests
//
// Tests for FPCGPropertyGenericAccessor Get/Set operations on Unreal properties.
// Validates generic read/write across multiple value types, container
// types (Array, Set, Map), property chains (struct-in-struct), non-zero property
// offsets, and custom getter/setter support.
//
// Test summary:
//  - Basic::DirectContainer:              Set/Get values through a single PropertyBag property for each type
//  - Basic::StructInStruct:               Set/Get values through a nested struct property chain
//  - Basic::WithOffset:                   Set/Get on the 3rd property in a bag, verifying the 1st and 2nd are untouched
//  - GetterSetter:                        Set/Get through a UObject property with custom Setter (divides by 2) and Getter (multiplies by 2)
//
// Types covered by Basic:
//  Double, FVector, FString, FPCGPoint, TArray<double>, TArray<FPCGPoint>,
//  TSet<double>, TMap<FString, double>, EPCGMetadataTypes (enum)
// =============================================================================

#include "PCGPropertyAccessorTests.h"

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "PCGTestsCommon.h"
#include "Metadata/PCGMetadataAttributeTestsCommonHelper.h"

#include <catch2/generators/catch_generators.hpp>

#include "Data/PCGPointArrayData.h"
#include "Helpers/PCGPropertyHelpers.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/Accessors/PCGPropertyAccessor.h"

// Tests that FPCGPropertyGenericAccessor can Set and Get values for various types, through direct containers, nested struct chains, and properties at non-zero offsets within a PropertyBag.
TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::Metadata::Accessors::Properties::Basic", "[PCG][Properties]")
{
	constexpr int32 Seed = 42;
	constexpr int32 NumInstances = 128;
	
	auto Tester = [this]<typename T, typename ReadType>(PCGAttributeTestsCommonHelper::TypedAttributeTester<T, ReadType> AttributeTester)
	{
		static const FName PropertyName = "NewProperty";

		const FPropertyBagPropertyDesc Desc = PCGPropertyHelpers::CreatePropertyBagDescWithMetadataType(PropertyName, AttributeTester.ExpectedDesc);
		
		// @hack: Add a dummy "complex" property to bypass the ZeroConstructor flag set on the property bag if all the properties are "simple".
		// At the moment, having a property bag into a property bag doesn't increment the property bag ref count correctly if the property bag is marked "ZeroConstructor".
		const FPropertyBagPropertyDesc ComplexDesc("Dummy", EPropertyBagContainerType::None, EPropertyBagPropertyType::Text);
		
		const UPropertyBag* PropertyBag = UPropertyBag::GetOrCreateFromDescs({Desc, ComplexDesc});
		REQUIRE_NOT_EQUAL(PropertyBag, nullptr);
		
		const FPropertyBagPropertyDesc* AddedDesc = PropertyBag->FindPropertyDescByName(PropertyName);
		REQUIRE_NOT_EQUAL(AddedDesc, nullptr);
		
		SECTION("Direct Container")
		{
			TArray<FInstancedPropertyBag> Instances;
			TArray<void*> InstancesMemory;
			Instances.Reserve(NumInstances);
			InstancesMemory.Reserve(NumInstances);
			
			for (int32 i = 0; i < NumInstances; ++i)
			{
				Instances.Emplace_GetRef().InitializeFromBagStruct(PropertyBag);
				REQUIRE(Instances[i].IsValid());
				InstancesMemory.Add(Instances[i].GetMutableValue().GetMemory());
			}
			
			FRandomStream RandomStream(Seed);
			TArray<T> ValuesToAdd{};
			ValuesToAdd.Reserve(NumInstances);
			
			for (int32 i = 0; i < NumInstances; ++i)
			{
				AttributeTester.GenerateRandom(RandomStream, ValuesToAdd.Emplace_GetRef());
			}
			
			FPCGPropertyGenericAccessor Accessor(AddedDesc->CachedProperty);
			FPCGAttributeAccessorKeysGenericPtrs Keys(InstancesMemory);
		
			REQUIRE(Accessor.GetUnderlyingDesc().IsSameType(AttributeTester.ExpectedDesc));
		
			REQUIRE(Accessor.SetRange<T>(ValuesToAdd, /*Index=*/0, Keys));
		
			TArray<ReadType> ReadValues;
			ReadValues.SetNum(NumInstances);
			REQUIRE(Accessor.GetRange<ReadType>(ReadValues,  /*Index=*/0, Keys));
		
			CHECK_THAT(ValuesToAdd, Catch::Matchers::RangeEquals(ReadValues, [&AttributeTester](const auto& a, const auto& b){ return AttributeTester.Verify(a, b); } ));
		}
		
		SECTION("Struct in Struct")
		{
			static const FName InnerStructName = "Inner";
			TArray<FInstancedPropertyBag> OuterInstances;
			TArray<void*> OuterInstancesMemory;
			OuterInstances.Reserve(NumInstances);
			OuterInstancesMemory.Reserve(NumInstances);
			
			FPropertyBagPropertyDesc InnerDesc(InnerStructName, EPropertyBagPropertyType::Struct, PropertyBag);
			const UPropertyBag* OuterPropertyBag = UPropertyBag::GetOrCreateFromDescs({InnerDesc});
			
			for (int32 i = 0; i < NumInstances; ++i)
			{
				OuterInstances.Emplace_GetRef().InitializeFromBagStruct(OuterPropertyBag);
				REQUIRE(OuterInstances[i].IsValid());
				OuterInstancesMemory.Add(OuterInstances[i].GetMutableValue().GetMemory());
			}
			
			const FPropertyBagPropertyDesc* InnerAddedDesc = OuterPropertyBag->FindPropertyDescByName(InnerStructName);
			REQUIRE_NOT_EQUAL(InnerAddedDesc, nullptr);
			
			// Offset seed to get another value
			FRandomStream RandomStream(Seed+1);
			TArray<T> ValuesToAdd{};
			ValuesToAdd.Reserve(NumInstances);
			
			for (int32 i = 0; i < NumInstances; ++i)
			{
				AttributeTester.GenerateRandom(RandomStream, ValuesToAdd.Emplace_GetRef());
			}
			
			FPCGPropertyGenericAccessor Accessor(AddedDesc->CachedProperty, {InnerAddedDesc->CachedProperty});
			FPCGAttributeAccessorKeysGenericPtrs Keys(OuterInstancesMemory);
		
			REQUIRE(Accessor.GetUnderlyingDesc().IsSameType(AttributeTester.ExpectedDesc));
		
			REQUIRE(Accessor.SetRange<T>(ValuesToAdd, /*Index=*/0, Keys));
			
			TArray<ReadType> ReadValues;
			ReadValues.SetNum(NumInstances);
			REQUIRE(Accessor.GetRange<ReadType>(ReadValues,  /*Index=*/0, Keys));
			
			CHECK_THAT(ValuesToAdd, Catch::Matchers::RangeEquals(ReadValues, [&AttributeTester](const auto& a, const auto& b){ return AttributeTester.Verify(a, b); } ));
		}

		 SECTION("With offset")
		 {
		 	// Add the same property thrice, and try to access the last one
			// @hack: Add a dummy "complex" property to bypass the ZeroConstructor flag set on the property bag if all the properties are "simple".
			// At the moment, having a property bag into a property bag doesn't increment the property bag ref count correctly if the property bag is marked "ZeroConstructor".
			const FPropertyBagPropertyDesc Desc1("Dummy", EPropertyBagContainerType::None, EPropertyBagPropertyType::Text);
		 	const FPropertyBagPropertyDesc Desc2 = PCGPropertyHelpers::CreatePropertyBagDescWithMetadataType("SecondProp", AttributeTester.ExpectedDesc);
		 	const FPropertyBagPropertyDesc Desc3 = PCGPropertyHelpers::CreatePropertyBagDescWithMetadataType(PropertyName, AttributeTester.ExpectedDesc);
		 	const UPropertyBag* BulkyPropertyBag = UPropertyBag::GetOrCreateFromDescs({Desc1, Desc2, Desc3});
		 	REQUIRE_NOT_EQUAL(BulkyPropertyBag, nullptr);
		
		 	TArray<FInstancedPropertyBag> BulkyInstances;
		 	TArray<void*> BulkyInstancesMemory;
		 	BulkyInstances.Reserve(NumInstances);
		 	BulkyInstancesMemory.Reserve(NumInstances);
		
		 	for (int32 i = 0; i < NumInstances; ++i)
		 	{
		 		BulkyInstances.Emplace_GetRef().InitializeFromBagStruct(BulkyPropertyBag);
		 		REQUIRE(BulkyInstances[i].IsValid());
		 		BulkyInstancesMemory.Add(BulkyInstances[i].GetMutableValue().GetMemory());
		 	}
		
		 	const FPropertyBagPropertyDesc* BulkyAddedDesc1 = BulkyPropertyBag->FindPropertyDescByName("Dummy");
		 	const FPropertyBagPropertyDesc* BulkyAddedDesc2 = BulkyPropertyBag->FindPropertyDescByName("SecondProp");
		 	const FPropertyBagPropertyDesc* BulkyAddedDesc3 = BulkyPropertyBag->FindPropertyDescByName(PropertyName);
		 	REQUIRE_NOT_EQUAL(BulkyAddedDesc1, nullptr);
		 	REQUIRE_NOT_EQUAL(BulkyAddedDesc2, nullptr);
		 	REQUIRE_NOT_EQUAL(BulkyAddedDesc3, nullptr);
		 	
		 	// Offset seed to get another value
		 	FRandomStream RandomStream(Seed+2);
		 	TArray<T> ValuesToAdd{};
		 	ValuesToAdd.Reserve(NumInstances);
		
		 	for (int32 i = 0; i < NumInstances; ++i)
		 	{
		 		AttributeTester.GenerateRandom(RandomStream, ValuesToAdd.Emplace_GetRef());
		 	}
		
		 	FPCGPropertyGenericAccessor Accessor(BulkyAddedDesc3->CachedProperty);
		 	FPCGAttributeAccessorKeysGenericPtrs Keys(BulkyInstancesMemory);
		
		 	REQUIRE(Accessor.GetUnderlyingDesc().IsSameType(AttributeTester.ExpectedDesc));
		
		 	REQUIRE(Accessor.SetRange<T>(ValuesToAdd, /*Index=*/0, Keys));
		 	
		 	// Verify that the values are set correctly
		 	FInstancedPropertyBag EmptyInstance;
		 	EmptyInstance.InitializeFromBagStruct(BulkyPropertyBag);
		 	for (int32 i = 0; i < NumInstances; ++i)
		 	{
		 		REQUIRE(BulkyAddedDesc1->CachedProperty->Identical_InContainer(BulkyInstances[i].GetValue().GetMemory(), EmptyInstance.GetValue().GetMemory()));
		 		REQUIRE(BulkyAddedDesc2->CachedProperty->Identical_InContainer(BulkyInstances[i].GetValue().GetMemory(), EmptyInstance.GetValue().GetMemory()));
		 		REQUIRE_FALSE(BulkyAddedDesc3->CachedProperty->Identical_InContainer(BulkyInstances[i].GetValue().GetMemory(), EmptyInstance.GetValue().GetMemory()));
		 	}
		
		 	TArray<ReadType> ReadValues;
		 	ReadValues.SetNum(NumInstances);
		 	REQUIRE(Accessor.GetRange<ReadType>(ReadValues,  /*Index=*/0, Keys));
		
		 	CHECK_THAT(ValuesToAdd, Catch::Matchers::RangeEquals(ReadValues, [&AttributeTester](const auto& a, const auto& b){ return AttributeTester.Verify(a, b); } ));
		 }
	};
	
	SECTION("Double Attribute")
	{
		Tester(PCGAttributeTestsCommonHelper::DoubleTester());
	}
	
	SECTION("Vector Attribute")
	{
		Tester(PCGAttributeTestsCommonHelper::VectorTester_Basic());
	}
	
	SECTION("String Attribute")
	{
		Tester(PCGAttributeTestsCommonHelper::StringTester());
	}
	
	SECTION("FPCGPoint Attribute")
	{		
		Tester(PCGAttributeTestsCommonHelper::FPCGPointTester());
	}
	
	SECTION("Array of Double Attribute")
	{		
		Tester(PCGAttributeTestsCommonHelper::ArrayAccessorDoubleTester());
	}
	
	SECTION("Array of FPCGPoint Attribute")
	{	
		Tester(PCGAttributeTestsCommonHelper::ArrayAccessorFPCGPointTester());
	}
	
	SECTION("Set of Double Attribute")
	{		
		Tester(PCGAttributeTestsCommonHelper::SetDoubleTester());
	}
	
	SECTION("Map of String -> Double Attribute")
	{
		Tester(PCGAttributeTestsCommonHelper::MapStringDoubleTester());
	}
	
	SECTION("Enum attribute")
	{
		Tester(PCGAttributeTestsCommonHelper::EnumTester());
	}
}

// Tests that FPCGPropertyGenericAccessor correctly invokes custom UObject Setter/Getter when writing and reading a property, verifying the stored value is transformed (divided by 2) and the read value round-trips back to the original.
TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::Metadata::Accessors::Properties::GetterSetter", "[PCG][Properties]")
{
	constexpr int32 Seed = 42;
	constexpr int32 NumInstances = 128;
	
	TArray<UPCGPropertyAccessorTestsGetterSetter*> Instances;
	TArray<void*> InstancesMemory;
	Instances.Reserve(NumInstances);
	InstancesMemory.Reserve(NumInstances);
			
	for (int32 i = 0; i < NumInstances; ++i)
	{
		Instances.Add(FPCGContext::NewObject_AnyThread<UPCGPropertyAccessorTestsGetterSetter>(GetContext()));
		InstancesMemory.Add(Instances[i]);
	}
			
	// Offset seed to get another value
	FRandomStream RandomStream(Seed+1);
	TArray<double> ValuesToAdd{};
	ValuesToAdd.Reserve(NumInstances);
			
	for (int32 i = 0; i < NumInstances; ++i)
	{
		ValuesToAdd.Add(RandomStream.FRand());
	}
	
	const FProperty* Property = UPCGPropertyAccessorTestsGetterSetter::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UPCGPropertyAccessorTestsGetterSetter, Value));
	REQUIRE(Property);
	REQUIRE(Property->HasSetter());
	REQUIRE(Property->HasGetter());
	
	FPCGPropertyGenericAccessor Accessor(Property);
	FPCGAttributeAccessorKeysGenericPtrs Keys(InstancesMemory);
		
	REQUIRE(Accessor.GetUnderlyingDesc().IsSameType(PCG::Private::GetDefaultAttributeDesc<double>()));
	
	REQUIRE(Accessor.SetRange<double>(ValuesToAdd, /*Index=*/0, Keys));
	
	// Verify that the value is stored as expected
	TArray<double> StoredValues;
	StoredValues.Reserve(NumInstances);
	Algo::Transform(Instances, StoredValues, [](const UPCGPropertyAccessorTestsGetterSetter* Obj) { return Obj->Value; });
	REQUIRE_THAT(ValuesToAdd, Catch::Matchers::RangeEquals(StoredValues, [](const double a, const double b){ return FMath::IsNearlyEqual(a / 2.0, b); }));
		
	TArray<double> ReadValues;
	ReadValues.SetNum(NumInstances);
	REQUIRE(Accessor.GetRange<double>(ReadValues,  /*Index=*/0, Keys));
		
	CHECK_THAT(ValuesToAdd, Catch::Matchers::RangeEquals(ReadValues, [](const double a, const double b){ return FMath::IsNearlyEqual(a, b); }));
}