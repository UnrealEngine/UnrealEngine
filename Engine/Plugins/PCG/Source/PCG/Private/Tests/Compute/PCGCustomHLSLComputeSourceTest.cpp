// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGComputeSource.h"
#include "Compute/Elements/PCGCustomHLSL.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGCreatePoints.h"
#include "Elements/PCGGather.h"

namespace PCGComputeSourceTestHelpers
{
	static const TArray<FVector> InputPositions = {
		FVector(  0.f,   0.f,   0.f),
		FVector(100.f, 200.f, 300.f),
		FVector(-50.f,  75.f, 250.f),
		FVector( 10.f, -30.f, -80.f),
	};

	/** Construct UPCGComputeSource with the given HLSL body and optional source dependencies. */
	UPCGComputeSource* MakeComputeSource(UObject* Outer, const FString& InSource, TArrayView<UComputeSource* const> Dependencies = {})
	{
		UPCGComputeSource* Source = NewObject<UPCGComputeSource>(Outer);
		Source->SetSourceText(InSource);
		for (UComputeSource* Dependency : Dependencies)
		{
			Source->AdditionalSources.Add(Dependency);
		}
		return Source;
	}

	/** Add a CreatePoints node seeded with InputPositions. */
	UPCGNode* AddInputPointsNode(UPCGGraph* Graph)
	{
		UPCGCreatePointsSettings* CreatePointsSettings = nullptr;
		UPCGNode* CreatePointsNode = Graph->AddNodeOfType<UPCGCreatePointsSettings>(CreatePointsSettings);
		CreatePointsSettings->PointsToCreate.Empty();
		for (const FVector& Position : InputPositions)
		{
			FPCGPoint& Point = CreatePointsSettings->PointsToCreate.AddDefaulted_GetRef();
			Point.Transform.SetLocation(Position);
		}
		CreatePointsSettings->CoordinateSpace = EPCGCoordinateSpace::World;
		return CreatePointsNode;
	}

	/** Validate the gathered output is point data with one point per input position, then run a per-point check. */
	bool ValidatePoints(FAutomationTestBase* Test, const FPCGDataCollection& Output, TFunctionRef<bool(const FConstPCGPointValueRanges&, int32)> CheckPoint)
	{
		return PCGTestsCommon::ValidateSingleTaggedData(Test, Output, [&](const FPCGTaggedData& TaggedData)
		{
			const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
			if (!Test->TestNotNull(TEXT("Readback data is point data"), OutPoints))
			{
				return false;
			}

			bool bPassed = Test->TestEqual(TEXT("Output point count matches input"), OutPoints->GetNumPoints(), InputPositions.Num());
			if (OutPoints->GetNumPoints() == InputPositions.Num())
			{
				const FConstPCGPointValueRanges Ranges(OutPoints);
				for (int32 i = 0; i < InputPositions.Num(); ++i)
				{
					bPassed &= CheckPoint(Ranges, i);
				}
			}
			return bPassed;
		});
	}

	/** Compare a point's location against the input position plus an expected offset. */
	bool CheckPositionOffset(FAutomationTestBase* Test, const FConstPCGPointValueRanges& Ranges, int32 Index, const FVector& ExpectedOffset)
	{
		const FVector ExpectedPos = InputPositions[Index] + ExpectedOffset;
		const FVector ActualPos = Ranges.TransformRange[Index].GetLocation();
		bool bPassed = true;
		bPassed &= Test->TestNearlyEqual(*FString::Printf(TEXT("Point[%d] X (expected %.1f, got %.1f)"), Index, ExpectedPos.X, ActualPos.X), ActualPos.X, ExpectedPos.X, 0.1);
		bPassed &= Test->TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Y (expected %.1f, got %.1f)"), Index, ExpectedPos.Y, ActualPos.Y), ActualPos.Y, ExpectedPos.Y, 0.1);
		bPassed &= Test->TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Z (expected %.1f, got %.1f)"), Index, ExpectedPos.Z, ActualPos.Z), ActualPos.Z, ExpectedPos.Z, 0.1);
		return bPassed;
	}
}

/**
 * GPU test: a CustomHLSL kernel whose body comes entirely from a UPCGComputeSource asset via KernelSourceOverride.
 *
 *   CreatePoints (4 known positions) -> CustomHLSL (KernelSourceOverride: X += 10, Y += 25, Z += 50) -> Gather
 *
 * Verifies the override path (CreateParsedSources uses KernelSourceOverride->GetSource() instead of the inline
 * ShaderSource) compiles and runs, producing the offset encoded in the asset source.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGComputeSourceKernelSourceOverrideTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.ComputeSource.KernelSourceOverride",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGComputeSourceKernelSourceOverrideTest::RunTest(const FString& Parameters)
{
	using namespace PCGComputeSourceTestHelpers;

	FPCGGPUGraphTestRunner Runner;

	UPCGNode* CreatePointsNode = AddInputPointsNode(Runner.Graph);

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	HLSLSettings->SetKernelType(EPCGKernelType::PointProcessor);

	// The override asset supplies the kernel body; the inline ShaderSource is ignored when an override is set.
	UPCGComputeSource* OverrideSource = MakeComputeSource(HLSLSettings, TEXT(
		"float3 Pos = In_GetPosition(In_DataIndex, ElementIndex);\n"
		"Pos.x += 10.0f;\n"
		"Pos.y += 25.0f;\n"
		"Pos.z += 50.0f;\n"
		"Out_SetPosition(Out_DataIndex, ElementIndex, Pos);\n"));
	HLSLSettings->SetKernelSourceOverride(OverrideSource);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(CreatePointsNode, PCGPinConstants::DefaultOutputLabel, HLSLNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return ValidatePoints(this, OutNodeData[0], [&](const FConstPCGPointValueRanges& Ranges, int32 Index)
	{
		return CheckPositionOffset(this, Ranges, Index, FVector(10.0, 25.0, 50.0));
	});
}

/**
 * GPU test: an inline CustomHLSL kernel calls a helper function defined in a single AdditionalSource.
 *
 *   CreatePoints (4 known positions) -> CustomHLSL (body calls GetOffset(); AdditionalSources=[Simple]) -> Gather
 *
 * Simple defines GetOffset() returning (0, 0, 1500). Verifies AdditionalSources functions are included and
 * callable from the kernel body.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGComputeSourceSingleAdditionalSourceTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.ComputeSource.SingleAdditionalSource",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGComputeSourceSingleAdditionalSourceTest::RunTest(const FString& Parameters)
{
	using namespace PCGComputeSourceTestHelpers;

	FPCGGPUGraphTestRunner Runner;

	UPCGNode* CreatePointsNode = AddInputPointsNode(Runner.Graph);

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	HLSLSettings->SetKernelType(EPCGKernelType::PointProcessor);
	HLSLSettings->SetSourceText(TEXT(
		"Out_SetPosition(Out_DataIndex, ElementIndex, In_GetPosition(In_DataIndex, ElementIndex) + GetOffset());\n"));

	UPCGComputeSource* SimpleSource = MakeComputeSource(HLSLSettings, TEXT(
		"float3 GetOffset()\n"
		"{\n"
		"	return float3(0.0f, 0.0f, 1500.0f);\n"
		"}\n"));
	HLSLSettings->SetAdditionalSources({ SimpleSource });

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(CreatePointsNode, PCGPinConstants::DefaultOutputLabel, HLSLNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return ValidatePoints(this, OutNodeData[0], [&](const FConstPCGPointValueRanges& Ranges, int32 Index)
	{
		return CheckPositionOffset(this, Ranges, Index, FVector(0.0, 0.0, 1500.0));
	});
}

/**
 * GPU test: transitive AdditionalSources resolve in dependency order and data accessors inside an included
 * source bind correctly.
 *
 *   CreatePoints -> CustomHLSL (writes 'MyFloat' = ElementIndex + 0.5) -> CustomHLSL (under test) -> Gather
 *
 * The kernel under test calls GetOffset() (from Simple) and GetMyFloatNested() (from ParsingNested, which
 * calls GetMyFloat() in Parsing). AdditionalSources=[ParsingNested, Simple] and ParsingNested pulls Parsing
 * transitively. GetMyFloat reads the per-point 'MyFloat' attribute via In_GetFloat from inside the included
 * source. Verifies post-order include ordering (a dependency is emitted before its caller) and that the
 * data-accessor call inside an included source parses and binds.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGComputeSourceTransitiveAdditionalSourcesTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.ComputeSource.TransitiveAdditionalSources",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGComputeSourceTransitiveAdditionalSourcesTest::RunTest(const FString& Parameters)
{
	using namespace PCGComputeSourceTestHelpers;

	FPCGGPUGraphTestRunner Runner;

	UPCGNode* CreatePointsNode = AddInputPointsNode(Runner.Graph);

	// Upstream kernel writes a per-point 'MyFloat' attribute that the kernel under test reads back.
	UPCGCustomHLSLSettings* WriterSettings = nullptr;
	UPCGNode* WriterNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(WriterSettings);
	WriterSettings->SetKernelType(EPCGKernelType::PointProcessor);
	WriterSettings->SetSourceText(TEXT(
		"Out_SetFloat(Out_DataIndex, ElementIndex, 'MyFloat', (float)ElementIndex + 0.5f);\n"));

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	HLSLSettings->SetKernelType(EPCGKernelType::PointProcessor);
	HLSLSettings->SetSourceText(TEXT(
		"Out_SetPosition(Out_DataIndex, ElementIndex, In_GetPosition(In_DataIndex, ElementIndex) + GetOffset() + float3(0.0f, 0.0f, 400.0f));\n"
		"Out_SetDensity(Out_DataIndex, ElementIndex, GetMyFloatNested(In_DataIndex, ElementIndex));\n"));

	UPCGComputeSource* SimpleSource = MakeComputeSource(HLSLSettings, TEXT(
		"float3 GetOffset()\n"
		"{\n"
		"	return float3(0.0f, 0.0f, 1500.0f);\n"
		"}\n"));

	UPCGComputeSource* ParsingSource = MakeComputeSource(HLSLSettings, TEXT(
		"float GetMyFloat(int DataIndex, int ElementIndex)\n"
		"{\n"
		"	return In_GetFloat(DataIndex, ElementIndex, 'MyFloat');\n"
		"}\n"));

	UPCGComputeSource* ParsingNestedSource = MakeComputeSource(HLSLSettings, TEXT(
		"float GetMyFloatNested(int DataIndex, int ElementIndex)\n"
		"{\n"
		"	return GetMyFloat(DataIndex, ElementIndex);\n"
		"}\n"),
		TArray<UComputeSource*>{ ParsingSource });

	HLSLSettings->SetAdditionalSources({ ParsingNestedSource, SimpleSource });

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(CreatePointsNode, PCGPinConstants::DefaultOutputLabel, WriterNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(WriterNode, PCGPinConstants::DefaultOutputLabel, HLSLNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return ValidatePoints(this, OutNodeData[0], [&](const FConstPCGPointValueRanges& Ranges, int32 Index)
	{
		// GetOffset() contributes +1500 in Z and the kernel body adds another +400.
		bool bPassed = CheckPositionOffset(this, Ranges, Index, FVector(0.0, 0.0, 1900.0));
		const float ExpectedDensity = (float)Index + 0.5f;
		const float ActualDensity = Ranges.GetPoint(Index).Density;
		bPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Density (expected %.2f, got %.2f)"), Index, ExpectedDensity, ActualDensity), (double)ActualDensity, (double)ExpectedDensity, 0.01);
		return bPassed;
	});
}

/**
 * GPU test: a source reachable through two AdditionalSources paths is emitted once (dedup).
 *
 *   CreatePoints -> CustomHLSL (body calls GetViaB() + GetViaC(); AdditionalSources=[B, C]) -> Gather
 *
 * B and C both depend on Leaf (which defines GetBase). Without the VisitedAdditionalSources dedup, Leaf would
 * be emitted twice and GetBase would be redefined, failing compilation. Verifies the kernel compiles and the
 * combined offset is applied.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGComputeSourceSharedAdditionalSourceTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.ComputeSource.SharedAdditionalSource",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGComputeSourceSharedAdditionalSourceTest::RunTest(const FString& Parameters)
{
	using namespace PCGComputeSourceTestHelpers;

	FPCGGPUGraphTestRunner Runner;

	UPCGNode* CreatePointsNode = AddInputPointsNode(Runner.Graph);

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	HLSLSettings->SetKernelType(EPCGKernelType::PointProcessor);
	HLSLSettings->SetSourceText(TEXT(
		"Out_SetPosition(Out_DataIndex, ElementIndex, In_GetPosition(In_DataIndex, ElementIndex) + GetViaB() + GetViaC());\n"));

	UPCGComputeSource* LeafSource = MakeComputeSource(HLSLSettings, TEXT(
		"float3 GetBase()\n"
		"{\n"
		"	return float3(0.0f, 0.0f, 100.0f);\n"
		"}\n"));

	UPCGComputeSource* BSource = MakeComputeSource(HLSLSettings, TEXT(
		"float3 GetViaB()\n"
		"{\n"
		"	return GetBase() + float3(0.0f, 0.0f, 10.0f);\n"
		"}\n"),
		TArray<UComputeSource*>{ LeafSource });

	UPCGComputeSource* CSource = MakeComputeSource(HLSLSettings, TEXT(
		"float3 GetViaC()\n"
		"{\n"
		"	return GetBase() + float3(0.0f, 0.0f, 20.0f);\n"
		"}\n"),
		TArray<UComputeSource*>{ LeafSource });

	HLSLSettings->SetAdditionalSources({ BSource, CSource });

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(CreatePointsNode, PCGPinConstants::DefaultOutputLabel, HLSLNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return ValidatePoints(this, OutNodeData[0], [&](const FConstPCGPointValueRanges& Ranges, int32 Index)
	{
		// GetViaB() = (0,0,110), GetViaC() = (0,0,120); combined Z offset is 230.
		return CheckPositionOffset(this, Ranges, Index, FVector(0.0, 0.0, 230.0));
	});
}

/**
 * GPU test: cyclic AdditionalSources references terminate and compile.
 *
 *   CreatePoints -> CustomHLSL (body calls GetA(); AdditionalSources=[A]) -> Gather
 *
 * A references B and itself; B references A. The VisitedAdditionalSources guard in CreateParsedSources must
 * break the cycle so traversal terminates (no infinite recursion) and each source is emitted once. Post-order
 * traversal emits B (GetB) before A (GetA, which calls GetB). Verifies the kernel compiles, runs, and produces
 * the expected density.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGComputeSourceCyclicAdditionalSourcesTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.ComputeSource.CyclicAdditionalSources",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGComputeSourceCyclicAdditionalSourcesTest::RunTest(const FString& Parameters)
{
	using namespace PCGComputeSourceTestHelpers;

	FPCGGPUGraphTestRunner Runner;

	UPCGNode* CreatePointsNode = AddInputPointsNode(Runner.Graph);

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	HLSLSettings->SetKernelType(EPCGKernelType::PointProcessor);
	HLSLSettings->SetSourceText(TEXT(
		"Out_SetDensity(Out_DataIndex, ElementIndex, GetA());\n"));

	UPCGComputeSource* SourceA = MakeComputeSource(HLSLSettings, TEXT(
		"float GetA()\n"
		"{\n"
		"	return GetB() + 1.0f;\n"
		"}\n"));

	UPCGComputeSource* SourceB = MakeComputeSource(HLSLSettings, TEXT(
		"float GetB()\n"
		"{\n"
		"	return 41.0f;\n"
		"}\n"),
		TArray<UComputeSource*>{ SourceA });

	// A depends on B and on itself, closing the cycle (A -> B -> A and A -> A).
	SourceA->AdditionalSources.Add(SourceB);
	SourceA->AdditionalSources.Add(SourceA);

	HLSLSettings->SetAdditionalSources({ SourceA });

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(CreatePointsNode, PCGPinConstants::DefaultOutputLabel, HLSLNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return ValidatePoints(this, OutNodeData[0], [&](const FConstPCGPointValueRanges& Ranges, int32 Index)
	{
		// GetA() = GetB() + 1 = 42.
		const float ActualDensity = Ranges.GetPoint(Index).Density;
		return TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Density (expected 42, got %.2f)"), Index, ActualDensity), (double)ActualDensity, 42.0, 0.01);
	});
}

#endif // WITH_EDITOR
