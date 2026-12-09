// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// =============================================================================
// PCG Mesh Selector Struct Tests
//
// Tests for the mesh selectors that only output the points they spawn
// (Source/PCG/Private/MeshSelectors/PCGMeshSelectorStruct.cpp and
// PCGMeshSelectorWeightedByCategoryStruct.cpp).
//
// The mesh spawner writes the bounds of each mesh at the point indices its
// selector recorded, in the output point data. A selector that skips points
// has to record where a point is in the output, which is no longer where it
// was in the input.
//
// Test summary:
//
// Output points recorded for the mesh bounds:
//  - Simple:               points skipped for their rotation
//  - Weighted:             points skipped for their rotation
//  - WeightedByCategory:   points skipped for their rotation or their category
// =============================================================================

#include "TestHarness.h"

#include "PCGTestsCommon.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGSpatialData.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "MeshSelectors/PCGMeshSelectorSimpleStruct.h"
#include "MeshSelectors/PCGMeshSelectorStruct.h"
#include "MeshSelectors/PCGMeshSelectorWeightedByCategoryStruct.h"
#include "MeshSelectors/PCGMeshSelectorWeightedStruct.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Logging/LogVerbosity.h"
#include "Math/Quat.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"

namespace PCGMeshSelectorStructTests
{
	constexpr int32 NumInputPoints = 8;

	/** Input points a selector does not spawn, one bit per point. */
	struct FSkippedPoints
	{
		const char* Description = "";
		uint32 Mask = 0;
	};

	constexpr FSkippedPoints SkippedPointsCases[] =
	{
		{ "none", 0b00000000 },
		{ "first", 0b00000001 },
		{ "middle", 0b00001000 },
		{ "last", 0b10000000 },
		{ "first two", 0b00000011 },
		{ "first and middle", 0b00010001 },
		{ "all but the last", 0b01111111 },
	};

	bool IsSkipped(uint32 Mask, int32 PointIndex)
	{
		return (Mask & (1u << PointIndex)) != 0;
	}

	int32 NumSpawned(uint32 Mask)
	{
		return NumInputPoints - static_cast<int32>(FMath::CountBits(Mask));
	}
}

class FPCGMeshSelectorStructTest : public PCGTests::FPCGBaseTest
{
protected:
	inline static const FName OutAttributeName = FName("MeshPath");
	inline static const FName CategoryAttributeName = FName("Category");
	inline static const FString KnownCategory = TEXT("Known");
	inline static const FString UnknownCategory = TEXT("Unknown");

	FPCGMeshSelectorStructTest()
	{
		Settings = NewObject<UPCGStaticMeshSpawnerSettings>();
		Settings->OutAttributeName = OutAttributeName;
	}

	// The selectors never load a mesh, so these only have to be two different paths.
	static TArray<FSoftObjectPath> MeshPaths()
	{
		return { FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube")), FSoftObjectPath(TEXT("/Engine/BasicShapes/Sphere.Sphere")) };
	}

	/** Points with their own seed, so that they do not all pick the same mesh. The masks have one bit per point. */
	UPCGBasePointData* MakeInput(uint32 InvalidRotationMask, uint32 UnknownCategoryMask = 0)
	{
		UPCGPointArrayData* Input = NewObject<UPCGPointArrayData>();
		Input->SetNumPoints(PCGMeshSelectorStructTests::NumInputPoints);

		FPCGMetadataAttribute<FString>* Category = Input->MutableMetadata()->CreateAttribute<FString>(CategoryAttributeName, FString(), /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false);
		check(Category);

		FPCGPointValueRanges Ranges(Input);
		for (int32 PointIndex = 0; PointIndex < PCGMeshSelectorStructTests::NumInputPoints; ++PointIndex)
		{
			// The selectors do not spawn a point whose rotation is not normalized.
			const FQuat Rotation = PCGMeshSelectorStructTests::IsSkipped(InvalidRotationMask, PointIndex) ? FQuat(0.0, 0.0, 0.0, 2.0) : FQuat::Identity;
			Ranges.TransformRange[PointIndex] = FTransform(Rotation, FVector(100.0 * PointIndex, 0.0, 0.0));
			Ranges.SeedRange[PointIndex] = 7919 * (PointIndex + 1);

			Input->MutableMetadata()->InitializeOnSet(Ranges.MetadataEntryRange[PointIndex]);
			Category->SetValue(Ranges.MetadataEntryRange[PointIndex], PCGMeshSelectorStructTests::IsSkipped(UnknownCategoryMask, PointIndex) ? UnknownCategory : KnownCategory);
		}

		return Input;
	}

	/** The output point data the mesh spawner element gives a selector: as many points as the input, and the mesh attribute. */
	UPCGBasePointData* MakeOutput(const UPCGBasePointData* Input)
	{
		UPCGPointArrayData* Output = NewObject<UPCGPointArrayData>();

		FPCGInitializeFromDataParams InitializeFromDataParams(Input);
		InitializeFromDataParams.bInheritSpatialData = false;
		Output->InitializeFromDataWithParams(InitializeFromDataParams);

		Output->SetNumPoints(Input->GetNumPoints());
		Output->AllocateProperties(Input->GetAllocatedProperties());
		Output->MutableMetadata()->CreateStringAttribute(OutAttributeName, FString(), /*bAllowsInterpolation=*/false);
		return Output;
	}

	static TArray<FPCGMeshSelectorWeightedStructEntry> MakeWeightedEntries()
	{
		TArray<FPCGMeshSelectorWeightedStructEntry> Entries;
		for (const FSoftObjectPath& MeshPath : MeshPaths())
		{
			FPCGMeshSelectorWeightedStructEntry& Entry = Entries.Emplace_GetRef();
			Entry.Descriptor.InitializeAs<FPCGStaticMeshDescriptorWrapper>();
			Entry.Descriptor.GetMutable<FPCGMeshDescriptorWrapperBase>().SetMeshPath(MeshPath);
		}
		return Entries;
	}

	/** Runs the selector until it is done. What it logs is kept out of the console, in LoggedErrors and LoggedWarnings. */
	void Select(const FPCGMeshSelectorStructBase& Selector, const UPCGBasePointData* Input, UPCGBasePointData* Output)
	{
		PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/true);
		TArray<FPCGMeshInstanceList> MeshInstances;

		// Selection is time sliced, and a selector asks to be called again until it is done.
		int32 NumCalls = 0;
		while (!Selector.SelectMeshInstances(Context, Settings, Input, MeshInstances, Output))
		{
			REQUIRE(++NumCalls < 100);
		}

		LoggedErrors = LogCapture.GetMessages(ELogVerbosity::Error);
		LoggedWarnings = LogCapture.GetMessages(ELogVerbosity::Warning);
	}

	/** Expects the selector to have reported the points it skipped for their rotation, when there are some, and nothing else. */
	void ExpectOnlyInvalidRotationsReported(bool bHasInvalidRotations)
	{
		CHECK(LoggedWarnings.IsEmpty());
		REQUIRE(LoggedErrors.Num() == (bHasInvalidRotations ? 1 : 0));
		if (bHasInvalidRotations)
		{
			CHECK(LoggedErrors[0].Contains(TEXT("invalid rotation")));
		}
	}

	/** Expects each output point to be recorded once, for the mesh its mesh attribute names. */
	void ExpectOutputPointsRecordedForTheirMesh(UPCGBasePointData* Output, int32 ExpectedNumPoints)
	{
		REQUIRE(Output->GetNumPoints() == ExpectedNumPoints);

		const FPCGMetadataAttribute<FString>* MeshAttribute = Output->ConstMetadata()->GetConstTypedAttribute<FString>(OutAttributeName);
		REQUIRE(MeshAttribute);

		const TConstPCGValueRange<PCGMetadataEntryKey> MetadataEntryRange = Output->GetConstMetadataEntryValueRange();

		TArray<int32> RecordedPoints;
		for (const TPair<TSoftObjectPtr<UObject>, TMap<UPCGBasePointData*, TArray<int32>>>& MeshAndPoints : Context.MeshToOutPoints)
		{
			const TArray<int32>* PointIndices = MeshAndPoints.Value.Find(Output);
			if (!PointIndices)
			{
				continue;
			}

			const FString MeshPath = MeshAndPoints.Key.ToSoftObjectPath().ToString();
			for (const int32 PointIndex : *PointIndices)
			{
				REQUIRE(PointIndex >= 0);
				REQUIRE(PointIndex < ExpectedNumPoints);
				CHECK(MeshAttribute->GetValueFromItemKey(MetadataEntryRange[PointIndex]) == MeshPath);
				RecordedPoints.Add(PointIndex);
			}
		}

		RecordedPoints.Sort();

		TArray<int32> AllOutputPoints;
		for (int32 PointIndex = 0; PointIndex < ExpectedNumPoints; ++PointIndex)
		{
			AllOutputPoints.Add(PointIndex);
		}

		CHECK(RecordedPoints == AllOutputPoints);
	}

	FPCGMeshSpawnerContextBase Context;
	UPCGStaticMeshSpawnerSettings* Settings = nullptr;
	TArray<FString> LoggedErrors;
	TArray<FString> LoggedWarnings;
};

TEST_CASE_METHOD(FPCGMeshSelectorStructTest, "PCG::MeshSelector::Simple::RecordsOutputPointsForMeshBounds", "[PCG][MeshSelector][Simple]")
{
	for (const PCGMeshSelectorStructTests::FSkippedPoints& SkippedPoints : PCGMeshSelectorStructTests::SkippedPointsCases)
	{
		DYNAMIC_SECTION("Rotation not normalized: " << SkippedPoints.Description)
		{
			FPCGMeshSelectorSimpleStruct Selector;
			Selector.TemplateDescriptor.InitializeAs<FPCGStaticMeshDescriptorWrapper>();
			Selector.Meshes = MeshPaths();

			UPCGBasePointData* Input = MakeInput(SkippedPoints.Mask);
			UPCGBasePointData* Output = MakeOutput(Input);
			Select(Selector, Input, Output);

			ExpectOnlyInvalidRotationsReported(SkippedPoints.Mask != 0);
			ExpectOutputPointsRecordedForTheirMesh(Output, PCGMeshSelectorStructTests::NumSpawned(SkippedPoints.Mask));
		}
	}
}

TEST_CASE_METHOD(FPCGMeshSelectorStructTest, "PCG::MeshSelector::Weighted::RecordsOutputPointsForMeshBounds", "[PCG][MeshSelector][Weighted]")
{
	for (const PCGMeshSelectorStructTests::FSkippedPoints& SkippedPoints : PCGMeshSelectorStructTests::SkippedPointsCases)
	{
		DYNAMIC_SECTION("Rotation not normalized: " << SkippedPoints.Description)
		{
			FPCGMeshSelectorWeightedStruct Selector;
			Selector.MeshEntries = MakeWeightedEntries();

			UPCGBasePointData* Input = MakeInput(SkippedPoints.Mask);
			UPCGBasePointData* Output = MakeOutput(Input);
			Select(Selector, Input, Output);

			ExpectOnlyInvalidRotationsReported(SkippedPoints.Mask != 0);
			ExpectOutputPointsRecordedForTheirMesh(Output, PCGMeshSelectorStructTests::NumSpawned(SkippedPoints.Mask));
		}
	}
}

TEST_CASE_METHOD(FPCGMeshSelectorStructTest, "PCG::MeshSelector::WeightedByCategory::RecordsOutputPointsForMeshBounds", "[PCG][MeshSelector][WeightedByCategory]")
{
	FPCGMeshSelectorWeightedByCategoryStruct Selector;
	Selector.CategoryAttribute = CategoryAttributeName;

	// No default list, so a point of another category is not spawned.
	FPCGWeightedByCategoryStructEntryList& EntryList = Selector.Entries.Emplace_GetRef();
	EntryList.CategoryEntry = KnownCategory;
	EntryList.WeightedMeshEntries = MakeWeightedEntries();

	for (const PCGMeshSelectorStructTests::FSkippedPoints& SkippedPoints : PCGMeshSelectorStructTests::SkippedPointsCases)
	{
		DYNAMIC_SECTION("Rotation not normalized: " << SkippedPoints.Description)
		{
			UPCGBasePointData* Input = MakeInput(SkippedPoints.Mask);
			UPCGBasePointData* Output = MakeOutput(Input);
			Select(Selector, Input, Output);

			ExpectOnlyInvalidRotationsReported(SkippedPoints.Mask != 0);
			ExpectOutputPointsRecordedForTheirMesh(Output, PCGMeshSelectorStructTests::NumSpawned(SkippedPoints.Mask));
		}

		DYNAMIC_SECTION("Category without an entry: " << SkippedPoints.Description)
		{
			UPCGBasePointData* Input = MakeInput(/*InvalidRotationMask=*/0, SkippedPoints.Mask);
			UPCGBasePointData* Output = MakeOutput(Input);
			Select(Selector, Input, Output);

			ExpectOnlyInvalidRotationsReported(false);
			ExpectOutputPointsRecordedForTheirMesh(Output, PCGMeshSelectorStructTests::NumSpawned(SkippedPoints.Mask));
		}
	}
}
