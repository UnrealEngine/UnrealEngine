// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialBakingTests.h"
#include "MaterialBakingHelpers.h"
#include "IMaterialBakingModule.h"
#include "MaterialBakingStructures.h"
#include "Materials/MaterialBuildData.h"
#include "Tests/MaterialBakingTestAccess.h"
#include "Math/Float16Color.h"
#include "HAL/UnrealMemory.h"

namespace UE::MaterialBaking::ReadbackTests
{
	static TArray<FColor> MakeTestSDRPixels()
	{
		return { FColor(10, 20, 30, 40), FColor(50, 60, 70, 80), FColor(90, 100, 110, 120), FColor(130, 140, 150, 160) };
	}

	static TArray<FFloat16Color> MakeTestHDRPixels()
	{
		return
		{
			FFloat16Color(FLinearColor(-2.0f, 0.25f, 4.0f, 0.5f)),
			FFloat16Color(FLinearColor(2.0f, 0.5f, 0.25f, 1.0f)),
			FFloat16Color(FLinearColor(0.0f, 0.75f, 8.0f, 0.25f)),
			FFloat16Color(FLinearColor(1.0f, 0.0f, -1.0f, 0.75f))
		};
	}

	template <typename PixelType>
	static void TestArrayReadback(UMaterialBakingMTFTestBase& Test, const TArray<PixelType>& Expected)
	{
		for (const bool bReportedSuccess : { false, true })
		{
			for (const int32 ReturnedPixels : { 0, 3, 4, 5 })
			{
				TArray<PixelType> Pixels = Expected;
				bool bReadCalled = false;
				const bool bSucceeded = FMaterialBakingTestAccess::TryReadPixels(FIntPoint(2, 2), Pixels,
					[&Expected, &bReadCalled, bReportedSuccess, ReturnedPixels](TArray<PixelType>& OutPixels)
					{
						bReadCalled = true;
						OutPixels = Expected;
						OutPixels.SetNum(ReturnedPixels);
						return bReportedSuccess;
					});
				const bool bExpectedSuccess = bReportedSuccess && ReturnedPixels == 4;
				Test.TestTrue(TEXT("Readback invokes its reader"), bReadCalled);
				Test.TestEqual(TEXT("Readback requires success and the exact pixel count"), bSucceeded, bExpectedSuccess);
				if (bExpectedSuccess)
				{
					Test.TestTrue(TEXT("Successful readback preserves every source pixel"), Pixels == Expected);
				}
				else
				{
					Test.TestTrue(TEXT("Failed or incomplete readback discards all pixels"), Pixels.IsEmpty());
				}
			}
		}

		const int32 MaxSize = IMaterialBakingModule::GetMaxBakeTextureSize();
		const TArray<FIntPoint> InvalidSizes = { FIntPoint(0, 1), FIntPoint(1, 0), FIntPoint(-1, 1), FIntPoint(1, -1), FIntPoint(MaxSize + 1, 1), FIntPoint(1, MaxSize + 1) };
		for (const FIntPoint& Size : InvalidSizes)
		{
			TArray<PixelType> Pixels = Expected;
			bool bReadCalled = false;
			Test.TestFalse(TEXT("Invalid dimensions reject readback"), FMaterialBakingTestAccess::TryReadPixels(Size, Pixels, [&bReadCalled](TArray<PixelType>& OutPixels)
			{
				bReadCalled = true;
				return true;
			}));
			Test.TestFalse(TEXT("Invalid dimensions do not call the reader"), bReadCalled);
			Test.TestTrue(TEXT("Invalid dimensions discard stale data"), Pixels.IsEmpty());
		}
	}

	template <typename PixelType>
	static void TestMappedReadback(UMaterialBakingMTFTestBase& Test, const TArray<PixelType>& Expected)
	{
		const PixelType Padding = Expected[0];
		const TArray<PixelType> Padded = { Expected[0], Expected[1], Padding, Expected[2], Expected[3], Padding, Padding, Padding, Padding };
		struct FMappingCase
		{
			int32 RowPitch;
			int32 Height;
			bool bHasData;
			bool bExpectedSuccess;
		};
		const TArray<FMappingCase> Cases =
		{
			{ 3, 2, true, true },
			{ 3, 3, true, true },
			{ 1, 2, true, false },
			{ 0, 2, true, false },
			{ -1, 2, true, false },
			{ 3, 1, true, false },
			{ 3, 0, true, false },
			{ 3, -1, true, false },
			{ 3, 2, false, false }
		};
		for (const FMappingCase& Mapping : Cases)
		{
			TArray<PixelType> Pixels = { Padding };
			bool bCopyCalled = false;
			const bool bSucceeded = FMaterialBakingTestAccess::TryCopyMappedPixels(FIntPoint(2, 2), Mapping.bHasData ? Padded.GetData() : nullptr, Mapping.RowPitch, Mapping.Height,
				[&Padded, &Pixels, &bCopyCalled]()
				{
					bCopyCalled = true;
					Pixels.SetNum(4);
					for (int32 Y = 0; Y < 2; ++Y)
					{
						FMemory::Memcpy(Pixels.GetData() + Y * 2, Padded.GetData() + Y * 3, 2 * sizeof(PixelType));
					}
				});
			Test.TestEqual(TEXT("Mapped dimensions gate the copy"), bSucceeded, Mapping.bExpectedSuccess);
			Test.TestEqual(TEXT("Invalid mappings never enter the decoder"), bCopyCalled, Mapping.bExpectedSuccess);
			if (Mapping.bExpectedSuccess)
			{
				Test.TestTrue(TEXT("Padded rows preserve source pixels and exclude padding"), Pixels == Expected);
			}
			else
			{
				Test.TestTrue(TEXT("Invalid mappings leave destination data untouched"), Pixels.Num() == 1 && Pixels[0] == Padding);
			}
		}

		bool bCopyCalled = false;
		Test.TestFalse(TEXT("Invalid image dimensions reject mapped data"), FMaterialBakingTestAccess::TryCopyMappedPixels(FIntPoint(0, 2), Padded.GetData(), 3, 2, [&bCopyCalled]()
		{
			bCopyCalled = true;
		}));
		Test.TestFalse(TEXT("Invalid image dimensions never enter the decoder"), bCopyCalled);
	}
}

void UMaterialBakingReadbackArrayTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::MaterialBaking::ReadbackTests;
	const int32 MaxSize = IMaterialBakingModule::GetMaxBakeTextureSize();
	TestTrue(TEXT("One-pixel dimensions are valid"), FMaterialBakingTestAccess::IsSizeValid(FIntPoint(1, 1)));
	TestTrue(TEXT("Maximum width is valid without allocating pixels"), FMaterialBakingTestAccess::IsSizeValid(FIntPoint(MaxSize, 1)));
	TestTrue(TEXT("Maximum height is valid without allocating pixels"), FMaterialBakingTestAccess::IsSizeValid(FIntPoint(1, MaxSize)));
	TestTrue(TEXT("Maximum square is valid without allocating pixels"), FMaterialBakingTestAccess::IsSizeValid(FIntPoint(MaxSize, MaxSize)));
	TestArrayReadback(*this, MakeTestSDRPixels());
	TestArrayReadback(*this, MakeTestHDRPixels());
	return;
}

void UMaterialBakingReadbackMappingTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::MaterialBaking::ReadbackTests;
	TestMappedReadback(*this, MakeTestSDRPixels());
	TestMappedReadback(*this, MakeTestHDRPixels());
	return;
}

void UMaterialBakingFloatShrinkingTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	const FFloat16Color Background(FLinearColor(1.0f, 0.0f, 1.0f, 1.0f));
	const FFloat16Color Constant(FLinearColor(4.0f, 2.0f, 3.0f, 0.5f));
	TArray<FFloat16Color> ConstantPixels = { Background, Constant, Constant, Background };
	int32 Width = 2;
	int32 Height = 2;
	FMaterialBakingHelpers::PerformShrinking(ConstantPixels, Width, Height, Background);
	TestEqual(TEXT("Constant image width shrinks"), Width, 1);
	TestEqual(TEXT("Constant image height shrinks"), Height, 1);
	TestEqual(TEXT("Constant image retains one sample"), ConstantPixels.Num(), 1);
	if (ConstantPixels.Num() == 1)
	{
		TestTrue(TEXT("Shrinking excludes background and preserves HDR channels and alpha exactly"), ConstantPixels[0] == Constant);
	}

	TArray<FFloat16Color> EmptyCoverage = { Background, Background, Background, Background };
	Width = 2;
	Height = 2;
	FMaterialBakingHelpers::PerformShrinking(EmptyCoverage, Width, Height, Background);
	TestEqual(TEXT("All-background width shrinks"), Width, 1);
	TestEqual(TEXT("All-background height shrinks"), Height, 1);
	TestEqual(TEXT("All-background image retains one sample"), EmptyCoverage.Num(), 1);
	if (EmptyCoverage.Num() == 1)
	{
		TestTrue(TEXT("All-background reduction retains the sentinel"), EmptyCoverage[0] == Background);
	}

	const FFloat16Color Lower(FLinearColor(0.5f, 0.5f, 0.5f, 1.0f));
	FFloat16Color Higher = Lower;
	++Higher.R.Encoded;
	TestEqual(TEXT("Adjacent half sample has the independently expected numeric value"), Higher.R.GetFloat(), 0.50048828125f);
	TestTrue(TEXT("Lower sample quantizes to the expected SDR value"), Lower.GetFloats().ToFColor(false) == FColor(128, 128, 128, 255));
	TestTrue(TEXT("Distinct half sample quantizes to that same SDR value"), Higher.GetFloats().ToFColor(false) == FColor(128, 128, 128, 255));
	const TArray<FFloat16Color> Original = { Background, Lower, Higher, Background };
	TArray<FFloat16Color> VaryingPixels = Original;
	Width = 2;
	Height = 2;
	FMaterialBakingHelpers::PerformShrinking(VaryingPixels, Width, Height, Background);
	TestEqual(TEXT("Sub-byte variation retains image width"), Width, 2);
	TestEqual(TEXT("Sub-byte variation retains image height"), Height, 2);
	TestTrue(TEXT("Sub-byte variation retains all original samples exactly"), VaryingPixels == Original);

	FFloat16Color DifferentAlpha = Lower;
	DifferentAlpha.A = 0.5f;
	const TArray<FFloat16Color> AlphaOriginal = { Lower, DifferentAlpha };
	TArray<FFloat16Color> AlphaPixels = AlphaOriginal;
	Width = 2;
	Height = 1;
	FMaterialBakingHelpers::PerformShrinking(AlphaPixels, Width, Height, Background);
	TestEqual(TEXT("Alpha variation prevents shrinking"), Width, 2);
	TestEqual(TEXT("Alpha variation preserves height"), Height, 1);
	TestTrue(TEXT("Alpha variation preserves both samples"), AlphaPixels == AlphaOriginal);
	return;
}

void UMaterialBakingBorderSmearingTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	const FFloat16Color Background(FLinearColor(1.0f, 0.0f, 1.0f, 1.0f));
	const FFloat16Color Left(FLinearColor(-2.0f, 0.5f, 2.0f, 0.25f));
	const FFloat16Color Right(FLinearColor(4.0f, 1.5f, 4.0f, 0.75f));
	const FFloat16Color Mean(FLinearColor(1.0f, 1.0f, 3.0f, 0.5f));
	TArray<FFloat16Color> Pixels = { Left, Background, Right };
	FMaterialBakingHelpers::PerformUVBorderSmear(Pixels, 3, 1, -1, Background);
	const TArray<FFloat16Color> Expected = { Left, Mean, Right };
	TestTrue(TEXT("Float smear averages all four channels without clipping and preserves rendered samples exactly"), Pixels == Expected);

	TArray<FFloat16Color> WideGap = { Left, Background, Background, Background, Right };
	FMaterialBakingHelpers::PerformUVBorderSmear(WideGap, 5, 1, -1, Background);
	const TArray<FFloat16Color> ExpectedWideGap = { Left, Left, Mean, Right, Right };
	TestTrue(TEXT("Smearing propagates through multiple background layers without changing existing samples"), WideGap == ExpectedWideGap);

	TArray<FColor> SDRPixels = { FColor(0, 0, 0, 255), FColor::Magenta, FColor(3, 5, 7, 255) };
	FMaterialBakingHelpers::PerformUVBorderSmear(SDRPixels, 3, 1);
	const TArray<FColor> ExpectedSDR = { FColor(0, 0, 0, 255), FColor(1, 2, 3, 255), FColor(3, 5, 7, 255) };
	TestTrue(TEXT("SDR smearing retains integer division rather than rounding float averages"), SDRPixels == ExpectedSDR);

	TArray<FFloat16Color> ConstantPixels = { Background, Left, Left, Background };
	int32 Width = 2;
	int32 Height = 2;
	FMaterialBakingHelpers::PerformUVBorderSmearAndShrink(ConstantPixels, Width, Height, Background);
	TestEqual(TEXT("Combined processing reduces constant image width"), Width, 1);
	TestEqual(TEXT("Combined processing reduces constant image height"), Height, 1);
	TestEqual(TEXT("Combined processing retains one sample"), ConstantPixels.Num(), 1);
	if (ConstantPixels.Num() == 1)
	{
		TestTrue(TEXT("Combined processing preserves the exact constant"), ConstantPixels[0] == Left);
	}
	return;
}

void UMaterialBakingHDRFloatSmearSentinelCollisionTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	const FFloat16Color Left(FLinearColor(0.0f, 0.0f, 1.0f, 1.0f));
	const FFloat16Color Background(FLinearColor(1.0f, 0.0f, 1.0f, 1.0f));
	const FFloat16Color Right(FLinearColor(2.0f, 0.0f, 1.0f, 1.0f));
	TArray<FFloat16Color> Pixels = { Left, Background, Right };
	FMaterialBakingHelpers::PerformUVBorderSmear(Pixels, 3, 1, -1, Background);
	const TArray<FFloat16Color> Expected = { Left, FFloat16Color(FLinearColor::Black), Right };
	TestTrue(TEXT("Sentinel collision terminates with the documented black fallback and unchanged rendered samples"), Pixels == Expected);
	return;
}

#if WITH_EDITORONLY_DATA

#include "AssetCompilingManager.h"
#include "IMaterialBakingModule.h"
#include "Materials/Material.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "MaterialBakingStructures.h"
#include "MaterialBakingTestMesh.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::MaterialBaking::Tests
{
	static constexpr int32 TestTextureSize = 32;
	static constexpr EMaterialProperty TestProperties[] =
	{
		MP_BaseColor,
		MP_Roughness,
		MP_Normal,
		MP_EmissiveColor,
	};

	static UMaterial* NewLegacyTestMaterial(bool bGradient)
	{
		UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_MaterialBakingLegacyTest")), RF_Transient);
		Material->SetShadingModel(MSM_DefaultLit);

		if (bGradient)
		{
			UMaterialExpressionTextureCoordinate* UV = NewObject<UMaterialExpressionTextureCoordinate>(Material);
			UV->CoordinateIndex = 1;
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(UV);
			Material->GetEditorOnlyData()->BaseColor.Connect(0, UV);
			Material->GetEditorOnlyData()->Roughness.Connect(0, UV);
		}
		else
		{
			UMaterialExpressionConstant3Vector* BaseColor = NewObject<UMaterialExpressionConstant3Vector>(Material);
			BaseColor->Constant = FLinearColor(0.25f, 0.5f, 0.75f, 1.0f);
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(BaseColor);
			Material->GetEditorOnlyData()->BaseColor.Connect(0, BaseColor);

			UMaterialExpressionConstant* Roughness = NewObject<UMaterialExpressionConstant>(Material);
			Roughness->R = 0.4f;
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Roughness);
			Material->GetEditorOnlyData()->Roughness.Connect(0, Roughness);
		}

		UMaterialExpressionConstant3Vector* Normal = NewObject<UMaterialExpressionConstant3Vector>(Material);
		Normal->Constant = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);
		Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Normal);
		Material->GetEditorOnlyData()->Normal.Connect(0, Normal);

		UMaterialExpressionConstant3Vector* Emissive = NewObject<UMaterialExpressionConstant3Vector>(Material);
		Emissive->Constant = bGradient ? FLinearColor(2.0f, 1.5f, 3.0f, 1.0f) : FLinearColor(0.2f, 0.3f, 0.4f, 1.0f);
		Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Emissive);
		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Emissive);

		Material->PostEditChange();
		FAssetCompilingManager::Get().FinishAllCompilation();
		return Material;
	}

	static bool IsTestPixel(const FColor& Pixel, const FColor& Expected, uint8 Tolerance)
	{
		return FMath::Abs(int32(Pixel.R) - int32(Expected.R)) <= Tolerance
			&& FMath::Abs(int32(Pixel.G) - int32(Expected.G)) <= Tolerance
			&& FMath::Abs(int32(Pixel.B) - int32(Expected.B)) <= Tolerance
			&& FMath::Abs(int32(Pixel.A) - int32(Expected.A)) <= Tolerance;
	}

	static bool CheckOutputAnalytically(UMaterialBakingMTFTestBase& Test, const FString& CaseId, const FBakeOutput& Output, bool bGradient, bool bExpectBackground)
	{
		bool bSuccess = true;
		for (EMaterialProperty Property : TestProperties)
		{
			const TArray<FColor>* Pixels = Output.PropertyData.Find(Property);
			const FIntPoint* Size = Output.PropertySizes.Find(Property);
			const bool* bLinear = Output.PropertyIsLinearColor.Find(Property);
			const FString PropertyLabel = FString::Printf(TEXT("%s: %s"), *CaseId, *UEnum::GetValueAsString(Property));
			bSuccess &= Test.TestNotNull(*(PropertyLabel + TEXT(" has 8-bit pixels")), Pixels);
			bSuccess &= Test.TestNotNull(*(PropertyLabel + TEXT(" has dimensions")), Size);
			bSuccess &= Test.TestNotNull(*(PropertyLabel + TEXT(" has encoding metadata")), bLinear);
			if (!Pixels || !Size || !bLinear)
			{
				continue;
			}

			bSuccess &= Test.TestTrue(*(PropertyLabel + TEXT(" has non-empty output")), !Pixels->IsEmpty() && Size->X > 0 && Size->Y > 0);
			bSuccess &= Test.TestEqual(*(PropertyLabel + TEXT(" pixel count matches dimensions")), Pixels->Num(), Size->X * Size->Y);
		}

		const TArray<FColor>* BaseColor = Output.PropertyData.Find(MP_BaseColor);
		const bool* bBaseColorLinear = Output.PropertyIsLinearColor.Find(MP_BaseColor);
		if (BaseColor && bBaseColorLinear && !BaseColor->IsEmpty())
		{
			const FColor Background = FColor::Magenta;
			if (bExpectBackground)
			{
				const bool bFoundBackground = BaseColor->ContainsByPredicate([Background](const FColor& Pixel)
				{
					return Pixel == Background;
				});
				bSuccess &= Test.TestTrue(*(CaseId + TEXT(": UV1 gutter retains measured magenta background without smear/shrink")), bFoundBackground);
			}

			if (bGradient)
			{
				TSet<uint32> DistinctColors;
				for (const FColor& Pixel : *BaseColor)
				{
					if (Pixel != Background)
					{
						DistinctColors.Add((uint32(Pixel.R) << 24) | (uint32(Pixel.G) << 16) | (uint32(Pixel.B) << 8) | Pixel.A);
					}
				}
				bSuccess &= Test.TestTrue(*(CaseId + TEXT(": UV1 material gradient produces varying baked colors")), DistinctColors.Num() > 1);
			}
			else
			{
				const FColor Expected = FLinearColor(0.25f, 0.5f, 0.75f, 1.0f).ToFColor(!*bBaseColorLinear);
				const bool bFoundExpected = BaseColor->ContainsByPredicate([Expected](const FColor& Pixel)
				{
					return IsTestPixel(Pixel, Expected, 4);
				});
				bSuccess &= Test.TestTrue(*(CaseId + TEXT(": constant base color is present")), bFoundExpected);
			}
		}

		return bSuccess;
	}
}

void UMaterialBakingLegacyOutputTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::MaterialBaking::Tests;

	FMaterialBakingTestMesh TestMesh;
	const TStrongObjectPtr<UMaterial> ConstantMaterial(NewLegacyTestMaterial(false));
	const TStrongObjectPtr<UMaterial> GradientMaterial(NewLegacyTestMaterial(true));

	FMeshData& MeshSettings = TestMesh.MeshData;

	FMaterialData SingleMaterialData;
	SingleMaterialData.Material = ConstantMaterial.Get();
	FMaterialData MultiMaterialData;
	MultiMaterialData.Material = GradientMaterial.Get();
	for (EMaterialProperty Property : TestProperties)
	{
		SingleMaterialData.PropertySizes.Add(Property, FIntPoint(TestTextureSize, TestTextureSize));
		MultiMaterialData.PropertySizes.Add(Property, FIntPoint(TestTextureSize, TestTextureSize));
	}
	SingleMaterialData.BackgroundColor = FColor::Magenta;
	MultiMaterialData.BackgroundColor = FColor::Magenta;

	IMaterialBakingModule& MaterialBaking = FModuleManager::LoadModuleChecked<IMaterialBakingModule>(TEXT("MaterialBaking"));
	MaterialBaking.SetLinearBake(true);
	MaterialBaking.SetEmissiveHDR(false);

	for (int32 FlagMask = 0; FlagMask < 4; ++FlagMask)
	{
		const bool bBorderSmear = (FlagMask & 1) != 0;
		const bool bShrinking = (FlagMask & 2) != 0;
		SingleMaterialData.bPerformBorderSmear = bBorderSmear;
		SingleMaterialData.bPerformShrinking = bShrinking;
		MultiMaterialData.bPerformBorderSmear = bBorderSmear;
		MultiMaterialData.bPerformShrinking = bShrinking;

		const FString FlagSuffix = FString::Printf(TEXT("-Smear%d-Shrink%d"), int32(bBorderSmear), int32(bShrinking));
		const FString SingleCaseId = TEXT("Single-Constant") + FlagSuffix;
		FBakeOutput SingleOutput;
		TArray<FMaterialData*> SingleSettings = { &SingleMaterialData };
		TArray<FMeshData*> SingleMeshes = { &MeshSettings };
		MaterialBaking.BakeMaterials(SingleSettings, SingleMeshes, SingleOutput);
		const bool bExpectBackground = !bBorderSmear && !bShrinking;
		CheckOutputAnalytically(*this, SingleCaseId, SingleOutput, false, bExpectBackground);

		const FString MultiCaseId = TEXT("Multi-UVGradient") + FlagSuffix;
		TArray<FBakeOutput> MultiOutputs;
		TArray<FMaterialData*> MultiSettings = { &MultiMaterialData };
		TArray<FMeshData*> MultiMeshes = { &MeshSettings };
		MaterialBaking.BakeMaterials(MultiSettings, MultiMeshes, MultiOutputs);
		if (TestEqual(*(MultiCaseId + TEXT(": one result per input material")), MultiOutputs.Num(), 1))
		{
			CheckOutputAnalytically(*this, MultiCaseId, MultiOutputs[0], true, bExpectBackground);
		}
	}

	MaterialBaking.SetEmissiveHDR(true);
	SingleMaterialData.bPerformBorderSmear = false;
	SingleMaterialData.bPerformShrinking = false;
	MultiMaterialData.bPerformBorderSmear = false;
	MultiMaterialData.bPerformShrinking = false;
	FBakeOutput SingleHDROutput;
	MaterialBaking.BakeMaterials({ &SingleMaterialData }, { &MeshSettings }, SingleHDROutput);
	CheckOutputAnalytically(*this, TEXT("Single-RawHDR"), SingleHDROutput, false, true);
	TestEqual(TEXT("Single raw HDR includes emissive"), SingleHDROutput.HDRPropertyData.Num(), 1);
	const TArray<FFloat16Color>* SingleHDR = SingleHDROutput.HDRPropertyData.Find(MP_EmissiveColor);
	if (TestNotNull(TEXT("Single raw HDR emissive samples"), SingleHDR))
	{
		TestEqual(TEXT("Single raw HDR sample count"), SingleHDR->Num(), TestTextureSize * TestTextureSize);
	}

	TArray<FBakeOutput> MultiHDROutputs;
	MaterialBaking.BakeMaterials({ &MultiMaterialData }, { &MeshSettings }, MultiHDROutputs);
	if (TestEqual(TEXT("Multi raw HDR output count"), MultiHDROutputs.Num(), 1))
	{
		CheckOutputAnalytically(*this, TEXT("Multi-RawHDR"), MultiHDROutputs[0], true, true);
		TestEqual(TEXT("Multi raw HDR includes emissive"), MultiHDROutputs[0].HDRPropertyData.Num(), 1);
		TestTrue(TEXT("HDR emissive normalization scale remains near the material's maximum channel"), FMath::IsNearlyEqual(MultiHDROutputs[0].EmissiveScale, 3.0f, 0.01f));
	}
	MaterialBaking.SetEmissiveHDR(false);

	return;
}

#else

void UMaterialBakingLegacyOutputTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	MarkSkipped(TEXT("Material baking rendering tests require editor-only material data."));
}

#endif // WITH_EDITORONLY_DATA
