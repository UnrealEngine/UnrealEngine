// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "PCGParamData.h"
#include "Compute/Elements/PCGCustomHLSL.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGPinPropertiesGPU.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGCreateAttribute.h"
#include "Elements/PCGCreatePoints.h"
#include "Elements/PCGGather.h"
#include "Metadata/PCGMetadataAttributeTpl.h"

/**
 * GPU test: CustomHLSL PointProcessor translates point positions.
 *
 *   CreatePoints (4 known positions) -> CustomHLSL (X += 10, Y += 25, Z += 50) -> Gather
 *
 * Verifies each output point's position == input position + offset, using a different
 * offset per axis to confirm all three components are written correctly.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLPointTranslateTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.PointTranslate",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLPointTranslateTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;

	// CreatePoints: 4 points at known positions.
	UPCGCreatePointsSettings* CreatePointsSettings = nullptr;
	UPCGNode* CreatePointsNode = Runner.Graph->AddNodeOfType<UPCGCreatePointsSettings>(CreatePointsSettings);
	CreatePointsSettings->PointsToCreate.Empty();

	const TArray<FVector> InputPositions = {
		FVector(  0.f,   0.f,   0.f),
		FVector(100.f, 200.f, 300.f),
		FVector(-50.f,  75.f, 250.f),
		FVector( 10.f, -30.f, -80.f),
	};
	for (const FVector& Pos : InputPositions)
	{
		FPCGPoint& Pt = CreatePointsSettings->PointsToCreate.AddDefaulted_GetRef();
		Pt.Transform.SetLocation(Pos);
	}
	CreatePointsSettings->CoordinateSpace = EPCGCoordinateSpace::World;

	// CustomHLSL PointProcessor: translate by a different amount per axis.
	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	HLSLSettings->KernelType = EPCGKernelType::PointProcessor;
	HLSLSettings->SetSourceText(
		TEXT("float3 Pos = In_GetPosition(In_DataIndex, ElementIndex);\n")
		TEXT("Pos.x += 10.0f;\n")
		TEXT("Pos.y += 25.0f;\n")
		TEXT("Pos.z += 50.0f;\n")
		TEXT("Out_SetPosition(Out_DataIndex, ElementIndex, Pos);\n")
	);

	// Useful to add gather node to grab output data from.
	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(CreatePointsNode, PCGPinConstants::DefaultOutputLabel, HLSLNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ this, { GatherNode } }, OutNodeData))
	{
		return false;
	}

	return PCGGPUTestCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is point data"), OutPoints))
		{
			return false;
		}

		bool bTestPassed = TestEqual(TEXT("Output point count matches input"), OutPoints->GetNumPoints(), InputPositions.Num());

		if (OutPoints->GetNumPoints() == InputPositions.Num())
		{
			const FConstPCGPointValueRanges Ranges(OutPoints);
			for (int32 i = 0; i < InputPositions.Num(); ++i)
			{
				const FVector ExpectedPos = InputPositions[i] + FVector(10.0, 25.0, 50.0);
				const FVector ActualPos = Ranges.TransformRange[i].GetLocation();
				bTestPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] X (expected %.1f, got %.1f)"), i, ExpectedPos.X, ActualPos.X), ActualPos.X, ExpectedPos.X, 0.1);
				bTestPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Y (expected %.1f, got %.1f)"), i, ExpectedPos.Y, ActualPos.Y), ActualPos.Y, ExpectedPos.Y, 0.1);
				bTestPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Z (expected %.1f, got %.1f)"), i, ExpectedPos.Z, ActualPos.Z), ActualPos.Z, ExpectedPos.Z, 0.1);
			}
		}

		return bTestPassed;
	});
}

/**
 * GPU test: Two chained CustomHLSL PointProcessor nodes apply different transforms.
 *
 *   CreatePoints (4 points) -> CustomHLSL (set scale to (2,3,4)) -> CustomHLSL (rotate i*90 deg around Z) -> Gather
 *
 * Verifies the output scale (set by node 1 and carried through node 2) and per-point rotation
 * (0, 90, 180, 270 deg around Z set by node 2), confirming each node in the chain sees the
 * previous node's output data.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLChainedPointProcessorsTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.ChainedPointProcessors",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLChainedPointProcessorsTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;

	// CreatePoints: 4 default points.
	UPCGCreatePointsSettings* CreatePointsSettings = nullptr;
	UPCGNode* CreatePointsNode = Runner.Graph->AddNodeOfType<UPCGCreatePointsSettings>(CreatePointsSettings);
	CreatePointsSettings->PointsToCreate.Empty();
	for (int32 i = 0; i < 4; ++i)
	{
		CreatePointsSettings->PointsToCreate.AddDefaulted();
	}
	CreatePointsSettings->CoordinateSpace = EPCGCoordinateSpace::World;

	// First HLSL node: set non-uniform scale.
	UPCGCustomHLSLSettings* HLSLSettings1 = nullptr;
	UPCGNode* HLSLNode1 = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings1);
	HLSLSettings1->KernelType = EPCGKernelType::PointProcessor;
	HLSLSettings1->SetSourceText(
		TEXT("Out_SetScale(Out_DataIndex, ElementIndex, float3(2.0f, 3.0f, 4.0f));\n")
	);

	// Second HLSL node: rotate each point by a different angle around Z (0, 90, 180, 270 deg).
	// Scale from node 1 should be carried through.
	UPCGCustomHLSLSettings* HLSLSettings2 = nullptr;
	UPCGNode* HLSLNode2 = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings2);
	HLSLSettings2->KernelType = EPCGKernelType::PointProcessor;
	HLSLSettings2->SetSourceText(
		TEXT("FQuat Rot = Quat_FromAxisAngle(half3(0.0f, 0.0f, 1.0f), ElementIndex * 1.5707963f);\n")
		TEXT("Out_SetRotation(Out_DataIndex, ElementIndex, Rot);\n")
	);

	// Useful to add gather node to grab output data from.
	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(CreatePointsNode, PCGPinConstants::DefaultOutputLabel, HLSLNode1, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(HLSLNode1,        PCGPinConstants::DefaultOutputLabel, HLSLNode2, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(HLSLNode2,        PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ this, { GatherNode } }, OutNodeData))
	{
		return false;
	}

	return PCGGPUTestCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is point data"), OutPoints))
		{
			return false;
		}

		constexpr int32 ExpectedPointCount = 4;
		bool bTestPassed = TestEqual(TEXT("Output point count matches input"), OutPoints->GetNumPoints(), ExpectedPointCount);

		if (OutPoints->GetNumPoints() == ExpectedPointCount)
		{
			const FVector ExpectedScale(2.f, 3.f, 4.f);

			const FConstPCGPointValueRanges Ranges(OutPoints);
			for (int32 i = 0; i < ExpectedPointCount; ++i)
			{
				const FVector ActualScale = Ranges.TransformRange[i].GetScale3D();
				bTestPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Scale X (expected %.1f, got %.1f)"), i, ExpectedScale.X, ActualScale.X), ActualScale.X, ExpectedScale.X, 0.01);
				bTestPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Scale Y (expected %.1f, got %.1f)"), i, ExpectedScale.Y, ActualScale.Y), ActualScale.Y, ExpectedScale.Y, 0.01);
				bTestPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Scale Z (expected %.1f, got %.1f)"), i, ExpectedScale.Z, ActualScale.Z), ActualScale.Z, ExpectedScale.Z, 0.01);

				const FQuat ExpectedRot(FVector::ZAxisVector, FMath::DegreesToRadians(90.f * i));
				const FQuat ActualRot = Ranges.TransformRange[i].GetRotation();
				bTestPassed &= TestTrue(*FString::Printf(TEXT("Point[%d] rotation matches expected %d deg around Z"), i, 90 * i), ActualRot.Equals(ExpectedRot, 0.01f));
			}
		}

		return bTestPassed;
	});
}

/**
 * GPU test: CustomHLSL AttributeSetProcessor doubles a float attribute.
 *
 *   CreateAttributeSet (Value=5) -> CustomHLSL (Value *= 2) -> Gather
 *
 * Verifies the output attribute set has Value == 10.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLAttributeSetDoubleValueTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.AttributeSetDoubleValue",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLAttributeSetDoubleValueTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;

	// CreateAttributeSet: one element with float attribute "Value" = 5.
	UPCGCreateAttributeSetSettings* CreateAttrSettings = nullptr;
	UPCGNode* CreateAttrNode = Runner.Graph->AddNodeOfType<UPCGCreateAttributeSetSettings>(CreateAttrSettings);
	CreateAttrSettings->AttributeTypes.Type = EPCGMetadataTypes::Float;
	CreateAttrSettings->AttributeTypes.FloatValue = 5.0f;
	CreateAttrSettings->OutputTarget.SetAttributeName(FName(TEXT("Value")));

	// CustomHLSL AttributeSetProcessor: Value *= 2.
	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	HLSLSettings->SetKernelType(EPCGKernelType::AttributeSetProcessor);
	HLSLSettings->SetSourceText(
		TEXT("float v = In_GetFloat(In_DataIndex, ElementIndex, 'Value');\n")
		TEXT("Out_SetFloat(Out_DataIndex, ElementIndex, 'Value', v * 2.0f);\n")
	);

	// Useful to add gather node to grab output data from.
	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(CreateAttrNode, PCGPinConstants::DefaultOutputLabel, HLSLNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ this, { GatherNode } }, OutNodeData))
	{
		return false;
	}

	return PCGGPUTestCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGParamData* OutParams = Cast<UPCGParamData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is attribute set data"), OutParams))
		{
			return false;
		}

		const UPCGMetadata* Metadata = OutParams->ConstMetadata();
		if (!TestNotNull(TEXT("Output has metadata"), Metadata))
		{
			return false;
		}

		const FPCGMetadataAttribute<float>* FloatAttr = Metadata->GetConstTypedAttribute<float>(FName(TEXT("Value")));
		if (!TestNotNull(TEXT("Output has 'Value' float attribute"), FloatAttr))
		{
			return false;
		}

		const double ActualValue = FloatAttr->GetValueFromItemKey(0);
		return TestNearlyEqual(*FString::Printf(TEXT("Value attribute doubled (expected 10.0, got %.1f)"), ActualValue), ActualValue, 10.0, 0.1);
	});
}

/**
 * GPU test: CustomHLSL AttributeSetProcessor passes a string attribute through unchanged.
 *
 *   CreateAttributeSet (StringAttr="Hello") -> CustomHLSL (read StringAttr, write StringAttr) -> Gather
 *
 * Verifies the output attribute set has StringAttr == "Hello".
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLAttributeSetStringAttributeTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.AttributeSetStringAttribute",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLAttributeSetStringAttributeTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;

	// CreateAttributeSet: one element with string attribute "StringAttr" = "Hello".
	UPCGCreateAttributeSetSettings* CreateAttrSettings = nullptr;
	UPCGNode* CreateAttrNode = Runner.Graph->AddNodeOfType<UPCGCreateAttributeSetSettings>(CreateAttrSettings);
	CreateAttrSettings->AttributeTypes.Type = EPCGMetadataTypes::String;
	CreateAttrSettings->AttributeTypes.StringValue = TEXT("Hello");
	CreateAttrSettings->OutputTarget.SetAttributeName(FName(TEXT("StringAttr")));

	// CustomHLSL AttributeSetProcessor: read StringAttr and write it back unchanged.
	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	HLSLSettings->SetKernelType(EPCGKernelType::AttributeSetProcessor);
	HLSLSettings->SetSourceText(
		TEXT("int StringAttrVal = In_GetStringKey(In_DataIndex, ElementIndex, 'StringAttr');\n")
		TEXT("Out_SetStringKey(Out_DataIndex, ElementIndex, 'StringAttr', StringAttrVal);\n")
	);

	// Useful to add gather node to grab output data from.
	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(CreateAttrNode, PCGPinConstants::DefaultOutputLabel, HLSLNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ this, { GatherNode } }, OutNodeData))
	{
		return false;
	}

	return PCGGPUTestCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGParamData* OutParams = Cast<UPCGParamData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is attribute set data"), OutParams))
		{
			return false;
		}

		const UPCGMetadata* Metadata = OutParams->ConstMetadata();
		if (!TestNotNull(TEXT("Output has metadata"), Metadata))
		{
			return false;
		}

		const FPCGMetadataAttribute<FString>* StringAttr = Metadata->GetConstTypedAttribute<FString>(FName(TEXT("StringAttr")));
		if (!TestNotNull(TEXT("Output has 'StringAttr' string attribute"), StringAttr))
		{
			return false;
		}

		const FString ActualValue = StringAttr->GetValueFromItemKey(0);
		return TestEqual(
			*FString::Printf(TEXT("'StringAttr' attribute passed through (expected 'Hello', got '%s')"), *ActualValue),
			ActualValue, FString(TEXT("Hello")));
	});
}

/**
 * GPU test: CustomHLSL PointProcessor with pin labels containing spaces.
 *
 *   CreatePoints (4 known positions) -> CustomHLSL (X += 100) -> Gather
 *
 * The CustomHLSL node uses "Input Points" as input pin label and "Output Points" as output pin label.
 * The graph compiler sanitizes these to "Input_Points" and "Output_Points" for HLSL code generation.
 * The HLSL source references the sanitized names. Verifies the end-to-end pipeline produces
 * correct output, confirming that pin label sanitization works in the compiler.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLSanitizedPinLabelsTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.SanitizedPinLabels",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLSanitizedPinLabelsTest::RunTest(const FString& Parameters)
{
	// Verify our test labels actually need sanitization.
	const FName OriginalInputLabel(TEXT("Input Points"));
	const FName OriginalOutputLabel(TEXT("Output Points"));
	TestFalse(TEXT("Input label requires sanitization"), PCGComputeHelpers::IsValidHLSLPinLabel(OriginalInputLabel));
	TestFalse(TEXT("Output label requires sanitization"), PCGComputeHelpers::IsValidHLSLPinLabel(OriginalOutputLabel));

	// Sanitize — mimics what PostEditChangeProperty does in the editor when a user types a label with spaces.
	const FName SanitizedInputLabel(PCGComputeHelpers::SanitizePinLabelForHLSL(OriginalInputLabel));
	const FName SanitizedOutputLabel(PCGComputeHelpers::SanitizePinLabelForHLSL(OriginalOutputLabel));
	TestEqual(TEXT("Input label sanitized"), SanitizedInputLabel, FName(TEXT("Input_Points")));
	TestEqual(TEXT("Output label sanitized"), SanitizedOutputLabel, FName(TEXT("Output_Points")));

	FPCGGPUGraphTestRunner Runner;

	// CreatePoints: 4 points at known positions.
	UPCGCreatePointsSettings* CreatePointsSettings = nullptr;
	UPCGNode* CreatePointsNode = Runner.Graph->AddNodeOfType<UPCGCreatePointsSettings>(CreatePointsSettings);
	CreatePointsSettings->PointsToCreate.Empty();

	const TArray<FVector> InputPositions = {
		FVector(  0.f,   0.f,   0.f),
		FVector(100.f, 200.f, 300.f),
		FVector(-50.f,  75.f, 250.f),
		FVector( 10.f, -30.f, -80.f),
	};
	for (const FVector& Pos : InputPositions)
	{
		FPCGPoint& Pt = CreatePointsSettings->PointsToCreate.AddDefaulted_GetRef();
		Pt.Transform.SetLocation(Pos);
	}
	CreatePointsSettings->CoordinateSpace = EPCGCoordinateSpace::World;

	// CustomHLSL PointProcessor with sanitized pin labels (spaces replaced with underscores).
	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	HLSLSettings->KernelType = EPCGKernelType::PointProcessor;

	// Use the sanitized labels on the pins, same as the editor would after PostEditChangeProperty.
	HLSLSettings->InputPins = { FPCGPinProperties(SanitizedInputLabel, FPCGDataTypeIdentifier{EPCGDataType::Point}) };
	HLSLSettings->OutputPins = { FPCGPinPropertiesGPU(SanitizedOutputLabel, FPCGDataTypeIdentifier{EPCGDataType::Point}) };

	HLSLSettings->SetSourceText(
		TEXT("float3 Pos = Input_Points_GetPosition(Input_Points_DataIndex, ElementIndex);\n")
		TEXT("Pos.x += 100.0f;\n")
		TEXT("Output_Points_SetPosition(Output_Points_DataIndex, ElementIndex, Pos);\n")
	);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(CreatePointsNode, PCGPinConstants::DefaultOutputLabel, HLSLNode, SanitizedInputLabel);
	Runner.Graph->AddEdge(HLSLNode, SanitizedOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ this, { GatherNode } }, OutNodeData))
	{
		return false;
	}

	return PCGGPUTestCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is point data"), OutPoints))
		{
			return false;
		}

		bool bTestPassed = TestEqual(TEXT("Output point count matches input"), OutPoints->GetNumPoints(), InputPositions.Num());

		if (OutPoints->GetNumPoints() == InputPositions.Num())
		{
			const FConstPCGPointValueRanges Ranges(OutPoints);
			for (int32 i = 0; i < InputPositions.Num(); ++i)
			{
				const FVector ExpectedPos = InputPositions[i] + FVector(100.0, 0.0, 0.0);
				const FVector ActualPos = Ranges.TransformRange[i].GetLocation();
				bTestPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] X (expected %.1f, got %.1f)"), i, ExpectedPos.X, ActualPos.X), ActualPos.X, ExpectedPos.X, 0.1);
				bTestPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Y (expected %.1f, got %.1f)"), i, ExpectedPos.Y, ActualPos.Y), ActualPos.Y, ExpectedPos.Y, 0.1);
				bTestPassed &= TestNearlyEqual(*FString::Printf(TEXT("Point[%d] Z (expected %.1f, got %.1f)"), i, ExpectedPos.Z, ActualPos.Z), ActualPos.Z, ExpectedPos.Z, 0.1);
			}
		}

		return bTestPassed;
	});
}

#endif // WITH_EDITOR
