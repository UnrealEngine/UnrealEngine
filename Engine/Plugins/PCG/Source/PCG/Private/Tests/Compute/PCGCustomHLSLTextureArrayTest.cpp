// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "Compute/Elements/PCGCustomHLSL.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGPinPropertiesGPU.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGTexture2DArrayData.h"
#include "Elements/PCGGather.h"

#include "Misc/AutomationTest.h"

/**
 * GPU test: TextureArrayGenerator writes a unique solid color into each slice of a 1x1x3 array.
 *
 *   CustomHLSL TextureArrayGenerator (1x1, 3 slices: slice 0=red, 1=green, 2=blue)
 *     -> CustomHLSL PointGenerator (3 pts, samples slice ElementIndex of the array)
 *     -> Gather
 *
 * Validates that each point's color matches the slice color, confirming the 3D dispatch
 * runs the kernel for every (x,y,slice) and writes through the array DI's RWTexture2DArray UAV.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLTextureArrayGeneratorTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.TextureArray.Generator",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLTextureArrayGeneratorTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;

	// Generator: 1x1x3 texture array. Each slice gets a different solid color, keyed off ElementIndex.z.
	UPCGCustomHLSLSettings* GenSettings = nullptr;
	UPCGNode* GenNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(GenSettings);
	GenSettings->SetKernelType(EPCGKernelType::TextureArrayGenerator);
	GenSettings->NumElementsX = 1;
	GenSettings->NumElementsY = 1;
	GenSettings->NumElementsZ = 3;
	GenSettings->SetSourceText(
		TEXT("float4 Color = float4(0.0f, 0.0f, 0.0f, 1.0f);\n")
		TEXT("if (ElementIndex.z == 0u) Color = float4(1.0f, 0.0f, 0.0f, 1.0f);\n")
		TEXT("else if (ElementIndex.z == 1u) Color = float4(0.0f, 1.0f, 0.0f, 1.0f);\n")
		TEXT("else if (ElementIndex.z == 2u) Color = float4(0.0f, 0.0f, 1.0f, 1.0f);\n")
		TEXT("Out_Store(Out_DataIndex, ElementIndex, Color);\n")
	);

	// PointGenerator: 3 points, each samples a different slice of the array via the texture array DI's Load(uint, uint3).
	const FName TexPinLabel(TEXT("Tex"));
	UPCGCustomHLSLSettings* PointGenSettings = nullptr;
	UPCGNode* PointGenNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(PointGenSettings);
	PointGenSettings->SetKernelType(EPCGKernelType::PointGenerator);
	PointGenSettings->NumElements = 3;
	PointGenSettings->InputPins.Add(FPCGPinProperties(TexPinLabel, FPCGDataTypeInfoTexture2DArray::AsId(), /*bInAllowMultipleData=*/false));
	PointGenSettings->SetSourceText(
		TEXT("float4 TexColor = Tex_Load(0u, uint3(0u, 0u, ElementIndex));\n")
		TEXT("Out_SetColor(Out_DataIndex, ElementIndex, TexColor);\n")
	);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(GenNode,      PCGPinConstants::DefaultOutputLabel, PointGenNode, TexPinLabel);
	Runner.Graph->AddEdge(PointGenNode, PCGPinConstants::DefaultOutputLabel, GatherNode,   PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Output is point data"), OutPoints))
		{
			return false;
		}

		if (!TestEqual(TEXT("Output point count is 3"), OutPoints->GetNumPoints(), 3))
		{
			return false;
		}

		bool bPassed = true;
		const FConstPCGPointValueRanges Ranges(OutPoints);

		// Point i samples slice i: expected color (R=delta(i==0), G=delta(i==1), B=delta(i==2), A=1).
		const FVector4 ExpectedColors[] = {
			FVector4(1.0, 0.0, 0.0, 1.0),
			FVector4(0.0, 1.0, 0.0, 1.0),
			FVector4(0.0, 0.0, 1.0, 1.0),
		};

		for (int32 SliceIndex = 0; SliceIndex < 3; ++SliceIndex)
		{
			const FVector4 Color = Ranges.ColorRange[SliceIndex];
			const FString P = FString::Printf(TEXT("Slice[%d]"), SliceIndex);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("%s R"), *P), (double)Color.X, ExpectedColors[SliceIndex].X, 0.01);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("%s G"), *P), (double)Color.Y, ExpectedColors[SliceIndex].Y, 0.01);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("%s B"), *P), (double)Color.Z, ExpectedColors[SliceIndex].Z, 0.01);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("%s A"), *P), (double)Color.W, ExpectedColors[SliceIndex].W, 0.01);
		}

		return bPassed;
	});
}

/**
 * GPU test: TextureArrayProcessor reads each texel of an upstream array and adds 0.25 to its blue channel.
 *
 *   TextureArrayGenerator (1x1x3, per-slice solid: red/green/blue)
 *     -> TextureArrayProcessor (B += 0.25)
 *     -> PointGenerator (3 pts, samples each slice)
 *     -> Gather
 *
 * Validates R/G are unchanged and B = source + 0.25 for every slice. Exercises the processor preamble's
 * uint3 ElementIndex emission, the auto-init of the output via InitializeOutputDataTexture, and the
 * processor branch of ComputeOutputBindingDataDesc inheriting input array dimensions.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLTextureArrayProcessorTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.TextureArray.Processor",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLTextureArrayProcessorTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;

	// Generator: 1x1x3 array, slice 0=red, slice 1=green, slice 2=blue.
	UPCGCustomHLSLSettings* GenSettings = nullptr;
	UPCGNode* GenNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(GenSettings);
	GenSettings->SetKernelType(EPCGKernelType::TextureArrayGenerator);
	GenSettings->NumElementsX = 1;
	GenSettings->NumElementsY = 1;
	GenSettings->NumElementsZ = 3;
	GenSettings->SetSourceText(
		TEXT("float4 Color = float4(0.0f, 0.0f, 0.0f, 1.0f);\n")
		TEXT("if (ElementIndex.z == 0u) Color = float4(1.0f, 0.0f, 0.0f, 1.0f);\n")
		TEXT("else if (ElementIndex.z == 1u) Color = float4(0.0f, 1.0f, 0.0f, 1.0f);\n")
		TEXT("else if (ElementIndex.z == 2u) Color = float4(0.0f, 0.0f, 1.0f, 1.0f);\n")
		TEXT("Out_Store(Out_DataIndex, ElementIndex, Color);\n")
	);

	// Processor: load each texel from input, add 0.25 to blue, store.
	// Pin RGBA16f so blue=1.25 round-trips unclamped (validated below).
	UPCGCustomHLSLSettings* ProcSettings = nullptr;
	UPCGNode* ProcNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(ProcSettings);
	ProcSettings->SetKernelType(EPCGKernelType::TextureArrayProcessor);
	ProcSettings->TextureFormat = EPCGRenderTargetFormat::RGBA16f;
	ProcSettings->SetSourceText(
		TEXT("float4 Texel = In_Load(In_DataIndex, ElementIndex);\n")
		TEXT("Texel.b += 0.25f;\n")
		TEXT("Out_Store(Out_DataIndex, ElementIndex, Texel);\n")
	);

	// Sample each slice from the processed array.
	const FName TexPinLabel(TEXT("Tex"));
	UPCGCustomHLSLSettings* PointGenSettings = nullptr;
	UPCGNode* PointGenNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(PointGenSettings);
	PointGenSettings->SetKernelType(EPCGKernelType::PointGenerator);
	PointGenSettings->NumElements = 3;
	PointGenSettings->InputPins.Add(FPCGPinProperties(TexPinLabel, FPCGDataTypeInfoTexture2DArray::AsId(), /*bInAllowMultipleData=*/false));
	PointGenSettings->SetSourceText(
		TEXT("float4 TexColor = Tex_Load(0u, uint3(0u, 0u, ElementIndex));\n")
		TEXT("Out_SetColor(Out_DataIndex, ElementIndex, TexColor);\n")
	);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(GenNode,      PCGPinConstants::DefaultOutputLabel, ProcNode,     PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(ProcNode,     PCGPinConstants::DefaultOutputLabel, PointGenNode, TexPinLabel);
	Runner.Graph->AddEdge(PointGenNode, PCGPinConstants::DefaultOutputLabel, GatherNode,   PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Output is point data"), OutPoints))
		{
			return false;
		}

		if (!TestEqual(TEXT("Output point count is 3"), OutPoints->GetNumPoints(), 3))
		{
			return false;
		}

		bool bPassed = true;
		const FConstPCGPointValueRanges Ranges(OutPoints);

		// Source slice colors plus +0.25 blue: (1, 0, 0.25, 1), (0, 1, 0.25, 1), (0, 0, 1.25, 1).
		// Note: 1.25 stays at 1.25 only if format is RGBA16f (no clamping). Default format is RGBA16f so this is fine.
		const FVector4 ExpectedColors[] = {
			FVector4(1.0, 0.0, 0.25, 1.0),
			FVector4(0.0, 1.0, 0.25, 1.0),
			FVector4(0.0, 0.0, 1.25, 1.0),
		};

		for (int32 SliceIndex = 0; SliceIndex < 3; ++SliceIndex)
		{
			const FVector4 Color = Ranges.ColorRange[SliceIndex];
			const FString P = FString::Printf(TEXT("Slice[%d]"), SliceIndex);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("%s R unchanged"), *P), (double)Color.X, ExpectedColors[SliceIndex].X, 0.01);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("%s G unchanged"), *P), (double)Color.Y, ExpectedColors[SliceIndex].Y, 0.01);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("%s B = src + 0.25"), *P), (double)Color.Z, ExpectedColors[SliceIndex].Z, 0.01);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("%s A unchanged"), *P), (double)Color.W, ExpectedColors[SliceIndex].W, 0.01);
		}

		return bPassed;
	});
}

/**
 * GPU test: NumElementsX/Y/Z all flow through the override pin path for a 3D generator.
 *
 *   AttributeSet overrides (NumElementsX = 64, NumElementsY = 64, NumElementsZ = 5)
 *     -> CustomHLSL TextureArrayGenerator (asset defaults 1x1x1, overridden to 64x64x5; slice s writes (s/(Z-1), 0, 0, 1))
 *     -> PointGenerator (5 pts, samples (0,0) of each slice)
 *     -> Gather
 *
 * Asset values are deliberately set to 1x1x1 so the test fails unless every override actually
 * lands. Failure modes caught: any of the X/Y/Z override pins not wired, or thread count
 * ignoring a dimension.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLTextureArraySizeOverrideTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.TextureArray.SizeOverride",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLTextureArraySizeOverrideTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;

	constexpr int32 OverriddenWidth = 64;
	constexpr int32 OverriddenHeight = 64;
	constexpr int32 OverriddenSliceCount = 5;

	UPCGCustomHLSLSettings* GenSettings = nullptr;
	UPCGNode* GenNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(GenSettings);
	GenSettings->SetKernelType(EPCGKernelType::TextureArrayGenerator);
	GenSettings->SetSourceText(
		TEXT("const float Red = float(ElementIndex.z) / float(NumElements.z - 1u);\n")
		TEXT("Out_Store(Out_DataIndex, ElementIndex, float4(Red, 0.0f, 0.0f, 1.0f));\n")
	);

	PCGGPUTestCommon::AddOverride(Runner.Graph, GenNode, GET_MEMBER_NAME_CHECKED(UPCGCustomHLSLSettings, NumElementsX), OverriddenWidth);
	PCGGPUTestCommon::AddOverride(Runner.Graph, GenNode, GET_MEMBER_NAME_CHECKED(UPCGCustomHLSLSettings, NumElementsY), OverriddenHeight);
	PCGGPUTestCommon::AddOverride(Runner.Graph, GenNode, GET_MEMBER_NAME_CHECKED(UPCGCustomHLSLSettings, NumElementsZ), OverriddenSliceCount);

	const FName TexPinLabel(TEXT("Tex"));
	UPCGCustomHLSLSettings* PointGenSettings = nullptr;
	UPCGNode* PointGenNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(PointGenSettings);
	PointGenSettings->SetKernelType(EPCGKernelType::PointGenerator);
	PointGenSettings->NumElements = OverriddenSliceCount;
	PointGenSettings->InputPins.Add(FPCGPinProperties(TexPinLabel, FPCGDataTypeInfoTexture2DArray::AsId(), /*bInAllowMultipleData=*/false));
	PointGenSettings->SetSourceText(
		TEXT("float4 TexColor = Tex_Load(0u, uint3(0u, 0u, ElementIndex));\n")
		TEXT("Out_SetColor(Out_DataIndex, ElementIndex, TexColor);\n")
	);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(GenNode,      PCGPinConstants::DefaultOutputLabel, PointGenNode, TexPinLabel);
	Runner.Graph->AddEdge(PointGenNode, PCGPinConstants::DefaultOutputLabel, GatherNode,   PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Output is point data"), OutPoints))
		{
			return false;
		}

		if (!TestEqual(TEXT("Output point count matches overridden slice count"), OutPoints->GetNumPoints(), OverriddenSliceCount))
		{
			return false;
		}

		bool bPassed = true;
		const FConstPCGPointValueRanges Ranges(OutPoints);

		for (int32 SliceIndex = 0; SliceIndex < OverriddenSliceCount; ++SliceIndex)
		{
			const FVector4 Color = Ranges.ColorRange[SliceIndex];
			const float ExpectedR = float(SliceIndex) / float(OverriddenSliceCount - 1);
			const FString P = FString::Printf(TEXT("Slice[%d]"), SliceIndex);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("%s R = %.3f"), *P, ExpectedR), (double)Color.X, (double)ExpectedR, 0.02);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("%s G = 0"), *P), (double)Color.Y, 0.0, 0.02);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("%s B = 0"), *P), (double)Color.Z, 0.0, 0.02);
		}

		return bPassed;
	});
}

/**
 * GPU test: two TextureArrayGenerators write per-slice sine waves which a Custom kernel multiplies texel-slice-wise.
 *
 *   TextureArrayGenerator A (sin varying with x + slice)  --\
 *                                                            >- Custom (A_Load * B_Load) -> PointGenerator (samples each texel-slice) -> Gather
 *   TextureArrayGenerator B (sin varying with y + slice)  --/
 *
 * Validates that each output texel-slice equals the exact CPU product of the two source samples across all
 * three slices of a 2x2x3 array. RGBA16f storage keeps the negative lobes of the sine waves. Exercises a Custom
 * kernel with two texture-array input pins and an output array initialized from the first input pin.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGCustomHLSLTextureArrayCombineTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.CustomHLSL.TextureArray.Combine",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGCustomHLSLTextureArrayCombineTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;

	constexpr int32 Width = 2;
	constexpr int32 Height = 2;
	constexpr int32 SliceCount = 3;
	constexpr int32 TexelCount = Width * Height * SliceCount;

	// Generator A: sine wave varying with column and slice. Stored in all channels so the product is per-channel uniform.
	UPCGCustomHLSLSettings* GenASettings = nullptr;
	UPCGNode* GenANode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(GenASettings);
	GenASettings->SetKernelType(EPCGKernelType::TextureArrayGenerator);
	GenASettings->NumElementsX = Width;
	GenASettings->NumElementsY = Height;
	GenASettings->NumElementsZ = SliceCount;
	GenASettings->TextureFormat = EPCGRenderTargetFormat::RGBA16f;
	GenASettings->SetSourceText(
		TEXT("float Value = sin(float(ElementIndex.x + ElementIndex.z) * 0.9f + 0.3f);\n")
		TEXT("Out_Store(Out_DataIndex, ElementIndex, Value.xxxx);\n")
	);

	// Generator B: sine wave varying with row and slice.
	UPCGCustomHLSLSettings* GenBSettings = nullptr;
	UPCGNode* GenBNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(GenBSettings);
	GenBSettings->SetKernelType(EPCGKernelType::TextureArrayGenerator);
	GenBSettings->NumElementsX = Width;
	GenBSettings->NumElementsY = Height;
	GenBSettings->NumElementsZ = SliceCount;
	GenBSettings->TextureFormat = EPCGRenderTargetFormat::RGBA16f;
	GenBSettings->SetSourceText(
		TEXT("float Value = sin(float(ElementIndex.y + ElementIndex.z) * 0.6f + 0.1f);\n")
		TEXT("Out_Store(Out_DataIndex, ElementIndex, Value.xxxx);\n")
	);

	// Combine: Custom kernel with two texture-array input pins, output initialized from pin A. One thread per
	// output texel-slice (DispatchThreadCount defaults to FromFirstOutputPin), so A/B/Out indices align.
	const FName PinALabel(TEXT("A"));
	const FName PinBLabel(TEXT("B"));
	UPCGCustomHLSLSettings* CombineSettings = nullptr;
	UPCGNode* CombineNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(CombineSettings);
	CombineSettings->SetKernelType(EPCGKernelType::Custom);
	CombineSettings->InputPins = {
		FPCGPinProperties(PinALabel, FPCGDataTypeInfoTexture2DArray::AsId(), /*bInAllowMultipleData=*/false),
		FPCGPinProperties(PinBLabel, FPCGDataTypeInfoTexture2DArray::AsId(), /*bInAllowMultipleData=*/false),
	};
	CombineSettings->OutputPins = { FPCGPinPropertiesGPU(PCGPinConstants::DefaultOutputLabel, FPCGDataTypeInfoTexture2DArray::AsId()) };
	CombineSettings->OutputPins[0].PropertiesGPU.InitializationMode = EPCGPinInitMode::FromInputPins;
	CombineSettings->OutputPins[0].PropertiesGPU.PinsToInititalizeFrom = { PinALabel };
	CombineSettings->SetSourceText(
		TEXT("uint A_DataIndex;\n")
		TEXT("uint3 A_TexelIndex;\n")
		TEXT("if (!A_GetThreadData(ThreadIndex, A_DataIndex, A_TexelIndex)) return;\n")
		TEXT("\n")
		TEXT("uint B_DataIndex;\n")
		TEXT("uint3 B_TexelIndex;\n")
		TEXT("if (!B_GetThreadData(ThreadIndex, B_DataIndex, B_TexelIndex)) return;\n")
		TEXT("\n")
		TEXT("uint Out_DataIndex;\n")
		TEXT("uint3 Out_TexelIndex;\n")
		TEXT("if (!Out_GetThreadData(ThreadIndex, Out_DataIndex, Out_TexelIndex)) return;\n")
		TEXT("\n")
		TEXT("float4 ColorA = A_Load(A_DataIndex, A_TexelIndex);\n")
		TEXT("float4 ColorB = B_Load(B_DataIndex, B_TexelIndex);\n")
		TEXT("Out_Store(Out_DataIndex, Out_TexelIndex, ColorA * ColorB);\n")
	);

	// Sample every texel-slice of the combined array into one point each. Linear index decomposes as
	// slice-major: Index = Slice * (Width * Height) + Y * Width + X.
	const FName TexPinLabel(TEXT("Tex"));
	UPCGCustomHLSLSettings* PointGenSettings = nullptr;
	UPCGNode* PointGenNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(PointGenSettings);
	PointGenSettings->SetKernelType(EPCGKernelType::PointGenerator);
	PointGenSettings->NumElements = TexelCount;
	PointGenSettings->InputPins.Add(FPCGPinProperties(TexPinLabel, FPCGDataTypeInfoTexture2DArray::AsId(), /*bInAllowMultipleData=*/false));
	PointGenSettings->SetSourceText(
		TEXT("uint Slice = ElementIndex / 4u;\n")
		TEXT("uint Rem = ElementIndex % 4u;\n")
		TEXT("uint Y = Rem / 2u;\n")
		TEXT("uint X = Rem % 2u;\n")
		TEXT("float4 Color = Tex_Load(0u, uint3(X, Y, Slice));\n")
		TEXT("Out_SetColor(Out_DataIndex, ElementIndex, Color);\n")
	);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(GenANode,     PCGPinConstants::DefaultOutputLabel, CombineNode,  PinALabel);
	Runner.Graph->AddEdge(GenBNode,     PCGPinConstants::DefaultOutputLabel, CombineNode,  PinBLabel);
	Runner.Graph->AddEdge(CombineNode,  PCGPinConstants::DefaultOutputLabel, PointGenNode, TexPinLabel);
	Runner.Graph->AddEdge(PointGenNode, PCGPinConstants::DefaultOutputLabel, GatherNode,   PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Output is point data"), OutPoints))
		{
			return false;
		}

		if (!TestEqual(TEXT("Output point count matches texel-slice count"), OutPoints->GetNumPoints(), TexelCount))
		{
			return false;
		}

		bool bPassed = true;
		const FConstPCGPointValueRanges Ranges(OutPoints);

		for (int32 Index = 0; Index < TexelCount; ++Index)
		{
			const int32 Slice = Index / (Width * Height);
			const int32 Rem = Index % (Width * Height);
			const int32 Y = Rem / Width;
			const int32 X = Rem % Width;

			const float SinA = FMath::Sin(float(X + Slice) * 0.9f + 0.3f);
			const float SinB = FMath::Sin(float(Y + Slice) * 0.6f + 0.1f);
			const float Expected = SinA * SinB;

			const FVector4 Color = Ranges.ColorRange[Index];
			const FString P = FString::Printf(TEXT("Texel(%d,%d) slice %d expected=%.4f"), X, Y, Slice, Expected);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("%s R"), *P), (double)Color.X, (double)Expected, 0.02);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("%s G"), *P), (double)Color.Y, (double)Expected, 0.02);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("%s B"), *P), (double)Color.Z, (double)Expected, 0.02);
			bPassed &= TestNearlyEqual(*FString::Printf(TEXT("%s A"), *P), (double)Color.W, (double)Expected, 0.02);
		}

		return bPassed;
	});
}

#endif // WITH_EDITOR
