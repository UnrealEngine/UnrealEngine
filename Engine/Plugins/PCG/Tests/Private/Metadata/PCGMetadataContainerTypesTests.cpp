// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGTestsCommon.h"

#include "Data/PCGPointArrayData.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include "TestHarness.h"

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::MetadataContainers", "[PCG][MetadataContainers]")
{
	// Since the containers are meant to be created by the generic attributes, we'll use the generic attributes
	// to populate them
	
	// Preparing the data
	constexpr int32 NumPoints = 1;
	UPCGPointArrayData* PointArrayData = CreateData<UPCGPointArrayData>();

	PointArrayData->SetNumPoints(NumPoints);

	PointArrayData->AllocateProperties(EPCGPointNativeProperties::MetadataEntry);
	TPCGValueRange<int64> PointArrayDataMetadataEntryRange = PointArrayData->GetMetadataEntryValueRange(/*bAllocate=*/false);
	
	FPCGMetadataDomain* Domain = PointArrayData->MutableMetadata()->GetDefaultMetadataDomain();
	PointArrayDataMetadataEntryRange[0] = Domain->AddEntry();
	
	SECTION("TScriptSetWrapper")
	{
		FPCGMetadataAttributeGeneric* SetGenericAttribute = Domain->CreateGenericAttribute<TSet<double>>("SetAttr", TSet<double>{}, false, false);
		REQUIRE_NOT_EQUAL(SetGenericAttribute, nullptr);
		
		const TSet<double> Values = {1.0, 2.0, 5.0, 3.0};
		
		SetGenericAttribute->SetValues<TSet<double>>(PointArrayDataMetadataEntryRange, {Values});
		PCG::TScriptSetWrapper<double> SetWrapper{};
		SetGenericAttribute->GetValuesFromItemKeys<PCG::TScriptSetWrapper<double>>(PCGValueRangeHelpers::MakeConstValueRange(PointArrayDataMetadataEntryRange), MakeArrayView(&SetWrapper, 1));
		
		REQUIRE(SetWrapper.IsValid());
		
		SECTION("Num")
		{
			REQUIRE(SetWrapper.Num() == Values.Num());
		}
		
		SECTION("Contains")
		{
			REQUIRE(SetWrapper.Contains(1.0));
			REQUIRE(SetWrapper.Contains(2.0));
			REQUIRE(SetWrapper.Contains(5.0));
			REQUIRE(SetWrapper.Contains(3.0));
			REQUIRE_FALSE(SetWrapper.Contains(4.0));
			REQUIRE_FALSE(SetWrapper.Contains(6.0));
		}
		
		SECTION("ForEach")
		{
			double Sum = 0.0;
			SetWrapper.ForEach([&Sum](double Value) { Sum += Value; });
			REQUIRE_EQUAL(Sum, 11.0);
		}
		
		SECTION("Intersection")
		{
			const TSet<double> Other = {2.0, 5.0, 4.0};
			TSet<double> Intersection = SetWrapper.Intersection(Other);
			REQUIRE_EQUAL(Intersection.Num(), 2);
			REQUIRE_FALSE(Intersection.Contains(1.0));
			REQUIRE(Intersection.Contains(2.0));
			REQUIRE(Intersection.Contains(5.0));
			REQUIRE_FALSE(Intersection.Contains(3.0));
			REQUIRE_FALSE(Intersection.Contains(4.0));
			REQUIRE_FALSE(Intersection.Contains(6.0));
		}
		
		SECTION("Union")
		{
			const TSet<double> Other = {2.0, 5.0, 4.0};
			TSet<double> Union = SetWrapper.Union(Other);
			REQUIRE_EQUAL(Union.Num(), 5);
			REQUIRE(Union.Contains(1.0));
			REQUIRE(Union.Contains(2.0));
			REQUIRE(Union.Contains(5.0));
			REQUIRE(Union.Contains(3.0));
			REQUIRE(Union.Contains(4.0));
			REQUIRE_FALSE(Union.Contains(6.0));
		}

		SECTION("Copy")
		{
			TSet<double> Copy = static_cast<TSet<double>>(SetWrapper);
			REQUIRE_EQUAL(Copy.Num(), 4);
			REQUIRE(Copy.Contains(1.0));
			REQUIRE(Copy.Contains(2.0));
			REQUIRE(Copy.Contains(5.0));
			REQUIRE(Copy.Contains(3.0));
			REQUIRE_FALSE(Copy.Contains(4.0));
			REQUIRE_FALSE(Copy.Contains(6.0));
		}
	}
	
	SECTION("TScriptMapWrapper")
	{
		FPCGMetadataAttributeGeneric* MapGenericAttribute = Domain->CreateGenericAttribute<TMap<FString, double>>("MapAttr", TMap<FString, double>{}, false, false);
		REQUIRE_NOT_EQUAL(MapGenericAttribute, nullptr);
		
		TMap<FString, double> Values = 
		{
			{TEXT("Hey"), 2.0},
			{TEXT("Ho"), 5.0}
		};
		
		MapGenericAttribute->SetValues<TMap<FString, double>>(PointArrayDataMetadataEntryRange, {Values});
		PCG::TScriptMapWrapper<FString, double> MapWrapper{};
		MapGenericAttribute->GetValuesFromItemKeys<PCG::TScriptMapWrapper<FString, double>>(PCGValueRangeHelpers::MakeConstValueRange(PointArrayDataMetadataEntryRange), MakeArrayView(&MapWrapper, 1));
		
		REQUIRE(MapWrapper.IsValid());
		
		SECTION("Num")
		{
			REQUIRE(MapWrapper.Num() == Values.Num());
		}
		
		SECTION("Contains")
		{
			REQUIRE(MapWrapper.Contains(TEXT("Hey")));
			REQUIRE(MapWrapper.Contains(TEXT("Ho")));
			REQUIRE_FALSE(MapWrapper.Contains(TEXT("Ah")));
		}
		
		SECTION("Find")
		{
			REQUIRE_EQUAL(*MapWrapper.Find(TEXT("Hey")), 2.0);
			REQUIRE_EQUAL(*MapWrapper.Find(TEXT("Ho")), 5.0);
			REQUIRE_EQUAL(MapWrapper.Find(TEXT("Ah")), nullptr);
		}
		
		SECTION("operator[]")
		{
			REQUIRE_EQUAL(MapWrapper[TEXT("Hey")], 2.0);
			REQUIRE_EQUAL(MapWrapper[TEXT("Ho")], 5.0);
		}
		
		SECTION("Copy")
		{
			TMap<FString, double> Copy = static_cast<TMap<FString, double>>(MapWrapper);
			REQUIRE_EQUAL(Copy.Num(), 2);
			REQUIRE_EQUAL(Copy[TEXT("Hey")], 2.0);
			REQUIRE_EQUAL(Copy[TEXT("Ho")], 5.0);
			REQUIRE_FALSE(Copy.Contains(TEXT("Ah")));
		}
		
		SECTION("ForEach")
		{
			FString SumString{};
			double Sum = 0.0;
			
			MapWrapper.ForEach([&SumString, &Sum](const FString& Key, const double& Value)
				{
					SumString += Key;
					Sum += Value;
				});
				
			REQUIRE_EQUAL(SumString, TEXT("HeyHo"));
			REQUIRE_EQUAL(Sum, 7.0);
		}
	}
}