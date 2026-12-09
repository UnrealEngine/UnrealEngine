// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"
#include "Tests/PCGTestsCommon.h"

#include "PCGGraph.h"
#include "Compute/Elements/PCGCustomHLSL.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGTexture2DArrayData.h"
#include "Data/PCGTextureData.h"
#include "Elements/PCGDownsampleTexture.h"
#include "Elements/PCGGather.h"
#include "Elements/PCGGetTexture2DArrayData.h"
#include "Elements/PCGTextureSampler.h"

#include "Engine/Texture2D.h"
#include "Engine/Texture2DArray.h"
#include "TextureResource.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "UObject/UnrealType.h"
#include "RenderCooker/TextureBuildData.h"

namespace PCGDownsampleTextureTestHelpers
{
	// Distinct solid color per slice so a slice-selection bug shows up as a slice reading the wrong color.
	FLinearColor SliceColor(int32 Slice)
	{
		return FLinearColor(0.1f * (Slice + 1), 0.2f * (Slice + 1), 0.3f * (Slice + 1), 1.0f);
	}

	// Build a transient solid-color UTexture2D and make its GPU resource ready.
	UTexture2D* CreateSolidTexture2D(int32 Size, const FColor& Color)
	{
		// CreateTransient builds platform data synchronously (no async texture compilation), so the GPU resource resolves
		// at the exact size after UpdateResource. Source.Init would defer to the texture compiler and the downsample node
		// would read a placeholder resource (wrong extent) before compilation finished.
		UTexture2D* Texture = UTexture2D::CreateTransient(Size, Size, EPixelFormat::PF_B8G8R8A8);
		Texture->SRGB = 0;
		Texture->GetPartial<FTextureBuildData>().MipGenSettings = TMGS_NoMipmaps;

		FColor* MipData = reinterpret_cast<FColor*>(Texture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE));
		for (int32 Texel = 0; Texel < Size * Size; ++Texel)
		{
			*MipData++ = Color;
		}
		Texture->GetPlatformData()->Mips[0].BulkData.Unlock();

		Texture->UpdateResource();

		// The downsample node queries the RHI for the input texture, so the GPU resource must be ready first.
		FlushRenderingCommands();
		return Texture;
	}

	// Build a transient UTexture2DArray with a distinct solid color per slice and make its GPU resource ready.
	UTexture2DArray* CreateSolidTextureArray(int32 Size, int32 NumSlices)
	{
		UTexture2DArray* TextureArray = UTexture2DArray::CreateTransient(Size, Size, NumSlices, EPixelFormat::PF_B8G8R8A8);
		TextureArray->SRGB = 0;
		TextureArray->GetPartial<FTextureBuildData>().MipGenSettings = TMGS_NoMipmaps;

		// Mip 0 BulkData stores all slices contiguously (slice-major).
		FColor* MipData = reinterpret_cast<FColor*>(TextureArray->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE));
		for (int32 Slice = 0; Slice < NumSlices; ++Slice)
		{
			const FColor Color = SliceColor(Slice).ToFColor(/*bSRGB=*/false);
			for (int32 Texel = 0; Texel < Size * Size; ++Texel)
			{
				*MipData++ = Color;
			}
		}
		TextureArray->GetPlatformData()->Mips[0].BulkData.Unlock();

		TextureArray->UpdateResource();
		FlushRenderingCommands();
		return TextureArray;
	}

	// Poll RequestCPUReadback() until the texture data's CPU copy is available.
	bool WaitForReadback(const UPCGTexture2DBaseData* TextureData)
	{
		constexpr int32 MaxIter = 10000;
		for (int32 Iter = 0; Iter < MaxIter; ++Iter)
		{
			if (TextureData->RequestCPUReadback())
			{
				return true;
			}

			FPlatformProcess::SleepNoStats(0.001f);
			FlushRenderingCommands();
		}

		return false;
	}

	// Validate a downsampled single (non-array) texture: correct type/resolution and top mip matching ExpectedColor.
	bool ValidateSingleTextureOutput(FPCGTestBaseClass* Test, const FPCGDataCollection& Output, int32 Size, const FLinearColor& ExpectedColor)
	{
		return PCGTestsCommon::ValidateSingleTaggedData(Test, Output, [&](const FPCGTaggedData& TaggedData)
		{
			const UPCGTextureData* TextureData = Cast<UPCGTextureData>(TaggedData.Data);
			if (!Test->TestNotNull(TEXT("Output is non-array texture data"), TextureData))
			{
				return false;
			}

			if (!Test->TestEqual(TEXT("Output resolution matches source"), TextureData->GetResolution(), FIntPoint(Size, Size)))
			{
				return false;
			}

			// The downsample node populates a full mip chain on the output, so the mip count should be FloorLog2(MaxDim) + 1.
			const int32 ExpectedMips = FMath::FloorLog2(static_cast<uint32>(Size)) + 1;
			if (!Test->TestEqual(TEXT("Output has a full mip chain"), static_cast<int32>(TextureData->GetNumMips()), ExpectedMips))
			{
				return false;
			}

			if (!Test->TestTrue(TEXT("Output CPU readback completed"), WaitForReadback(TextureData)))
			{
				return false;
			}

			const TArray<FLinearColor>& ColorData = TextureData->GetColorData();
			if (!Test->TestEqual(TEXT("ColorData size = Width * Height"), ColorData.Num(), Size * Size))
			{
				return false;
			}

			bool bPassed = true;
			for (int32 Texel = 0; Texel < Size * Size; ++Texel)
			{
				bPassed &= Test->TestTrue(*FString::Printf(TEXT("Texel %d matches expected color"), Texel), ColorData[Texel].Equals(ExpectedColor, 0.02f));
			}

			return bPassed;
		});
	}

	// Validate a downsampled texture array: correct type/resolution/slice count and each slice's top mip matching its source color.
	bool ValidateTextureArrayOutput(FPCGTestBaseClass* Test, const FPCGDataCollection& Output, int32 Size, int32 NumSlices)
	{
		return PCGTestsCommon::ValidateSingleTaggedData(Test, Output, [&](const FPCGTaggedData& TaggedData)
		{
			const UPCGTexture2DArrayData* ArrayData = Cast<UPCGTexture2DArrayData>(TaggedData.Data);
			if (!Test->TestNotNull(TEXT("Output is texture array data"), ArrayData))
			{
				return false;
			}

			if (!Test->TestEqual(TEXT("Output resolution matches source"), ArrayData->GetResolution(), FIntPoint(Size, Size)) ||
				!Test->TestEqual(TEXT("Output array size matches source"), static_cast<int32>(ArrayData->GetArraySize()), NumSlices))
			{
				return false;
			}

			// The downsample node populates a full mip chain on the output, so the mip count should be FloorLog2(MaxDim) + 1.
			const int32 ExpectedMips = FMath::FloorLog2(static_cast<uint32>(Size)) + 1;
			if (!Test->TestEqual(TEXT("Output has a full mip chain"), static_cast<int32>(ArrayData->GetNumMips()), ExpectedMips))
			{
				return false;
			}

			if (!Test->TestTrue(TEXT("Output CPU readback completed"), WaitForReadback(ArrayData)))
			{
				return false;
			}

			// ColorData is slice-major: index = Slice * Size * Size + Texel.
			const TArray<FLinearColor>& ColorData = ArrayData->GetColorData();
			if (!Test->TestEqual(TEXT("ColorData size = Width * Height * Slices"), ColorData.Num(), Size * Size * NumSlices))
			{
				return false;
			}

			bool bPassed = true;
			for (int32 Slice = 0; Slice < NumSlices; ++Slice)
			{
				const FLinearColor Expected = SliceColor(Slice);
				const int32 SliceOffset = Slice * Size * Size;
				for (int32 Texel = 0; Texel < Size * Size; ++Texel)
				{
					const FLinearColor Actual = ColorData[SliceOffset + Texel];
					bPassed &= Test->TestTrue(*FString::Printf(TEXT("Slice %d texel %d matches slice color"), Slice, Texel), Actual.Equals(Expected, 0.02f));
				}
			}

			return bPassed;
		});
	}
}

/**
 * GPU test: downsample a single (non-array) texture object (UTexture2D).
 *
 *   Get Texture Data (transient 8x8 solid-color UTexture2D) -> DownsampleTexture -> Gather
 *
 * This is the direct regression case for the crash this CL fixes. The Get Texture Data node yields a TextureObject
 * resource. The downsampled output must be a single 8x8 non-array texture whose top mip matches the source color.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGDownsampleTextureObject2DTest,
	FPCGTestBaseClass,
	"Plugins.PCG.DownsampleTexture.TextureObject.Texture2D",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGDownsampleTextureObject2DTest::RunTest(const FString& Parameters)
{
	using namespace PCGDownsampleTextureTestHelpers;

	constexpr int32 Size = 8;
	const FColor SourceColor(64, 128, 192, 255);

	UTexture2D* Texture = CreateSolidTexture2D(Size, SourceColor);

	FPCGGPUGraphTestRunner Runner;

	UPCGTextureSamplerSettings* SamplerSettings = nullptr;
	UPCGNode* SamplerNode = Runner.Graph->AddNodeOfType<UPCGTextureSamplerSettings>(SamplerSettings);
	SamplerSettings->SetTexture(Texture);
	SamplerSettings->bSynchronousLoad = true;

	UPCGDownsampleTextureSettings* DownsampleSettings = nullptr;
	UPCGNode* DownsampleNode = Runner.Graph->AddNodeOfType<UPCGDownsampleTextureSettings>(DownsampleSettings);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(SamplerNode, PCGPinConstants::DefaultOutputLabel, DownsampleNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(DownsampleNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	const FLinearColor ExpectedColor(SourceColor.R / 255.0f, SourceColor.G / 255.0f, SourceColor.B / 255.0f, SourceColor.A / 255.0f);
	return ValidateSingleTextureOutput(this, OutNodeData[0], Size, ExpectedColor);
}

/**
 * GPU test: downsample a texture array object (UTexture2DArray).
 *
 *   Get Texture 2D Array Data (transient 8x8x3 array, per-slice solid color) -> DownsampleTexture -> Gather
 *
 * The Get node yields a TextureObject array resource. The downsampled output must be a single 8x8x3 array whose
 * per-slice top mip matches the source slice colors, confirming slices are copied independently (not all slice 0).
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGDownsampleTextureObjectArrayTest,
	FPCGTestBaseClass,
	"Plugins.PCG.DownsampleTexture.TextureObject.Texture2DArray",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGDownsampleTextureObjectArrayTest::RunTest(const FString& Parameters)
{
	using namespace PCGDownsampleTextureTestHelpers;

	constexpr int32 Size = 8;
	constexpr int32 NumSlices = 3;

	UTexture2DArray* TextureArray = CreateSolidTextureArray(Size, NumSlices);

	FPCGGPUGraphTestRunner Runner;

	UPCGGetTexture2DArrayDataSettings* GetArraySettings = nullptr;
	UPCGNode* GetArrayNode = Runner.Graph->AddNodeOfType<UPCGGetTexture2DArrayDataSettings>(GetArraySettings);
	GetArraySettings->Texture = TextureArray;
	GetArraySettings->bSynchronousLoad = true;

	UPCGDownsampleTextureSettings* DownsampleSettings = nullptr;
	UPCGNode* DownsampleNode = Runner.Graph->AddNodeOfType<UPCGDownsampleTextureSettings>(DownsampleSettings);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(GetArrayNode, PCGPinConstants::DefaultOutputLabel, DownsampleNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(DownsampleNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return ValidateTextureArrayOutput(this, OutNodeData[0], Size, NumSlices);
}

/**
 * GPU test: downsample an exported (GPU-resident) single texture from a Custom HLSL Texture Generator.
 *
 *   CustomHLSL TextureGenerator (8x8 solid color) -> DownsampleTexture -> Gather
 *
 * The generator output arrives at the Downsample node as an ExportedTexture (pooled RT handle), the other input path.
 * Validates the downsampled output is an 8x8 non-array texture whose top mip matches the generated color.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGDownsampleExportedTexture2DTest,
	FPCGTestBaseClass,
	"Plugins.PCG.DownsampleTexture.Exported.Texture2D",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGDownsampleExportedTexture2DTest::RunTest(const FString& Parameters)
{
	using namespace PCGDownsampleTextureTestHelpers;

	constexpr int32 Size = 8;

	FPCGGPUGraphTestRunner Runner;

	UPCGCustomHLSLSettings* GenSettings = nullptr;
	UPCGNode* GenNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(GenSettings);
	GenSettings->SetKernelType(EPCGKernelType::TextureGenerator);
	GenSettings->NumElementsX = Size;
	GenSettings->NumElementsY = Size;
	GenSettings->SetSourceText(TEXT("Out_Store(Out_DataIndex, ElementIndex, float4(0.25f, 0.5f, 0.75f, 1.0f));\n"));

	UPCGDownsampleTextureSettings* DownsampleSettings = nullptr;
	UPCGNode* DownsampleNode = Runner.Graph->AddNodeOfType<UPCGDownsampleTextureSettings>(DownsampleSettings);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(GenNode, PCGPinConstants::DefaultOutputLabel, DownsampleNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(DownsampleNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return ValidateSingleTextureOutput(this, OutNodeData[0], Size, FLinearColor(0.25f, 0.5f, 0.75f, 1.0f));
}

/**
 * GPU test: downsample an exported (GPU-resident) texture array from a Custom HLSL Texture Array Generator.
 *
 *   CustomHLSL TextureArrayGenerator (8x8x3, per-slice solid color) -> DownsampleTexture -> Gather
 *
 * Validates the downsampled output is an 8x8x3 array whose per-slice top mip matches the generated slice colors,
 * exercising the exported-array input path and per-slice copy.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGDownsampleExportedTextureArrayTest,
	FPCGTestBaseClass,
	"Plugins.PCG.DownsampleTexture.Exported.Texture2DArray",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGDownsampleExportedTextureArrayTest::RunTest(const FString& Parameters)
{
	using namespace PCGDownsampleTextureTestHelpers;

	constexpr int32 Size = 8;
	constexpr int32 NumSlices = 3;

	FPCGGPUGraphTestRunner Runner;

	UPCGCustomHLSLSettings* GenSettings = nullptr;
	UPCGNode* GenNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(GenSettings);
	GenSettings->SetKernelType(EPCGKernelType::TextureArrayGenerator);
	GenSettings->NumElementsX = Size;
	GenSettings->NumElementsY = Size;
	GenSettings->NumElementsZ = NumSlices;
	// Per-slice colors match SliceColor(): slice s = (0.1*(s+1), 0.2*(s+1), 0.3*(s+1), 1).
	GenSettings->SetSourceText(
		TEXT("float Scale = float(ElementIndex.z + 1u);\n")
		TEXT("Out_Store(Out_DataIndex, ElementIndex, float4(0.1f * Scale, 0.2f * Scale, 0.3f * Scale, 1.0f));\n")
	);

	UPCGDownsampleTextureSettings* DownsampleSettings = nullptr;
	UPCGNode* DownsampleNode = Runner.Graph->AddNodeOfType<UPCGDownsampleTextureSettings>(DownsampleSettings);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(GenNode, PCGPinConstants::DefaultOutputLabel, DownsampleNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(DownsampleNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return ValidateTextureArrayOutput(this, OutNodeData[0], Size, NumSlices);
}

IMPLEMENT_CUSTOM_COMPLEX_AUTOMATION_TEST(
	FPCGDownsampleTexturePaddingTest,
	FPCGTestBaseClass,
	"Plugins.PCG.DownsampleTexture.Padding",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

void FPCGDownsampleTexturePaddingTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (int32 Case = 0; Case < 16; ++Case)
	{
		OutBeautifiedNames.Add(FString::Printf(TEXT("%s.%s.%s"),
			(Case & 1) ? TEXT("Array") : TEXT("Single"),
			(Case & 2) ? TEXT("FormatConversion") : TEXT("ExportedR8"),
			(Case & 12) == 12 ? TEXT("Both") : (Case & 8) ? TEXT("Square") : (Case & 4) ? TEXT("PowerOfTwo") : TEXT("Unpadded")));
		OutTestCommands.Add(FString::FromInt(Case));
	}
}

bool FPCGDownsampleTexturePaddingTest::RunTest(const FString& Parameters)
{
	using namespace PCGDownsampleTextureTestHelpers;

	const int32 Case = FCString::Atoi(*Parameters);
	const bool bArray = (Case & 1) != 0;
	const bool bConvertFormat = (Case & 2) != 0;
	const bool bPowerOfTwo = (Case & 4) != 0;
	const bool bSquare = (Case & 8) != 0;
	const int32 NumSlices = bArray ? 2 : 1;
	const FIntPoint InputResolution(8, 12);
	const FIntPoint ExpectedResolution = bSquare ? (bPowerOfTwo ? FIntPoint(16, 16) : FIntPoint(12, 12))
		: bPowerOfTwo ? FIntPoint(8, 16) : InputResolution;
	const FTransform SourceTransform(FRotator(17.0, 31.0, -9.0), FVector(-119360.0, 24384.0, 512.0), FVector(384.0, 640.0, 100.0));

	FPCGGPUGraphTestRunner Runner;
	UPCGNode* SourceNode = nullptr;
	if (bConvertFormat)
	{
		// Compressed input must be converted for the mip render passes; exercise both draw-copy paths.
		UTexture2D* Texture = bArray ? nullptr : UTexture2D::CreateTransient(InputResolution.X, InputResolution.Y, PF_DXT1);
		UTexture2DArray* TextureArray = bArray ? UTexture2DArray::CreateTransient(InputResolution.X, InputResolution.Y, NumSlices, PF_DXT1) : nullptr;
		if ((!bArray && Texture == nullptr) || (bArray && TextureArray == nullptr))
		{
			AddError(TEXT("Could not create the source texture."));
			return false;
		}

		FTexturePlatformData* PlatformData = bArray ? TextureArray->GetPlatformData() : Texture->GetPlatformData();
		if (PlatformData == nullptr || PlatformData->Mips.IsEmpty())
		{
			AddError(TEXT("Source texture has no mip data."));
			return false;
		}

		uint16* MipData = static_cast<uint16*>(PlatformData->Mips[0].BulkData.Lock(LOCK_READ_WRITE));
		if (MipData == nullptr)
		{
			PlatformData->Mips[0].BulkData.Unlock();
			AddError(TEXT("Could not lock the source mip."));
			return false;
		}

		// Six BC1 blocks per slice, each with two RGB565 endpoints and 32 bits of indices. Only the last block of slice zero is white.
		constexpr int32 BlocksPerSlice = 6;
		constexpr int32 WordsPerBlock = 4;
		FMemory::Memzero(MipData, BlocksPerSlice * WordsPerBlock * NumSlices * sizeof(uint16));
		MipData[(BlocksPerSlice - 1) * WordsPerBlock] = MAX_uint16;
		PlatformData->Mips[0].BulkData.Unlock();

		if (bArray)
		{
			TextureArray->SRGB = false;
			TextureArray->UpdateResource();
			UPCGGetTexture2DArrayDataSettings* SourceSettings = nullptr;
			SourceNode = Runner.Graph->AddNodeOfType<UPCGGetTexture2DArrayDataSettings>(SourceSettings);
			SourceSettings->Texture = TextureArray;
			SourceSettings->bSynchronousLoad = true;
		}
		else
		{
			Texture->SRGB = false;
			Texture->UpdateResource();
			UPCGTextureSamplerSettings* SourceSettings = nullptr;
			SourceNode = Runner.Graph->AddNodeOfType<UPCGTextureSamplerSettings>(SourceSettings);
			SourceSettings->SetTexture(Texture);
			SourceSettings->bSynchronousLoad = true;
			SourceSettings->bUseAbsoluteTransform = true;
			SourceSettings->Transform = SourceTransform;
		}

		FlushRenderingCommands();
	}
	else
	{
		UPCGCustomHLSLSettings* SourceSettings = nullptr;
		SourceNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(SourceSettings);
		SourceSettings->SetKernelType(bArray ? EPCGKernelType::TextureArrayGenerator : EPCGKernelType::TextureGenerator);
		SourceSettings->NumElementsX = InputResolution.X;
		SourceSettings->NumElementsY = InputResolution.Y;
		SourceSettings->NumElementsZ = NumSlices;
		SourceSettings->TextureFormat = EPCGRenderTargetFormat::R8;
		SourceSettings->bOverrideTextureTransform = true;
		SourceSettings->TextureTransform = SourceTransform;
		SourceSettings->SetSourceText(bArray
			? TEXT("Out_Store(0, ElementIndex, (ElementIndex.x == 7 && ElementIndex.y == 11 && ElementIndex.z == 0) ? 1.0 : 0.0);")
			: TEXT("Out_Store(0, ElementIndex, (ElementIndex.x == 7 && ElementIndex.y == 11) ? 1.0 : 0.0);"));
	}

	UPCGDownsampleTextureSettings* DownsampleSettings = nullptr;
	UPCGNode* DownsampleNode = Runner.Graph->AddNodeOfType<UPCGDownsampleTextureSettings>(DownsampleSettings);
	FBoolProperty* SquareProperty = FindFProperty<FBoolProperty>(DownsampleSettings->GetClass(), TEXT("bPadResolutionToSquare"));
	FBoolProperty* PowerOfTwoProperty = FindFProperty<FBoolProperty>(DownsampleSettings->GetClass(), TEXT("bPadResolutionToNextPowerOfTwo"));
	FEnumProperty* ModeProperty = FindFProperty<FEnumProperty>(DownsampleSettings->GetClass(), TEXT("Mode"));
	if (SquareProperty == nullptr || PowerOfTwoProperty == nullptr || ModeProperty == nullptr)
	{
		AddError(TEXT("Could not find downsample settings properties."));
		return false;
	}

	SquareProperty->SetPropertyValue_InContainer(DownsampleSettings, bSquare);
	PowerOfTwoProperty->SetPropertyValue_InContainer(DownsampleSettings, bPowerOfTwo);
	ModeProperty->GetUnderlyingProperty()->SetIntPropertyValue(ModeProperty->ContainerPtrToValuePtr<void>(DownsampleSettings), int64(EPCGTextureDownsampleMode::Max));

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherInput = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	UPCGNode* GatherOutput = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	UPCGNode* GatherProbe = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	UPCGCustomHLSLSettings* ProbeSettings = nullptr;
	UPCGNode* ProbeNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(ProbeSettings);
	ProbeSettings->SetKernelType(EPCGKernelType::PointGenerator);
	ProbeSettings->NumElements = NumSlices;
	ProbeSettings->InputPins.Add(FPCGPinProperties(TEXT("Tex"), bArray ? FPCGDataTypeInfoTexture2DArray::AsId() : FPCGDataTypeInfoTexture2DSingleBase::AsId()));
	ProbeSettings->SetSourceText(bArray
		? TEXT("Out_SetColor(0, ElementIndex, Tex_Load(0, uint3(0, 0, ElementIndex), Tex_GetNumMips(0) - 1));")
		: TEXT("Out_SetColor(0, ElementIndex, Tex_Load(0, uint2(0, 0), Tex_GetNumMips(0) - 1));"));

	Runner.Graph->AddEdge(SourceNode, PCGPinConstants::DefaultOutputLabel, GatherInput, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(GatherInput, PCGPinConstants::DefaultOutputLabel, DownsampleNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(DownsampleNode, PCGPinConstants::DefaultOutputLabel, GatherOutput, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(DownsampleNode, PCGPinConstants::DefaultOutputLabel, ProbeNode, TEXT("Tex"));
	Runner.Graph->AddEdge(ProbeNode, PCGPinConstants::DefaultOutputLabel, GatherProbe, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherInput, GatherOutput, GatherProbe } }, OutNodeData))
	{
		return false;
	}

	if (!TestEqual(TEXT("All requested node outputs collected"), OutNodeData.Num(), 3))
	{
		return false;
	}

	for (const FPCGDataCollection& Data : OutNodeData)
	{
		if (!TestEqual(TEXT("One data item per output"), Data.TaggedData.Num(), 1))
		{
			return false;
		}
	}

	const UPCGTexture2DBaseData* Input = Cast<UPCGTexture2DBaseData>(OutNodeData[0].TaggedData[0].Data);
	const UPCGTexture2DBaseData* Output = Cast<UPCGTexture2DBaseData>(OutNodeData[1].TaggedData[0].Data);
	const UPCGBasePointData* Probe = Cast<UPCGBasePointData>(OutNodeData[2].TaggedData[0].Data);
	TestNotNull(TEXT("Input texture"), Input);
	TestNotNull(TEXT("Output texture"), Output);
	TestNotNull(TEXT("Mip probe points"), Probe);
	if (Input == nullptr || Output == nullptr || Probe == nullptr)
	{
		return false;
	}

	if (bConvertFormat && !TestTrue(TEXT("Compressed input exercised format conversion"), Input->GetFormat() != Output->GetFormat()))
	{
		return false;
	}

	if (!TestEqual(TEXT("Padded resolution"), Output->GetResolution(), ExpectedResolution)
		|| !TestEqual(TEXT("Array size"), int32(Output->GetArraySize()), NumSlices)
		|| !TestEqual(TEXT("One mip probe per slice"), Probe->GetNumPoints(), NumSlices)
		|| !TestTrue(TEXT("Texture readback completed"), WaitForReadback(Output)))
	{
		return false;
	}

	const TArray<FLinearColor>& Colors = Output->GetColorData();
	if (!TestEqual(TEXT("Readback texel count"), Colors.Num(), ExpectedResolution.X * ExpectedResolution.Y * NumSlices))
	{
		return false;
	}

	bool bPassed = true;
	const FConstPCGPointValueRanges ProbeRanges(Probe);
	for (int32 Slice = 0; Slice < NumSlices; ++Slice)
	{
		bPassed &= TestNearlyEqual(TEXT("Last mip retains edge coverage only with power-of-two padding"),
			double(ProbeRanges.ColorRange[Slice].X), bPowerOfTwo && Slice == 0 ? 1.0 : 0.0, 0.001);
		for (int32 Y = 0; Y < ExpectedResolution.Y; ++Y)
		{
			for (int32 X = 0; X < ExpectedResolution.X; ++X)
			{
				const int32 Index = (Slice * ExpectedResolution.Y + Y) * ExpectedResolution.X + X;
				const bool bSourceCoverage = bConvertFormat ? (X >= 4 && X < 8 && Y >= 8 && Y < 12) : (X == 7 && Y == 11);
				bPassed &= TestNearlyEqual(TEXT("Source texel retained and padding zeroed"), double(Colors[Index].R),
					Slice == 0 && bSourceCoverage ? 1.0 : 0.0, 0.001);
			}
		}
	}

	for (int32 Y = 0; Y < InputResolution.Y; ++Y)
	{
		for (int32 X = 0; X < InputResolution.X; ++X)
		{
			const FVector InputLocal(2.0 * (X + 0.5) / InputResolution.X - 1.0, 2.0 * (Y + 0.5) / InputResolution.Y - 1.0, 0.0);
			const FVector OutputLocal(2.0 * (X + 0.5) / ExpectedResolution.X - 1.0, 2.0 * (Y + 0.5) / ExpectedResolution.Y - 1.0, 0.0);
			bPassed &= TestTrue(TEXT("Original texel keeps its world position"),
				Input->GetTransform().TransformPosition(InputLocal).Equals(Output->GetTransform().TransformPosition(OutputLocal), 0.0001));
		}
	}

	return bPassed;
}

#endif // WITH_EDITOR
