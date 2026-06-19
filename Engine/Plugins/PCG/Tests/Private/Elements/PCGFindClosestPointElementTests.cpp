// Copyright Epic Games, Inc. All Rights Reserved.

// =============================================================================
// PCG Find Closest Point Element Tests
//
// Tests for UPCGFindClosestPointSettings
// (Engine/Plugins/PCG/Source/PCG/Private/Elements/PCGFindClosestPoint.cpp).
//
// The element takes two Point pins (Source + Target). For each Source point it finds the closest
// Target point, duplicates the Source points to the output, and writes that target's index into a
// "TargetPointIndex" int32 attribute (-1 when no target is within SearchDistance). Optionally it
// copies the closest target's attributes onto each source point. EachSourceToEachTarget pairs
// inputs (1:1 / N:1 / 1:N); EachSourceToEveryTarget is an N*M cartesian product.
//
// Tests use points along +X so the closest-point geometry is hand-computable. The test harness runs
// single-threaded (NumAvailableTasks == 1), so results are deterministic.
//
// Test summary:
//
// Geometry / outputs:
//  - ClosestIndexAndPreservesPoints: each source point gets the nearest target index; output mirrors source.
//  - OutOfRange_IndexNone:           a source with no target within SearchDistance gets index -1.
//  - SelfExclusion:                  same data on both pins -> a point matches the closest *other* point.
//
// Copy attributes:
//  - CopyAttributesFromTarget:       the closest target's attribute value is copied onto the source point.
//
// Pairing / cardinality:
//  - NToOneBroadcast:                EachSourceToEachTarget broadcasts a single target across N source data.
//  - EachSourceToEveryTarget_NxM:    one source vs M target data produces M outputs (cartesian product).
//  - MismatchedCardinality_Errors:   N source vs M(!=1,!=N) target logs an error and aborts.
//
// Regression:
//  - ConflictingAttributeType_NoCrash: a pre-existing "TargetPointIndex" of a different type used to
//                                      null-deref; the element must now bail with an error, not crash.
// =============================================================================

#include "PCGTestsCommon.h"

#include "PCGCommon.h"
#include "PCGContext.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGCopyPoints.h"
#include "Elements/PCGFindClosestPoint.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttribute.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"

#include <catch2/catch_test_macros.hpp>

#include "TestHarness.h"

class FPCGFindClosestPointTest : public PCGTests::FPCGSingleElementBaseTest<UPCGFindClosestPointSettings>
{
public:
	// The node reuses the CopyPoints Source/Target pin labels.
	static const FName& SourceLabel() { return PCGCopyPointsConstants::SourcePointsLabel; }
	static const FName& TargetLabel() { return PCGCopyPointsConstants::TargetPointsLabel; }

	// The attribute the node always writes (private to the .cpp, asserted here as part of the contract).
	inline static const FName TargetPointIndexName = TEXT("TargetPointIndex");

	/** Point data with one point per location. Small uniform bounds keep the octree matching on proximity. */
	UPCGBasePointData* MakePointData(const TArray<FVector>& Locations)
	{
		UPCGBasePointData* PointData = CreatePointData();
		PointData->SetNumPoints(Locations.Num());
		PointData->AllocateProperties(EPCGPointNativeProperties::Transform);
		PointData->SetBoundsMin(FVector(-1.0));
		PointData->SetBoundsMax(FVector(1.0));

		TPCGValueRange<FTransform> Transforms = PointData->GetTransformValueRange();
		for (int32 i = 0; i < Locations.Num(); ++i)
		{
			Transforms[i] = FTransform(Locations[i]);
		}
		return PointData;
	}

	/** Add a deterministic per-point double attribute. */
	void AddPointDoubleAttribute(UPCGBasePointData* PointData, FName AttributeName, const TArray<double>& Values)
	{
		PointData->AllocateProperties(EPCGPointNativeProperties::MetadataEntry);
		UPCGMetadata* Metadata = PointData->MutableMetadata();
		FPCGMetadataAttribute<double>* Attribute = Metadata->CreateAttribute<double>(AttributeName, /*DefaultValue=*/0.0, /*bAllowsInterpolation=*/true, /*bOverrideParent=*/false);
		REQUIRE(Attribute);

		TPCGValueRange<PCGMetadataEntryKey> Entries = PointData->GetMetadataEntryValueRange();
		for (int32 i = 0; i < Values.Num(); ++i)
		{
			Metadata->InitializeOnSet(Entries[i]);
			Attribute->SetValue(Entries[i], Values[i]);
		}
	}

	void AddSourceInput(UPCGBasePointData* PointData)
	{
		FPCGTaggedData& Tagged = InputData.TaggedData.Emplace_GetRef();
		Tagged.Data = PointData;
		Tagged.Pin = SourceLabel();
	}

	void AddTargetInput(UPCGBasePointData* PointData)
	{
		FPCGTaggedData& Tagged = InputData.TaggedData.Emplace_GetRef();
		Tagged.Data = PointData;
		Tagged.Pin = TargetLabel();
	}

	TArray<FPCGTaggedData> GetOutputs() const
	{
		return Context->OutputData.GetInputsByPin(PCGPinConstants::DefaultOutputLabel);
	}

	const UPCGBasePointData* GetSingleOutput() const
	{
		const TArray<FPCGTaggedData> Outputs = GetOutputs();
		if (Outputs.Num() != 1)
		{
			return nullptr;
		}
		return Cast<UPCGBasePointData>(Outputs[0].Data);
	}

	template <typename T>
	TArray<T> ReadAttribute(const UPCGData* Data, FName AttributeName) const
	{
		TArray<T> Result;
		const FPCGAttributePropertySelector Selector = FPCGAttributePropertySelector::CreateAttributeSelector(AttributeName);
		const TUniquePtr<const IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(Data, Selector);
		const TUniquePtr<const IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateConstKeys(Data, Selector);
		if (!Accessor.IsValid() || !Keys.IsValid())
		{
			return Result;
		}
		Result.SetNumUninitialized(Keys->GetNum());
		Accessor->GetRange<T>(Result, 0, *Keys);
		return Result;
	}

	bool HasAttribute(const UPCGData* Data, FName AttributeName) const
	{
		const FPCGAttributePropertySelector Selector = FPCGAttributePropertySelector::CreateAttributeSelector(AttributeName);
		return PCGAttributeAccessorHelpers::CreateConstAccessor(Data, Selector).IsValid();
	}
};

/**
 * Targets at x = 0 / 100 / 1000; sources at x = 10 / 60 / 5000 are closest to targets 0 / 1 / 2.
 * The output mirrors the source points (count and locations preserved).
 */
TEST_CASE_METHOD(FPCGFindClosestPointTest, "PCG::FindClosestPoint::ClosestIndexAndPreservesPoints", "[PCG][FindClosestPoint]")
{
	AddSourceInput(MakePointData({ FVector(10.0, 0.0, 0.0), FVector(60.0, 0.0, 0.0), FVector(5000.0, 0.0, 0.0) }));
	AddTargetInput(MakePointData({ FVector(0.0, 0.0, 0.0), FVector(100.0, 0.0, 0.0), FVector(1000.0, 0.0, 0.0) }));

	ExecuteElement();

	CHECK(NumErrors == 0);

	const UPCGBasePointData* OutData = GetSingleOutput();
	REQUIRE(OutData != nullptr);
	REQUIRE(OutData->GetNumPoints() == 3);

	// Output duplicates the source, so locations are preserved.
	const TConstPCGValueRange<FTransform> OutTransforms = OutData->GetConstTransformValueRange();
	CHECK(OutTransforms[0].GetLocation().Equals(FVector(10.0, 0.0, 0.0)));
	CHECK(OutTransforms[1].GetLocation().Equals(FVector(60.0, 0.0, 0.0)));
	CHECK(OutTransforms[2].GetLocation().Equals(FVector(5000.0, 0.0, 0.0)));

	const TArray<int32> Indices = ReadAttribute<int32>(OutData, TargetPointIndexName);
	REQUIRE(Indices.Num() == 3);
	CHECK(Indices[0] == 0);
	CHECK(Indices[1] == 1);
	CHECK(Indices[2] == 2);
}

/**
 * With a 50cm search radius, source 0 (10cm to target 0) and source 1 (40cm to target 1) still match,
 * but source 2 has no target within range and must get INDEX_NONE.
 */
TEST_CASE_METHOD(FPCGFindClosestPointTest, "PCG::FindClosestPoint::OutOfRange_IndexNone", "[PCG][FindClosestPoint]")
{
	TypedSettings->SearchDistance = 50.0;

	AddSourceInput(MakePointData({ FVector(10.0, 0.0, 0.0), FVector(60.0, 0.0, 0.0), FVector(5000.0, 0.0, 0.0) }));
	AddTargetInput(MakePointData({ FVector(0.0, 0.0, 0.0), FVector(100.0, 0.0, 0.0), FVector(1000.0, 0.0, 0.0) }));

	ExecuteElement();

	CHECK(NumErrors == 0);

	const UPCGBasePointData* OutData = GetSingleOutput();
	REQUIRE(OutData != nullptr);

	const TArray<int32> Indices = ReadAttribute<int32>(OutData, TargetPointIndexName);
	REQUIRE(Indices.Num() == 3);
	CHECK(Indices[0] == 0);
	CHECK(Indices[1] == 1);
	CHECK(Indices[2] == INDEX_NONE);
}

/**
 * When the same data is wired to both pins, a point must not match itself - it gets the closest *other*
 * point. Points at x = 0 / 100 / 250: closest other is 1 / 0 / 1 respectively.
 */
TEST_CASE_METHOD(FPCGFindClosestPointTest, "PCG::FindClosestPoint::SelfExclusion", "[PCG][FindClosestPoint]")
{
	UPCGBasePointData* PointData = MakePointData({ FVector(0.0, 0.0, 0.0), FVector(100.0, 0.0, 0.0), FVector(250.0, 0.0, 0.0) });
	AddSourceInput(PointData);
	AddTargetInput(PointData); // Same object on both pins.

	ExecuteElement();

	CHECK(NumErrors == 0);

	const UPCGBasePointData* OutData = GetSingleOutput();
	REQUIRE(OutData != nullptr);

	const TArray<int32> Indices = ReadAttribute<int32>(OutData, TargetPointIndexName);
	REQUIRE(Indices.Num() == 3);
	CHECK(Indices[0] == 1);
	CHECK(Indices[1] == 0);
	CHECK(Indices[2] == 1);
}

/**
 * With bCopyAttributesFromTarget, the closest target's attribute is copied onto each source point.
 * Targets at x = 0 / 100 / 1000 carry Value = 111 / 222 / 333; sources at 10 / 60 / 1100 match
 * targets 0 / 1 / 2 and therefore receive 111 / 222 / 333.
 */
TEST_CASE_METHOD(FPCGFindClosestPointTest, "PCG::FindClosestPoint::CopyAttributesFromTarget", "[PCG][FindClosestPoint]")
{
	TypedSettings->bCopyAttributesFromTarget = true;

	UPCGBasePointData* TargetData = MakePointData({ FVector(0.0, 0.0, 0.0), FVector(100.0, 0.0, 0.0), FVector(1000.0, 0.0, 0.0) });
	AddPointDoubleAttribute(TargetData, TEXT("Value"), { 111.0, 222.0, 333.0 });

	AddSourceInput(MakePointData({ FVector(10.0, 0.0, 0.0), FVector(60.0, 0.0, 0.0), FVector(1100.0, 0.0, 0.0) }));
	AddTargetInput(TargetData);

	ExecuteElement();

	CHECK(NumErrors == 0);

	const UPCGBasePointData* OutData = GetSingleOutput();
	REQUIRE(OutData != nullptr);
	REQUIRE(OutData->GetNumPoints() == 3);

	const TArray<int32> Indices = ReadAttribute<int32>(OutData, TargetPointIndexName);
	REQUIRE(Indices.Num() == 3);
	CHECK(Indices[0] == 0);
	CHECK(Indices[1] == 1);
	CHECK(Indices[2] == 2);

	// The copied value comes from the closest target point.
	const TArray<double> Values = ReadAttribute<double>(OutData, TEXT("Value"));
	REQUIRE(Values.Num() == 3);
	CHECK(FMath::IsNearlyEqual(Values[0], 111.0));
	CHECK(FMath::IsNearlyEqual(Values[1], 222.0));
	CHECK(FMath::IsNearlyEqual(Values[2], 333.0));
}

/**
 * EachSourceToEachTarget with N source data and a single target data broadcasts that target across each
 * source: 2 source data + 1 target -> 2 outputs. Source 0 (x=100) -> target index 0; source 1 (x=900)
 * -> target index 1 (targets at x = 0 / 1000).
 */
TEST_CASE_METHOD(FPCGFindClosestPointTest, "PCG::FindClosestPoint::NToOneBroadcast", "[PCG][FindClosestPoint]")
{
	TypedSettings->Operation = EPCGFindClosestPointOperation::EachSourceToEachTarget;

	AddSourceInput(MakePointData({ FVector(100.0, 0.0, 0.0) }));
	AddSourceInput(MakePointData({ FVector(900.0, 0.0, 0.0) }));
	AddTargetInput(MakePointData({ FVector(0.0, 0.0, 0.0), FVector(1000.0, 0.0, 0.0) }));

	ExecuteElement();

	CHECK(NumErrors == 0);

	const TArray<FPCGTaggedData> Outputs = GetOutputs();
	REQUIRE(Outputs.Num() == 2);

	const UPCGBasePointData* Out0 = Cast<UPCGBasePointData>(Outputs[0].Data);
	const UPCGBasePointData* Out1 = Cast<UPCGBasePointData>(Outputs[1].Data);
	REQUIRE(Out0 != nullptr);
	REQUIRE(Out1 != nullptr);

	const TArray<int32> Indices0 = ReadAttribute<int32>(Out0, TargetPointIndexName);
	const TArray<int32> Indices1 = ReadAttribute<int32>(Out1, TargetPointIndexName);
	REQUIRE(Indices0.Num() == 1);
	REQUIRE(Indices1.Num() == 1);
	CHECK(Indices0[0] == 0);
	CHECK(Indices1[0] == 1);
}

/**
 * EachSourceToEveryTarget is a cartesian product: 1 source data vs 2 target data -> 2 outputs, the source
 * matched independently against each target. Source x=40: closest in target 0 (x=0/100) is index 0;
 * closest in target 1 (x=1000/45) is index 1.
 */
TEST_CASE_METHOD(FPCGFindClosestPointTest, "PCG::FindClosestPoint::EachSourceToEveryTarget_NxM", "[PCG][FindClosestPoint]")
{
	TypedSettings->Operation = EPCGFindClosestPointOperation::EachSourceToEveryTarget;

	AddSourceInput(MakePointData({ FVector(40.0, 0.0, 0.0) }));
	AddTargetInput(MakePointData({ FVector(0.0, 0.0, 0.0), FVector(100.0, 0.0, 0.0) }));
	AddTargetInput(MakePointData({ FVector(1000.0, 0.0, 0.0), FVector(45.0, 0.0, 0.0) }));

	ExecuteElement();

	CHECK(NumErrors == 0);

	const TArray<FPCGTaggedData> Outputs = GetOutputs();
	REQUIRE(Outputs.Num() == 2);

	const UPCGBasePointData* OutVsTarget0 = Cast<UPCGBasePointData>(Outputs[0].Data);
	const UPCGBasePointData* OutVsTarget1 = Cast<UPCGBasePointData>(Outputs[1].Data);
	REQUIRE(OutVsTarget0 != nullptr);
	REQUIRE(OutVsTarget1 != nullptr);

	const TArray<int32> Indices0 = ReadAttribute<int32>(OutVsTarget0, TargetPointIndexName);
	const TArray<int32> Indices1 = ReadAttribute<int32>(OutVsTarget1, TargetPointIndexName);
	REQUIRE(Indices0.Num() == 1);
	REQUIRE(Indices1.Num() == 1);
	CHECK(Indices0[0] == 0);
	CHECK(Indices1[0] == 1);
}

/** N source data vs M target data with M != 1 and M != N is an invalid cardinality and logs an error. */
TEST_CASE_METHOD(FPCGFindClosestPointTest, "PCG::FindClosestPoint::MismatchedCardinality_Errors", "[PCG][FindClosestPoint]")
{
	// 2 source data...
	AddSourceInput(MakePointData({ FVector(100.0, 0.0, 0.0) }));
	AddSourceInput(MakePointData({ FVector(200.0, 0.0, 0.0) }));
	// ...vs 3 target data.
	AddTargetInput(MakePointData({ FVector(0.0, 0.0, 0.0) }));
	AddTargetInput(MakePointData({ FVector(0.0, 0.0, 0.0) }));
	AddTargetInput(MakePointData({ FVector(0.0, 0.0, 0.0) }));

	FSuppressErrorsScope SuppressErrors(*this);
	ExecuteElement();

	CHECK(NumErrors >= 1);
}

/**
 * REGRESSION: when the source already carries a "TargetPointIndex" attribute of a different type, the
 * output duplicate inherits it and CreateAttribute<int32> returns null. The element used to dereference
 * that null pointer and crash; it must now bail with an error instead. Reaching the asserts proves no crash.
 */
TEST_CASE_METHOD(FPCGFindClosestPointTest, "PCG::FindClosestPoint::ConflictingAttributeType_NoCrash", "[PCG][FindClosestPoint]")
{
	UPCGBasePointData* SourceData = MakePointData({ FVector(10.0, 0.0, 0.0) });
	AddPointDoubleAttribute(SourceData, TargetPointIndexName, { 7.0 }); // double, not int32

	AddSourceInput(SourceData);
	AddTargetInput(MakePointData({ FVector(0.0, 0.0, 0.0) }));

	FSuppressErrorsScope SuppressErrors(*this);
	ExecuteElement();

	// The type conflict is reported and the element does not crash.
	CHECK(NumErrors >= 1);
}
