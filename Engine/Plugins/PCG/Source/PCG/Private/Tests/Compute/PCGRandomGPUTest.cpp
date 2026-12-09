// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGComponent.h"
#include "PCGGraph.h"
#include "Compute/Elements/PCGCustomHLSL.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGGather.h"
#include "Helpers/PCGHelpers.h"

#include "Math/RandomStream.h"

namespace PCGRandomGPUTestHelpers
{
	static const TArray<FVector> InputPositions = {
		FVector(   0.0,    0.0,   0.0),
		FVector( 500.0,  100.0, 200.0),
		FVector(-300.0,  400.0, -50.0),
		FVector( 250.0, -250.0, 600.0),
	};

	struct FBuiltGraph
	{
		UPCGNode* GatherNode = nullptr;
		UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	};

	// CreatePoints(InputPositions) -> CustomHLSL PointProcessor(Source) -> Gather.
	FBuiltGraph BuildGraph(FPCGGPUGraphTestRunner& Runner, const TCHAR* Source)
	{
		TArray<FTransform> Transforms;
		Transforms.Reserve(InputPositions.Num());
		for (const FVector& Position : InputPositions)
		{
			Transforms.Emplace(Position);
		}
		UPCGNode* CreateNode = PCGTestsCommon::AddCreatePointsNode(Runner.Graph, Transforms);

		UPCGCustomHLSLSettings* HLSLSettings = nullptr;
		UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
		HLSLSettings->SetKernelType(EPCGKernelType::PointProcessor);
		HLSLSettings->SetSourceText(Source);

		UPCGGatherSettings* GatherSettings = nullptr;
		UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

		Runner.Graph->AddEdge(CreateNode, PCGPinConstants::DefaultOutputLabel, HLSLNode, PCGPinConstants::DefaultInputLabel);
		Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

		return FBuiltGraph{ GatherNode, HLSLSettings };
	}
}

/**
 * GPU test: the seed-from-position intrinsic writes each point's seed from its location.
 *
 *   CreatePoints -> CustomHLSL (Out_SetSeed = ComputeSeedFromPosition(pos)) -> Gather
 *
 * Asserts each readback seed equals the CPU PCGHelpers::ComputeSeedFromPosition.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGRandomGPU_SetSeedFromPositionTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.Random.SetSeedFromPosition",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGRandomGPU_SetSeedFromPositionTest::RunTest(const FString& Parameters)
{
	using namespace PCGRandomGPUTestHelpers;
	FPCGGPUGraphTestRunner Runner;

	const FBuiltGraph Built = BuildGraph(Runner, TEXT(
		"const float3 Position = In_GetPosition(In_DataIndex, ElementIndex);\n"
		"uint NewSeed = ComputeSeedFromPosition(Position);\n"
		"Out_SetSeed(Out_DataIndex, ElementIndex, NewSeed);\n"));

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { Built.GatherNode } }, OutNodeData))
	{
		return false;
	}

	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is point data"), OutPoints) || OutPoints->GetNumPoints() != InputPositions.Num())
		{
			return false;
		}

		const FConstPCGPointValueRanges Ranges(OutPoints);
		bool bPassed = true;
		for (int32 i = 0; i < InputPositions.Num(); ++i)
		{
			const int32 Expected = PCGHelpers::ComputeSeedFromPosition(InputPositions[i]);
			bPassed &= TestEqual(*FString::Printf(TEXT("Point[%d] seed"), i), Ranges.SeedRange[i], Expected);
		}
		return bPassed;
	});
}

/**
 * GPU test: ComputeSeed mixes the position seed, kernel seed, and incoming point seed into a new point seed.
 *
 *   CreatePoints -> CustomHLSL (Out_SetSeed = ComputeSeed(SeedPos, GetSeed(), In seed)) -> Gather
 *
 * Asserts readback seeds match CPU PCGHelpers::ComputeSeed, with GetSeed() queried from the settings.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGRandomGPU_MutateSeedTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.Random.MutateSeed",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGRandomGPU_MutateSeedTest::RunTest(const FString& Parameters)
{
	using namespace PCGRandomGPUTestHelpers;
	FPCGGPUGraphTestRunner Runner;

	const FBuiltGraph Built = BuildGraph(Runner, TEXT(
		"const float3 Position = In_GetPosition(In_DataIndex, ElementIndex);\n"
		"uint SeedPoint = In_GetSeed(In_DataIndex, ElementIndex);\n"
		"uint SeedPos = ComputeSeedFromPosition(Position);\n"
		"uint NewSeed = ComputeSeed(SeedPos, GetSeed(), SeedPoint);\n"
		"Out_SetSeed(Out_DataIndex, ElementIndex, NewSeed);\n"));
	Built.HLSLSettings->Seed = 987654321;

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { Built.GatherNode } }, OutNodeData))
	{
		return false;
	}

	// GetSeed() == Settings->GetSeed(ExecutionSource).
	const int32 KernelSeed = Built.HLSLSettings->GetSeed(Runner.TestPCGComponent);

	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is point data"), OutPoints) || OutPoints->GetNumPoints() != InputPositions.Num())
		{
			return false;
		}

		const FConstPCGPointValueRanges Ranges(OutPoints);
		bool bPassed = true;
		for (int32 i = 0; i < InputPositions.Num(); ++i)
		{
			const int32 SeedPos = PCGHelpers::ComputeSeedFromPosition(InputPositions[i]);
			const int32 SeedPoint = SeedPos; // input seed
			const int32 Expected = PCGHelpers::ComputeSeed(SeedPos, KernelSeed, SeedPoint);
			bPassed &= TestEqual(*FString::Printf(TEXT("Point[%d] seed"), i), Ranges.SeedRange[i], Expected);
		}
		return bPassed;
	});
}

/**
 * GPU test: a per-point random stream (FRand) offsets each point by up to 100 units per axis.
 *
 *   CreatePoints -> CustomHLSL (pos += 100 * float3(FRand x3), stream seeded by ComputeSeed) -> Gather
 *
 * Asserts positions match an FRandomStream replay of the same seed sequence.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGRandomGPU_RandomStreamTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.Random.RandomStream",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGRandomGPU_RandomStreamTest::RunTest(const FString& Parameters)
{
	using namespace PCGRandomGPUTestHelpers;
	FPCGGPUGraphTestRunner Runner;

	const FBuiltGraph Built = BuildGraph(Runner, TEXT(
		"uint Seed = ComputeSeed(GetSeed(), In_GetSeed(In_DataIndex, ElementIndex));\n"
		"float3 Position = In_GetPosition(In_DataIndex, ElementIndex);\n"
		"float3 Offset;\n"
		"Offset.x = FRand(Seed);\n"
		"Offset.y = FRand(Seed);\n"
		"Offset.z = FRand(Seed);\n"
		"Position += 100.0f * Offset;\n"
		"Out_SetPosition(Out_DataIndex, ElementIndex, Position);\n"));
	Built.HLSLSettings->Seed = 987654321;

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { Built.GatherNode } }, OutNodeData))
	{
		return false;
	}

	const int32 KernelSeed = Built.HLSLSettings->GetSeed(Runner.TestPCGComponent);

	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is point data"), OutPoints) || OutPoints->GetNumPoints() != InputPositions.Num())
		{
			return false;
		}

		const FConstPCGPointValueRanges Ranges(OutPoints);
		bool bPassed = true;
		for (int32 i = 0; i < InputPositions.Num(); ++i)
		{
			const int32 StreamSeed = PCGHelpers::ComputeSeed(KernelSeed, PCGHelpers::ComputeSeedFromPosition(InputPositions[i]));

			FRandomStream Stream(StreamSeed);
			const double OffsetX = Stream.FRand();
			const double OffsetY = Stream.FRand();
			const double OffsetZ = Stream.FRand();
			const FVector Expected = InputPositions[i] + FVector(OffsetX, OffsetY, OffsetZ) * 100.0;

			const FVector Actual = Ranges.TransformRange[i].GetLocation();
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] X"), i), Actual.X, Expected.X, 0.1);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Y"), i), Actual.Y, Expected.Y, 0.1);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Z"), i), Actual.Z, Expected.Z, 0.1);
		}
		return bPassed;
	});
}

#endif // WITH_EDITOR
