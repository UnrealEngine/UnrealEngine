// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "Compute/Elements/PCGCustomHLSL.h"
#include "Compute/PCGPinPropertiesGPU.h"
#include "Data/PCGTextureData.h"
#include "Elements/PCGGather.h"

#include "Misc/AutomationTest.h"

namespace PCGGPUOverrideTestHelpers
{
	UPCGNode* AddAttributeSetSourceNode(UPCGGraph* InGraph, const TArray<TPair<FName, int32>>& InAttributes)
	{
		UPCGCustomHLSLSettings* Settings = nullptr;
		UPCGNode* Node = InGraph->AddNodeOfType<UPCGCustomHLSLSettings>(Settings);
		Settings->SetKernelType(EPCGKernelType::Custom);
		Settings->DispatchThreadCount = EPCGDispatchThreadCount::Fixed;
		Settings->FixedThreadCount = 1;
		Settings->InputPins.Empty();
		Settings->OutputPins = { FPCGPinPropertiesGPU(PCGPinConstants::DefaultOutputLabel, FPCGDataTypeIdentifier{ EPCGDataType::Param }) };

		FPCGPinPropertiesGPUStruct& OutGPU = Settings->OutputPins[0].PropertiesGPU;
		OutGPU.InitializationMode = EPCGPinInitMode::Custom;
		OutGPU.DataCount = 1;
		OutGPU.ElementCount = 1;

		// Attributes are created automatically from the Set calls, so no CreatedKernelAttributeKeys are needed.
		FString Source;
		for (const TPair<FName, int32>& Attribute : InAttributes)
		{
			Source += FString::Printf(TEXT("Out_SetInt(0u, 0u, '%s', %d);\n"), *Attribute.Key.ToString(), Attribute.Value);
		}

		Settings->SetSourceText(Source);

		return Node;
	}

	/** Adds a texture generator writing a flat white texture, sized by its NumElementsX and NumElementsY. */
	UPCGNode* AddTextureGeneratorNode(UPCGGraph* InGraph, int32 InNumElementsX, int32 InNumElementsY)
	{
		UPCGCustomHLSLSettings* Settings = nullptr;
		UPCGNode* Node = InGraph->AddNodeOfType<UPCGCustomHLSLSettings>(Settings);
		Settings->SetKernelType(EPCGKernelType::TextureGenerator);
		Settings->NumElementsX = InNumElementsX;
		Settings->NumElementsY = InNumElementsY;
		Settings->SetSourceText(TEXT("Out_Store(Out_DataIndex, ElementIndex, float4(1.0f, 1.0f, 1.0f, 1.0f));\n"));

		return Node;
	}

	/**
	 * Runs the graph and returns the resolution of the single texture gathered from InGatherNode. The generated texture carries its
	 * resolution from creation, so no CPU readback of the texels is needed to read it back.
	 */
	bool GetGeneratedTextureResolution(FAutomationTestBase* InTest, FPCGGPUGraphTestRunner& InRunner, UPCGNode* InGatherNode, FIntPoint& OutResolution)
	{
		TArray<FPCGDataCollection> OutNodeData;
		if (!InRunner.Execute({ .Test = InTest, .CollectOutputDataForNodes = { InGatherNode } }, /*OutNodeData=*/OutNodeData))
		{
			return false;
		}

		return PCGTestsCommon::ValidateSingleTaggedData(InTest, OutNodeData[0], [InTest, &OutResolution](const FPCGTaggedData& TaggedData)
		{
			const UPCGTexture2DSingleBaseData* TextureData = Cast<UPCGTexture2DSingleBaseData>(TaggedData.Data);
			if (!InTest->TestNotNull(TEXT("Output is texture data"), TextureData))
			{
				return false;
			}

			OutResolution = TextureData->GetResolution();
			return true;
		});
	}
}

/**
 * GPU test: one attribute set carrying several attributes drives multiple override pins independently.
 *
 *   Custom kernel (emits an attribute set holding NumElementsX = 8 and NumElementsY = 4)
 *     -> TextureGenerator NumElementsX and NumElementsY override pins (asset values 1x1)
 *     -> Gather
 *
 * Both pins are fed by the same attribute set, so each has to pick the attribute matching its own property. Resolving
 * by position instead collapses both pins onto one attribute and yields a square texture.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGGPUOverrideSharedAttributeSetTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.Overrides.SharedAttributeSet",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGGPUOverrideSharedAttributeSetTest::RunTest(const FString& Parameters)
{
	using namespace PCGGPUOverrideTestHelpers;

	FPCGGPUGraphTestRunner Runner;

	// Deliberately non-square so that reading the wrong attribute for either axis is detectable.
	constexpr int32 OverriddenWidth = 8;
	constexpr int32 OverriddenHeight = 4;

	const FName NumElementsXLabel = GET_MEMBER_NAME_CHECKED(UPCGCustomHLSLSettings, NumElementsX);
	const FName NumElementsYLabel = GET_MEMBER_NAME_CHECKED(UPCGCustomHLSLSettings, NumElementsY);

	UPCGNode* SizeNode = AddAttributeSetSourceNode(Runner.Graph, { { NumElementsXLabel, OverriddenWidth }, { NumElementsYLabel, OverriddenHeight } });

	// Asset values are 1x1 so the test only passes if both overrides land on their own axis.
	UPCGNode* GenNode = AddTextureGeneratorNode(Runner.Graph, /*InNumElementsX=*/1, /*InNumElementsY=*/1);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(SizeNode, PCGPinConstants::DefaultOutputLabel, GenNode, NumElementsXLabel);
	Runner.Graph->AddEdge(SizeNode, PCGPinConstants::DefaultOutputLabel, GenNode, NumElementsYLabel);
	Runner.Graph->AddEdge(GenNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	FIntPoint Resolution = FIntPoint::ZeroValue;
	if (!GetGeneratedTextureResolution(this, Runner, GatherNode, Resolution))
	{
		return false;
	}

	bool bPassed = TestEqual(TEXT("Width comes from the NumElementsX attribute"), Resolution.X, OverriddenWidth);
	bPassed &= TestEqual(TEXT("Height comes from the NumElementsY attribute"), Resolution.Y, OverriddenHeight);
	return bPassed;
}

/**
 * GPU test: an override pin whose attribute set holds no matching attribute keeps the value set on the node.
 *
 *   Custom kernel (emits an attribute set holding Foo and Bar)
 *     -> TextureGenerator NumElementsX override pin (asset values 8x4)
 *     -> Gather
 *
 * Neither attribute matches the property, so the override is reported and dropped. Falling back to the property bag
 * default instead of the authored value would give a zero sized texture.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGGPUOverrideUnmatchedAttributeSetTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.Overrides.UnmatchedAttributeSet",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGGPUOverrideUnmatchedAttributeSetTest::RunTest(const FString& Parameters)
{
	using namespace PCGGPUOverrideTestHelpers;

	FPCGGPUGraphTestRunner Runner;

	constexpr int32 AuthoredWidth = 8;
	constexpr int32 AuthoredHeight = 4;

	AddExpectedError(TEXT("but attribute 'NumElementsX' was not found"), EAutomationExpectedErrorFlags::Contains, /*Occurrences=*/0, /*bIsRegex=*/false);
	AddExpectedError(TEXT("Override pin 'NumElementsX' did not produce a value"), EAutomationExpectedErrorFlags::Contains, /*Occurrences=*/0, /*bIsRegex=*/false);

	// Two attributes so that name matching is required, and neither of them is the one the pin is looking for.
	UPCGNode* SizeNode = AddAttributeSetSourceNode(Runner.Graph, { { TEXT("Foo"), 32 }, { TEXT("Bar"), 16 } });
	UPCGNode* GenNode = AddTextureGeneratorNode(Runner.Graph, AuthoredWidth, AuthoredHeight);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(SizeNode, PCGPinConstants::DefaultOutputLabel, GenNode, GET_MEMBER_NAME_CHECKED(UPCGCustomHLSLSettings, NumElementsX));
	Runner.Graph->AddEdge(GenNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	FIntPoint Resolution = FIntPoint::ZeroValue;
	if (!GetGeneratedTextureResolution(this, Runner, GatherNode, Resolution))
	{
		return false;
	}

	bool bPassed = TestEqual(TEXT("Width falls back to the authored value"), Resolution.X, AuthoredWidth);
	bPassed &= TestEqual(TEXT("Height is untouched"), Resolution.Y, AuthoredHeight);
	return bPassed;
}

#endif // WITH_EDITOR
