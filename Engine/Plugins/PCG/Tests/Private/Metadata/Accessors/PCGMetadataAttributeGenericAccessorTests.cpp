// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include <catch2/generators/catch_generators.hpp>

#include "PCGContext.h"
#include "Data/PCGPointArrayData.h"
#include "Tests/PCGTestsCommon.h"
#include "PCGTestsCommon.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"


TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::Metadata::Accessors::GenericAttribute", "[PCG][Accessors][GenericAttribute]")
{
	const FName DoubleAttributeName = "Double";
	
	// Preparing the data
	constexpr int32 NumPoints = 5;
	constexpr int32 Seed = 42;
	UPCGPointArrayData* PointArrayData = CreateData<UPCGPointArrayData>();

	PointArrayData->SetNumPoints(NumPoints);

	PointArrayData->AllocateProperties(EPCGPointNativeProperties::MetadataEntry);
	TPCGValueRange<int64> PointArrayDataMetadataEntryRange = PointArrayData->GetMetadataEntryValueRange(/*bAllocate=*/false);

	FPCGMetadataDomain* Domain = PointArrayData->MutableMetadata()->GetDefaultMetadataDomain();
		
	FRandomStream RandomStream(Seed);
		
	FPCGMetadataAttributeGeneric* GenericAttribute = Domain->CreateGenericAttribute<double>(DoubleAttributeName, -1.0);
	REQUIRE_NOT_EQUAL(GenericAttribute, nullptr);
	
	TUniquePtr<IPCGAttributeAccessor> DoubleAttributeAccessor = PCGAttributeAccessorHelpers::CreateAccessor(PointArrayData, FPCGAttributePropertySelector::CreateAttributeSelector(DoubleAttributeName));
	TUniquePtr<IPCGAttributeAccessorKeys> DoubleAttributeKeys = PCGAttributeAccessorHelpers::CreateKeys(PointArrayData, FPCGAttributePropertySelector::CreateAttributeSelector(DoubleAttributeName));

	REQUIRE(DoubleAttributeAccessor.IsValid());
	REQUIRE(DoubleAttributeKeys.IsValid());
	
	REQUIRE_EQUAL(PointArrayData->MutableMetadata()->GetItemCountForChild(), 0);
	REQUIRE_EQUAL(DoubleAttributeKeys->GetNum(), 5);

	TStaticArray<double, NumPoints> Values{};
	REQUIRE(DoubleAttributeAccessor->GetRange<double>(Values, 0, *DoubleAttributeKeys));

	REQUIRE(Algo::AllOf(Values, [](const double Value) { return Value == -1.0; }));

	Values = {0, 1, 2, 3, 4};
	REQUIRE(DoubleAttributeAccessor->SetRange<double>(Values, 0, *DoubleAttributeKeys));
	REQUIRE_EQUAL(PointArrayData->MutableMetadata()->GetItemCountForChild(), 5);
	
	for (int32 i = 0; i < NumPoints; ++i)
	{
		REQUIRE_EQUAL(GenericAttribute->GetValueFromItemKey<double>(PointArrayDataMetadataEntryRange[i]), i);
	}
	
	TStaticArray<double, NumPoints> ReadValues{};
	REQUIRE(DoubleAttributeAccessor->GetRange<double>(ReadValues, 0, *DoubleAttributeKeys));
	CHECK_THAT(Values, Catch::Matchers::RangeEquals(ReadValues, [](const auto& a, const auto& b){ return a == b; } ));
}