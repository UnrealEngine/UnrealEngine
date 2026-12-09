// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGTestsCommon.h"

#include "PCGContext.h"
#include "PCGParamData.h"
#include "Data/PCGMultiDomainData.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGSplineData.h"
#include "Elements/Metadata/PCGMetadataPartition.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "TestHarness.h"

/**
 * Element-level tests for partition index assignment.
 * Exercises bAssignIndexPartition and bDoNotPartition settings on the element.
 */
TEST_CASE_METHOD(PCGTests::FPCGSingleElementBaseTest<UPCGMetadataPartitionSettings>, "PCG::AttributePartition::Element::PartitionIndex", "[PCG][AttributePartition]")
{
	static const FName PartitionIndexAttributeName = TEXT("PartitionIndex");

	TypedSettings->PartitionAttributeSelectors[0].SetPointProperty(EPCGPointProperties::Density);
	TypedSettings->bAssignIndexPartition = true;
	TypedSettings->PartitionIndexAttributeName = PartitionIndexAttributeName;

	UPCGPointArrayData* PointData = NewObject<UPCGPointArrayData>();
	PointData->SetNumPoints(100);
	TPCGValueRange<float> DensityRange = PointData->GetDensityValueRange();
	for (int32 i = 0; i < 100; ++i)
	{
		DensityRange[i] = static_cast<float>(i % 10);
	}

	FPCGTaggedData& InputTaggedData = InputData.TaggedData.Emplace_GetRef();
	InputTaggedData.Data = PointData;
	InputTaggedData.Pin = PCGPinConstants::DefaultInputLabel;

	SECTION("Partition with index assigns correct index per partition")
	{
		TypedSettings->bDoNotPartition = false;

		ExecuteElement();

		REQUIRE_EQUAL(Context->OutputData.TaggedData.Num(), 10);

		for (int32 i = 0; i < Context->OutputData.TaggedData.Num(); ++i)
		{
			const UPCGBasePointData* OutputPointData = Cast<const UPCGBasePointData>(Context->OutputData.TaggedData[i].Data);
			REQUIRE_NOT_EQUAL(OutputPointData, nullptr);
			CHECK(OutputPointData->GetNumPoints() == 10);

			const FPCGMetadataAttribute<int32>* PartitionIndexAttribute = OutputPointData->Metadata->GetConstTypedAttribute<int32>(PartitionIndexAttributeName);
			REQUIRE_NOT_EQUAL(PartitionIndexAttribute, nullptr);

			const TConstPCGValueRange<float> OutDensityRange = OutputPointData->GetConstDensityValueRange();
			const TConstPCGValueRange<int64> MetadataEntryRange = OutputPointData->GetConstMetadataEntryValueRange();

			const float FirstDensity = OutDensityRange[0];
			for (int32 j = 0; j < OutputPointData->GetNumPoints(); ++j)
			{
				CHECK(OutDensityRange[j] == FirstDensity);
				CHECK(PartitionIndexAttribute->GetValueFromItemKey(MetadataEntryRange[j]) == i);
			}
		}
	}

	SECTION("No partition with index assigns bucket index without splitting")
	{
		TypedSettings->bDoNotPartition = true;

		ExecuteElement();

		REQUIRE_EQUAL(Context->OutputData.TaggedData.Num(), 1);

		const UPCGBasePointData* OutputPointData = Cast<const UPCGBasePointData>(Context->OutputData.TaggedData[0].Data);
		REQUIRE_NOT_EQUAL(OutputPointData, nullptr);
		CHECK(OutputPointData->GetNumPoints() == 100);

		const FPCGMetadataAttribute<int32>* PartitionIndexAttribute = OutputPointData->Metadata->GetConstTypedAttribute<int32>(PartitionIndexAttributeName);
		REQUIRE_NOT_EQUAL(PartitionIndexAttribute, nullptr);

		const TConstPCGValueRange<float> OutDensityRange = OutputPointData->GetConstDensityValueRange();
		const TConstPCGValueRange<int64> MetadataEntryRange = OutputPointData->GetConstMetadataEntryValueRange();

		for (int32 j = 0; j < OutputPointData->GetNumPoints(); ++j)
		{
			const int32 ExpectedIndex = FMath::FloorToInt32(OutDensityRange[j]);
			CHECK(PartitionIndexAttribute->GetValueFromItemKey(MetadataEntryRange[j]) == ExpectedIndex);
		}
	}
}

/**
 * Element-level test for parameter override of partition selectors.
 * Exercises the PartitionAttributeNames override pin with comma-separated selectors.
 */
TEST_CASE_METHOD(PCGTests::FPCGSingleElementBaseTest<UPCGMetadataPartitionSettings>, "PCG::AttributePartition::Element::ParameterOverride", "[PCG][AttributePartition]")
{
	UPCGParamData* OverrideParamData = NewObject<UPCGParamData>();
	FPCGMetadataAttribute<FString>* OverrideAttribute = OverrideParamData->Metadata->CreateAttribute<FString>(
		TEXT(""), TEXT("$Position.X,$Position.Y"), false, false);
	check(OverrideAttribute);
	OverrideParamData->Metadata->AddEntry();

	FPCGTaggedData& OverrideTaggedData = InputData.TaggedData.Emplace_GetRef();
	OverrideTaggedData.Data = OverrideParamData;
	OverrideTaggedData.Pin = GET_MEMBER_NAME_CHECKED(UPCGMetadataPartitionSettings, PartitionAttributeNames);

	UPCGPointArrayData* PointData = NewObject<UPCGPointArrayData>();
	PointData->SetNumPoints(20);
	TPCGValueRange<FTransform> TransformRange = PointData->GetTransformValueRange();
	for (int32 i = 0; i < 20; ++i)
	{
		// Small jitter on Y for second half to verify floating point equality tolerance
		const double Jitter = i >= 10 ? UE_DOUBLE_SMALL_NUMBER : 0.0;
		TransformRange[i].SetLocation(FVector(i % 10, i % 5 + Jitter, 0.0));
	}

	FPCGTaggedData& InputTaggedData = InputData.TaggedData.Emplace_GetRef();
	InputTaggedData.Data = PointData;
	InputTaggedData.Pin = PCGPinConstants::DefaultInputLabel;

	ExecuteElement();

	REQUIRE_EQUAL(Context->OutputData.TaggedData.Num(), 10);

	for (int32 i = 0; i < Context->OutputData.TaggedData.Num(); ++i)
	{
		const UPCGBasePointData* OutputPointData = Cast<const UPCGBasePointData>(Context->OutputData.TaggedData[i].Data);
		REQUIRE_NOT_EQUAL(OutputPointData, nullptr);
		CHECK(OutputPointData->GetNumPoints() == 2);

		const TConstPCGValueRange<FTransform> OutTransformRange = OutputPointData->GetConstTransformValueRange();
		const FVector FirstLoc = OutTransformRange[0].GetLocation();
		for (int32 j = 1; j < OutputPointData->GetNumPoints(); ++j)
		{
			CHECK(FirstLoc.Equals(OutTransformRange[j].GetLocation()));
		}
	}
}

namespace PCGMetadataPartitionElementTests
{
	static const FName AttrA = TEXT("AttrA");
	static const FName AttrB = TEXT("AttrB");
	static const FName AttrD = TEXT("AttrD");
	static const FName UnknownDomainName = TEXT("Unknown");
	static const FName PartitionIndexAttributeName = TEXT("PartitionIndex");

	/** Single element fixture where the keys of the multi-domain test data follow its elements. */
	class FMultiDomainTest : public PCGTests::FPCGSingleElementBaseTest<UPCGMetadataPartitionSettings>
	{
	public:
		static FPCGAttributePropertyInputSelector MakeSelector(const FName AttributeName, const FName DomainName = NAME_None)
		{
			return FPCGAttributePropertySelector::CreateAttributeSelector<FPCGAttributePropertyInputSelector>(AttributeName, DomainName);
		}

		static void SetupDataDomainIntAttribute(UPCGData* Data, const FName AttributeName, const int32 Value)
		{
			FPCGMetadataDomain* DataDomain = Data->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Data);
			check(DataDomain);
			FPCGMetadataAttribute<int32>* Attr = DataDomain->CreateAttribute<int32>(AttributeName, 0, /*bAllowInterpolation=*/false, /*bOverrideParent=*/false);
			check(Attr);
			Attr->SetValue(DataDomain->AddEntry(), Value);
		}

		static bool HasAttribute(const UPCGData* Data, const FPCGMetadataDomainID& DomainID, const FName AttributeName)
		{
			const FPCGMetadataDomain* Domain = Data->ConstMetadata()->GetConstMetadataDomain(DomainID);
			return Domain && Domain->HasAttribute(AttributeName);
		}

		/**
		 *       Elements1 (default)    Elements2    Data
		 * Elem   AttrA                  AttrB        AttrD
		 *   0      1                      7            42
		 *   1      2                      8
		 *   2      1                      7
		 *   3      2                      8
		 *   4                             7
		 */
		static UPCGMultiDomainData* CreateMultiDomainData()
		{
			using namespace PCGMultiDomainDataConstants;

			UPCGMultiDomainData* Data = NewObject<UPCGMultiDomainData>();

			Data->SetNumElements1(4);
			Data->CreateAttributeWithValues<int32>(Elements1DomainID, AttrA, {1, 2, 1, 2});

			Data->SetNumElements2(5);
			Data->CreateAttributeWithValues<int32>(Elements2DomainID, AttrB, {7, 8, 7, 8, 7});

			SetupDataDomainIntAttribute(Data, AttrD, 42);

			return Data;
		}

		void AddInput(const UPCGData* Data)
		{
			FPCGTaggedData& TaggedData = InputData.TaggedData.Emplace_GetRef();
			TaggedData.Data = Data;
			TaggedData.Pin = PCGPinConstants::DefaultInputLabel;
		}

		void ExecuteElementExpectingErrors()
		{
			FSuppressErrorsScope SuppressErrors(*this);
			ExecuteElement();
			CHECK(NumErrors > 0);
		}

	private:
		FPCGMultiDomainDataAccessorScope AccessorScope;
	};
}

/**
 * Element-level tests on data that has more than one multi-entry domain.
 * The partition, and the partition index if any, have to end up on the domain of the selectors.
 */
TEST_CASE_METHOD(PCGMetadataPartitionElementTests::FMultiDomainTest, "PCG::AttributePartition::Element::MultiDomain", "[PCG][AttributePartition]")
{
	using namespace PCGMetadataPartitionElementTests;
	using namespace PCGMultiDomainDataConstants;

	AddInput(CreateMultiDomainData());

	SECTION("Partition on the default domain")
	{
		TypedSettings->PartitionAttributeSelectors = {MakeSelector(AttrA)};

		ExecuteElement();

		CHECK(NumErrors == 0);
		REQUIRE_EQUAL(Context->OutputData.TaggedData.Num(), 2);

		const TArray<TArray<int32>> ExpectedAttrA = {{1, 1}, {2, 2}};

		for (int32 i = 0; i < Context->OutputData.TaggedData.Num(); ++i)
		{
			const UPCGMultiDomainData* OutData = Cast<const UPCGMultiDomainData>(Context->OutputData.TaggedData[i].Data);
			REQUIRE_NOT_EQUAL(OutData, nullptr);

			CHECK(OutData->GetAttributeValues<int32>(Elements1DomainID, AttrA) == ExpectedAttrA[i]);
			CHECK(OutData->GetAttributeValues<int32>(Elements2DomainID, AttrB) == TArray<int32>({7, 8, 7, 8, 7}));
		}
	}

	SECTION("Partition on another domain")
	{
		TypedSettings->PartitionAttributeSelectors = {MakeSelector(AttrB, Elements2DomainName)};

		ExecuteElement();

		CHECK(NumErrors == 0);
		REQUIRE_EQUAL(Context->OutputData.TaggedData.Num(), 2);

		const TArray<TArray<int32>> ExpectedAttrB = {{7, 7, 7}, {8, 8}};

		for (int32 i = 0; i < Context->OutputData.TaggedData.Num(); ++i)
		{
			const UPCGMultiDomainData* OutData = Cast<const UPCGMultiDomainData>(Context->OutputData.TaggedData[i].Data);
			REQUIRE_NOT_EQUAL(OutData, nullptr);

			CHECK(OutData->GetAttributeValues<int32>(Elements2DomainID, AttrB) == ExpectedAttrB[i]);
			CHECK(OutData->GetAttributeValues<int32>(Elements1DomainID, AttrA) == TArray<int32>({1, 2, 1, 2}));
		}
	}

	SECTION("Partition with index creates the index on the partitioned domain")
	{
		TypedSettings->PartitionAttributeSelectors = {MakeSelector(AttrB, Elements2DomainName)};
		TypedSettings->bAssignIndexPartition = true;
		TypedSettings->bDoNotPartition = false;
		TypedSettings->PartitionIndexAttributeName = PartitionIndexAttributeName;

		ExecuteElement();

		CHECK(NumErrors == 0);
		REQUIRE_EQUAL(Context->OutputData.TaggedData.Num(), 2);

		const TArray<TArray<int32>> ExpectedPartitionIndex = {{0, 0, 0}, {1, 1}};

		for (int32 i = 0; i < Context->OutputData.TaggedData.Num(); ++i)
		{
			const UPCGMultiDomainData* OutData = Cast<const UPCGMultiDomainData>(Context->OutputData.TaggedData[i].Data);
			REQUIRE_NOT_EQUAL(OutData, nullptr);

			CHECK(OutData->GetAttributeValues<int32>(Elements2DomainID, PartitionIndexAttributeName) == ExpectedPartitionIndex[i]);
			CHECK_FALSE(HasAttribute(OutData, Elements1DomainID, PartitionIndexAttributeName));
			CHECK_FALSE(HasAttribute(OutData, PCGMetadataDomainID::Data, PartitionIndexAttributeName));
		}
	}

	SECTION("No partition with index writes the bucket index on the partitioned domain")
	{
		TypedSettings->PartitionAttributeSelectors = {MakeSelector(AttrB, Elements2DomainName)};
		TypedSettings->bAssignIndexPartition = true;
		TypedSettings->bDoNotPartition = true;
		TypedSettings->PartitionIndexAttributeName = PartitionIndexAttributeName;

		ExecuteElement();

		CHECK(NumErrors == 0);
		REQUIRE_EQUAL(Context->OutputData.TaggedData.Num(), 1);

		const UPCGMultiDomainData* OutData = Cast<const UPCGMultiDomainData>(Context->OutputData.TaggedData[0].Data);
		REQUIRE_NOT_EQUAL(OutData, nullptr);

		CHECK(OutData->GetAttributeValues<int32>(Elements2DomainID, PartitionIndexAttributeName) == TArray<int32>({0, 1, 0, 1, 0}));
		CHECK(OutData->GetAttributeValues<int32>(Elements2DomainID, AttrB) == TArray<int32>({7, 8, 7, 8, 7}));
		CHECK(OutData->GetAttributeValues<int32>(Elements1DomainID, AttrA) == TArray<int32>({1, 2, 1, 2}));
		CHECK_FALSE(HasAttribute(OutData, Elements1DomainID, PartitionIndexAttributeName));
		CHECK_FALSE(HasAttribute(OutData, PCGMetadataDomainID::Data, PartitionIndexAttributeName));
	}

	SECTION("No partition with index on the default domain")
	{
		TypedSettings->PartitionAttributeSelectors = {MakeSelector(AttrA)};
		TypedSettings->bAssignIndexPartition = true;
		TypedSettings->bDoNotPartition = true;
		TypedSettings->PartitionIndexAttributeName = PartitionIndexAttributeName;

		ExecuteElement();

		CHECK(NumErrors == 0);
		REQUIRE_EQUAL(Context->OutputData.TaggedData.Num(), 1);

		const UPCGMultiDomainData* OutData = Cast<const UPCGMultiDomainData>(Context->OutputData.TaggedData[0].Data);
		REQUIRE_NOT_EQUAL(OutData, nullptr);

		CHECK(OutData->GetAttributeValues<int32>(Elements1DomainID, PartitionIndexAttributeName) == TArray<int32>({0, 1, 0, 1}));
		CHECK_FALSE(HasAttribute(OutData, Elements2DomainID, PartitionIndexAttributeName));
		CHECK_FALSE(HasAttribute(OutData, PCGMetadataDomainID::Data, PartitionIndexAttributeName));
	}
}

/**
 * Element-level tests for selectors that don't resolve to a single domain the data can be partitioned on.
 * The input is dropped with an error, whether the element partitions or only assigns the index.
 */
TEST_CASE_METHOD(PCGMetadataPartitionElementTests::FMultiDomainTest, "PCG::AttributePartition::Element::InvalidDomains", "[PCG][AttributePartition]")
{
	using namespace PCGMetadataPartitionElementTests;
	using namespace PCGMultiDomainDataConstants;

	const bool bDoNotPartition = GENERATE(false, true);
	CAPTURE(bDoNotPartition);

	TypedSettings->bAssignIndexPartition = true;
	TypedSettings->bDoNotPartition = bDoNotPartition;
	TypedSettings->PartitionIndexAttributeName = PartitionIndexAttributeName;

	SECTION("Selectors on different domains")
	{
		AddInput(CreateMultiDomainData());
		TypedSettings->PartitionAttributeSelectors = {MakeSelector(AttrA), MakeSelector(AttrB, Elements2DomainName)};
	}

	SECTION("Elements domain mixed with the data domain")
	{
		AddInput(CreateMultiDomainData());
		TypedSettings->PartitionAttributeSelectors = {MakeSelector(AttrA), MakeSelector(AttrD, PCGDataConstants::DataDomainName)};
	}

	SECTION("Data domain of multi-domain data")
	{
		AddInput(CreateMultiDomainData());
		TypedSettings->PartitionAttributeSelectors = {MakeSelector(AttrD, PCGDataConstants::DataDomainName)};
	}

	SECTION("Data domain of point data")
	{
		UPCGPointArrayData* PointData = NewObject<UPCGPointArrayData>();
		PointData->SetNumPoints(4);
		SetupDataDomainIntAttribute(PointData, AttrD, 42);

		AddInput(PointData);
		TypedSettings->PartitionAttributeSelectors = {MakeSelector(AttrD, PCGDataConstants::DataDomainName)};
	}

	SECTION("Unknown domain")
	{
		AddInput(CreateMultiDomainData());
		TypedSettings->PartitionAttributeSelectors = {MakeSelector(AttrA, UnknownDomainName)};
	}

	SECTION("Data that doesn't support partitioning")
	{
		UPCGSplineData* SplineData = NewObject<UPCGSplineData>();
		SetupDataDomainIntAttribute(SplineData, AttrD, 42);

		AddInput(SplineData);
		TypedSettings->PartitionAttributeSelectors = {MakeSelector(AttrD)};
	}

	ExecuteElementExpectingErrors();

	CHECK(Context->OutputData.TaggedData.IsEmpty());
}

/** An input that can't be partitioned shouldn't prevent the other inputs from going through. */
TEST_CASE_METHOD(PCGMetadataPartitionElementTests::FMultiDomainTest, "PCG::AttributePartition::Element::InvalidInputAmongValidOnes", "[PCG][AttributePartition]")
{
	using namespace PCGMetadataPartitionElementTests;
	using namespace PCGMultiDomainDataConstants;

	// Same attribute name on both inputs, but it lives on the data domain of the spline.
	UPCGSplineData* SplineData = NewObject<UPCGSplineData>();
	SetupDataDomainIntAttribute(SplineData, AttrA, 42);

	AddInput(SplineData);
	AddInput(CreateMultiDomainData());
	TypedSettings->PartitionAttributeSelectors = {MakeSelector(AttrA)};

	ExecuteElementExpectingErrors();

	REQUIRE_EQUAL(Context->OutputData.TaggedData.Num(), 2);

	const TArray<TArray<int32>> ExpectedAttrA = {{1, 1}, {2, 2}};

	for (int32 i = 0; i < Context->OutputData.TaggedData.Num(); ++i)
	{
		const UPCGMultiDomainData* OutData = Cast<const UPCGMultiDomainData>(Context->OutputData.TaggedData[i].Data);
		REQUIRE_NOT_EQUAL(OutData, nullptr);

		CHECK(OutData->GetAttributeValues<int32>(Elements1DomainID, AttrA) == ExpectedAttrA[i]);
	}
}
