// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialBakingHDRTests.h"

#if WITH_EDITORONLY_DATA

#include "Materials/MaterialBuildData.h"
#include "Tests/MaterialBakingTestAccess.h"
#include "AssetCompilingManager.h"
#include "IMaterialBakingModule.h"
#include "Materials/Material.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "MaterialBakingStructures.h"
#include "MaterialBakingTestMesh.h"
#include "MeshDescription.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "RHI.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::MaterialBaking::HDRTests
{
	// Odd widths exercise padded staging rows on RHIs with aligned readback pitches.
	static constexpr int32 TextureSize = 31;
	// Two half-float steps in the gradient's [0.5, 0.75] range, with room for float32 arithmetic.
	static constexpr float GradientTolerance = 0.001f;
	static const FMaterialPropertyEx BaseColorEx(MP_BaseColor);
	static const FMaterialPropertyEx RoughnessEx(MP_Roughness);
	static const FMaterialPropertyEx EmissiveEx(MP_EmissiveColor);

	static UMaterial* NewHDRTestMaterial(bool bUseRoughnessGradient, bool bUseEmissiveGradient = false, FLinearColor EmissiveColor = FLinearColor(4.0f, 2.0f, 3.0f, 1.0f))
	{
		UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_MaterialBakingHDRTest")), RF_Transient);
		Material->SetShadingModel(MSM_DefaultLit);

		UMaterialExpressionConstant3Vector* BaseColor = NewObject<UMaterialExpressionConstant3Vector>(Material);
		BaseColor->Constant = FLinearColor(0.5f, 0.5f, 0.5f, 1.0f);
		Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(BaseColor);
		Material->GetEditorOnlyData()->BaseColor.Connect(0, BaseColor);

		if (bUseRoughnessGradient)
		{
			UMaterialExpressionTextureCoordinate* UV = NewObject<UMaterialExpressionTextureCoordinate>(Material);
			UV->CoordinateIndex = 1;
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(UV);

			UMaterialExpressionConstant* GradientScale = NewObject<UMaterialExpressionConstant>(Material);
			GradientScale->R = 0.25f;
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(GradientScale);

			UMaterialExpressionMultiply* Gradient = NewObject<UMaterialExpressionMultiply>(Material);
			Gradient->A.Connect(0, UV);
			Gradient->B.Connect(0, GradientScale);
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Gradient);

			UMaterialExpressionConstant* RoughnessBase = NewObject<UMaterialExpressionConstant>(Material);
			RoughnessBase->R = 0.5f;
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(RoughnessBase);

			UMaterialExpressionAdd* Roughness = NewObject<UMaterialExpressionAdd>(Material);
			Roughness->A.Connect(0, RoughnessBase);
			Roughness->B.Connect(0, Gradient);
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Roughness);
			Material->GetEditorOnlyData()->Roughness.Connect(0, Roughness);
		}
		else
		{
			UMaterialExpressionConstant* Roughness = NewObject<UMaterialExpressionConstant>(Material);
			Roughness->R = 0.5f;
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Roughness);
			Material->GetEditorOnlyData()->Roughness.Connect(0, Roughness);
		}

		UMaterialExpressionConstant3Vector* Emissive = NewObject<UMaterialExpressionConstant3Vector>(Material);
		Emissive->Constant = EmissiveColor;
		Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Emissive);
		if (bUseEmissiveGradient)
		{
			UMaterialExpressionTextureCoordinate* UV = NewObject<UMaterialExpressionTextureCoordinate>(Material);
			UV->CoordinateIndex = 1;
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(UV);

			UMaterialExpressionConstant* GradientScale = NewObject<UMaterialExpressionConstant>(Material);
			GradientScale->R = 0.25f;
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(GradientScale);

			UMaterialExpressionMultiply* Gradient = NewObject<UMaterialExpressionMultiply>(Material);
			Gradient->A.Connect(0, UV);
			Gradient->B.Connect(0, GradientScale);
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Gradient);

			UMaterialExpressionConstant* EmissiveBase = NewObject<UMaterialExpressionConstant>(Material);
			EmissiveBase->R = 0.5f;
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(EmissiveBase);

			UMaterialExpressionAdd* EmissiveGradient = NewObject<UMaterialExpressionAdd>(Material);
			EmissiveGradient->A.Connect(0, EmissiveBase);
			EmissiveGradient->B.Connect(0, Gradient);
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(EmissiveGradient);
			Material->GetEditorOnlyData()->EmissiveColor.Connect(0, EmissiveGradient);
		}
		else
		{
			Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Emissive);
		}

		UMaterialExpressionConstant3Vector* Normal = NewObject<UMaterialExpressionConstant3Vector>(Material);
		Normal->Constant = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);
		Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Normal);
		Material->GetEditorOnlyData()->Normal.Connect(0, Normal);

		Material->PostEditChange();
		FAssetCompilingManager::Get().FinishAllCompilation();
		return Material;
	}

	static void AddProperty(FMaterialData& Settings, EMaterialProperty Property, EMaterialBakeOutputMode OutputMode)
	{
		Settings.PropertySizes.Add(Property, FIntPoint(TextureSize, TextureSize));
		Settings.PerPropertyOutputMode.Add(Property, OutputMode);
	}

	static void AddProperty(FMaterialDataEx& Settings, const FMaterialPropertyEx& Property, EMaterialBakeOutputMode OutputMode)
	{
		Settings.PropertySizes.Add(Property, FIntPoint(TextureSize, TextureSize));
		Settings.PerPropertyOutputMode.Add(Property, OutputMode);
	}

	static void AddStandardProperties(FMaterialData& Settings, UMaterial* Material)
	{
		Settings.Material = Material;
		AddProperty(Settings, MP_BaseColor, EMaterialBakeOutputMode::RawHDRAndSDR);
		AddProperty(Settings, MP_Roughness, EMaterialBakeOutputMode::SDR);
		AddProperty(Settings, MP_EmissiveColor, EMaterialBakeOutputMode::RawHDRAndSDR);
		Settings.BackgroundColor = FColor(17, 33, 65, 255);
		Settings.bPerformBorderSmear = false;
		Settings.bPerformShrinking = false;
	}

	static void AddStandardProperties(FMaterialDataEx& Settings, UMaterial* Material)
	{
		Settings.Material = Material;
		AddProperty(Settings, BaseColorEx, EMaterialBakeOutputMode::RawHDRAndSDR);
		AddProperty(Settings, RoughnessEx, EMaterialBakeOutputMode::SDR);
		AddProperty(Settings, EmissiveEx, EMaterialBakeOutputMode::RawHDRAndSDR);
		Settings.BackgroundColor = FColor(17, 33, 65, 255);
		Settings.bPerformBorderSmear = false;
		Settings.bPerformShrinking = false;
	}

	static void SetLinearModeTestProperties(FMaterialData& Settings, UMaterial* Material, EMaterialBakeLinearMode LinearMode)
	{
		Settings.Material = Material;
		AddProperty(Settings, MP_BaseColor, EMaterialBakeOutputMode::RawHDRAndSDR);
		AddProperty(Settings, MP_Roughness, EMaterialBakeOutputMode::SDR);
		Settings.LinearBakeMode = LinearMode;
		Settings.BackgroundColor = FColor(17, 33, 65, 255);
		Settings.bPerformBorderSmear = false;
		Settings.bPerformShrinking = false;
	}

	static void SetLinearModeTestProperties(FMaterialDataEx& Settings, UMaterial* Material, EMaterialBakeLinearMode LinearMode)
	{
		Settings.Material = Material;
		AddProperty(Settings, BaseColorEx, EMaterialBakeOutputMode::RawHDRAndSDR);
		AddProperty(Settings, RoughnessEx, EMaterialBakeOutputMode::SDR);
		Settings.LinearBakeMode = LinearMode;
		Settings.BackgroundColor = FColor(17, 33, 65, 255);
		Settings.bPerformBorderSmear = false;
		Settings.bPerformShrinking = false;
	}

	static bool HasNearLinearColor(const TArray<FFloat16Color>& Pixels, const FLinearColor& Expected, float Tolerance)
	{
		return Pixels.ContainsByPredicate([Expected, Tolerance](const FFloat16Color& Pixel)
		{
			return FMath::Abs(Pixel.R.GetFloat() - Expected.R) <= Tolerance
				&& FMath::Abs(Pixel.G.GetFloat() - Expected.G) <= Tolerance
				&& FMath::Abs(Pixel.B.GetFloat() - Expected.B) <= Tolerance;
		});
	}

	static bool HasEncodedColorNear(const TArray<FColor>& Pixels, const FColor& Expected, uint8 Tolerance)
	{
		return Pixels.ContainsByPredicate([Expected, Tolerance](const FColor& Pixel)
		{
			return FMath::Abs(int32(Pixel.R) - int32(Expected.R)) <= Tolerance
				&& FMath::Abs(int32(Pixel.G) - int32(Expected.G)) <= Tolerance
				&& FMath::Abs(int32(Pixel.B) - int32(Expected.B)) <= Tolerance;
		});
	}

	template <typename TOutput, typename TProperty>
	static void CheckLinearModeTestOutput(UMaterialBakingMTFTestBase& Test, const FString& Label, const TOutput& Output, const TProperty& BaseColorProperty, const TProperty& RoughnessProperty, bool bExpectLinearRoughness)
	{
		const bool* bBaseColorLinear = Output.PropertyIsLinearColor.Find(BaseColorProperty);
		const bool* bRoughnessLinear = Output.PropertyIsLinearColor.Find(RoughnessProperty);
		Test.TestNotNull(*(Label + TEXT(" has base-color SDR encoding metadata")), bBaseColorLinear);
		Test.TestNotNull(*(Label + TEXT(" has roughness SDR encoding metadata")), bRoughnessLinear);
		if (bBaseColorLinear)
		{
			Test.TestFalse(*(Label + TEXT(" keeps base color sRGB under every policy")), *bBaseColorLinear);
		}
		if (bRoughnessLinear)
		{
			Test.TestEqual(*(Label + TEXT(" roughness metadata follows the effective policy")), *bRoughnessLinear, bExpectLinearRoughness);
		}

		const TArray<FFloat16Color>* BaseColorHDR = Output.HDRPropertyData.Find(BaseColorProperty);
		Test.TestNotNull(*(Label + TEXT(" contains linear float16 base color")), BaseColorHDR);
		if (BaseColorHDR)
		{
			Test.TestTrue(*(Label + TEXT(" float16 base color remains near linear 0.5")), HasNearLinearColor(*BaseColorHDR, FLinearColor(0.5f, 0.5f, 0.5f, 1.0f), 0.001f));
		}

		const TArray<FColor>* BaseColorSDR = Output.PropertyData.Find(BaseColorProperty);
		const TArray<FColor>* RoughnessSDR = Output.PropertyData.Find(RoughnessProperty);
		Test.TestNotNull(*(Label + TEXT(" contains base-color SDR samples")), BaseColorSDR);
		Test.TestNotNull(*(Label + TEXT(" contains roughness SDR samples")), RoughnessSDR);
		if (BaseColorSDR)
		{
			Test.TestTrue(*(Label + TEXT(" base-color SDR remains sRGB near 188")), HasEncodedColorNear(*BaseColorSDR, FColor(188, 188, 188, 255), 3));
		}
		if (RoughnessSDR)
		{
			const FColor ExpectedRoughness = bExpectLinearRoughness ? FColor(128, 128, 128, 255) : FColor(188, 188, 188, 255);
			Test.TestTrue(*(Label + TEXT(" roughness samples match their broad linear or sRGB encoding")), HasEncodedColorNear(*RoughnessSDR, ExpectedRoughness, 4));
		}
	}

	static bool IsExpectedHDRBackground(const FFloat16Color& Pixel, const FColor& Background)
	{
		return Pixel == FFloat16Color(Background.ReinterpretAsLinear());
	}

	static bool AreRenderedPixelsNear(const TArray<FFloat16Color>& Before, const TArray<FFloat16Color>& After, const FColor& Background)
	{
		if (Before.Num() != After.Num())
		{
			return false;
		}
		bool bHasRenderedPixels = false;
		for (int32 Index = 0; Index < Before.Num(); ++Index)
		{
			if (!IsExpectedHDRBackground(Before[Index], Background))
			{
				bHasRenderedPixels = true;
				const FLinearColor BeforeColor = Before[Index].GetFloats();
				const FLinearColor AfterColor = After[Index].GetFloats();
				if (FMath::Abs(BeforeColor.R - AfterColor.R) > GradientTolerance
					|| FMath::Abs(BeforeColor.G - AfterColor.G) > GradientTolerance
					|| FMath::Abs(BeforeColor.B - AfterColor.B) > GradientTolerance
					|| FMath::Abs(BeforeColor.A - AfterColor.A) > GradientTolerance
					|| !FMath::IsFinite(AfterColor.R) || !FMath::IsFinite(AfterColor.G)
					|| !FMath::IsFinite(AfterColor.B) || !FMath::IsFinite(AfterColor.A)
					|| !FMath::IsFinite(BeforeColor.R) || !FMath::IsFinite(BeforeColor.G)
					|| !FMath::IsFinite(BeforeColor.B) || !FMath::IsFinite(BeforeColor.A))
				{
					return false;
				}
			}
		}
		return bHasRenderedPixels;
	}

	static void CheckGradientSamples(UMaterialBakingMTFTestBase& Test, const FString& Label, const TArray<FFloat16Color>& HDRPixels, const TArray<FColor>& SDRPixels, const FColor& Background)
	{
		if (!Test.TestEqual(*(Label + TEXT(" representation pixel counts match")), HDRPixels.Num(), SDRPixels.Num()))
		{
			return;
		}
		bool bHasSamples = false;
		bool bHasFiniteSamples = true;
		bool bHasBoundedSamples = true;
		bool bHasMatchingChannels = true;
		bool bHasConsistentSDR = true;
		float Minimum = MAX_flt;
		float Maximum = -MAX_flt;
		for (int32 Index = 0; Index < HDRPixels.Num(); ++Index)
		{
			if (IsExpectedHDRBackground(HDRPixels[Index], Background))
			{
				continue;
			}
			bHasSamples = true;
			const FLinearColor Color = HDRPixels[Index].GetFloats();
			bHasFiniteSamples &= FMath::IsFinite(Color.R)
				&& FMath::IsFinite(Color.G)
				&& FMath::IsFinite(Color.B)
				&& FMath::IsFinite(Color.A);
			bHasBoundedSamples &= Color.R >= 0.5f - GradientTolerance && Color.R <= 0.75f + GradientTolerance;
			bHasMatchingChannels &= FMath::Abs(Color.R - Color.G) <= GradientTolerance
				&& FMath::Abs(Color.R - Color.B) <= GradientTolerance
				&& FMath::Abs(Color.A - 1.0f) <= GradientTolerance;
			Minimum = FMath::Min(Minimum, Color.R);
			Maximum = FMath::Max(Maximum, Color.R);
			const FColor& SDR = SDRPixels[Index];
			// Nearest UNORM8 conversion must be within half a byte of each returned HDR channel.
			bHasConsistentSDR &= FMath::Abs(float(SDR.R) - Color.R * 255.0f) <= 0.501f
				&& FMath::Abs(float(SDR.G) - Color.G * 255.0f) <= 0.501f
				&& FMath::Abs(float(SDR.B) - Color.B * 255.0f) <= 0.501f
				&& FMath::Abs(float(SDR.A) - Color.A * 255.0f) <= 0.501f;
		}
		Test.TestTrue(*(Label + TEXT(" contains rendered samples")), bHasSamples);
		Test.TestTrue(*(Label + TEXT(" all samples are finite")), bHasFiniteSamples);
		Test.TestTrue(*(Label + TEXT(" all samples stay within the material gradient bounds")), bHasBoundedSamples);
		Test.TestTrue(*(Label + TEXT(" scalar channels and opaque alpha agree")), bHasMatchingChannels);
		Test.TestTrue(*(Label + TEXT(" retains substantial gradient variation")), bHasSamples && Maximum - Minimum > 0.1f);
		Test.TestTrue(*(Label + TEXT(" SDR samples are consistent with the HDR representation")), bHasConsistentSDR);
	}

	static void CheckGradientMapping(UMaterialBakingMTFTestBase& Test, const FString& Label, const TArray<FFloat16Color>& Pixels, const FColor& Background)
	{
		bool bHasRenderedSamples = false;
		bool bMatchesMaterial = true;
		for (int32 Index = 0; Index < Pixels.Num(); ++Index)
		{
			if (!IsExpectedHDRBackground(Pixels[Index], Background))
			{
				bHasRenderedSamples = true;
				// UV1 supplies both the bake coordinates and the material's U gradient.
				const float U = (float(Index % TextureSize) + 0.5f) / float(TextureSize);
				const float Expected = 0.5f + 0.25f * U;
				bMatchesMaterial &= FMath::Abs(Pixels[Index].R.GetFloat() - Expected) <= GradientTolerance;
			}
		}
		Test.TestTrue(*(Label + TEXT(" contains samples for the analytic UV check")), bHasRenderedSamples);
		Test.TestTrue(*(Label + TEXT(" follows the material's expected UV gradient at every rendered sample")), bMatchesMaterial);
	}

	static bool CheckHDRData(UMaterialBakingMTFTestBase& Test, const FString& Label, const FBakeOutput& Output, EMaterialProperty Property, bool bExpectSDR)
	{
		const TArray<FFloat16Color>* HDRPixels = Output.HDRPropertyData.Find(Property);
		const TArray<FColor>* SDRPixels = Output.PropertyData.Find(Property);
		const FIntPoint* Size = Output.PropertySizes.Find(Property);
		bool bSuccess = Test.TestNotNull(*(Label + TEXT(" HDR samples exist")), HDRPixels);
		bSuccess &= Test.TestEqual(*(Label + TEXT(" SDR representation presence")), SDRPixels != nullptr, bExpectSDR);
		bSuccess &= Test.TestNotNull(*(Label + TEXT(" output dimensions exist")), Size);
		if (SDRPixels && Size)
		{
			bSuccess &= Test.TestEqual(*(Label + TEXT(" SDR sample count matches dimensions")), SDRPixels->Num(), Size->X * Size->Y);
		}
		if (HDRPixels && Size && !bExpectSDR)
		{
			bSuccess &= Test.TestEqual(*(Label + TEXT(" HDR-only sample count matches dimensions")), HDRPixels->Num(), Size->X * Size->Y);
		}
		return bSuccess;
	}

	static bool CheckHDRData(UMaterialBakingMTFTestBase& Test, const FString& Label, const FBakeOutputEx& Output, const FMaterialPropertyEx& Property, bool bExpectSDR)
	{
		const TArray<FFloat16Color>* HDRPixels = Output.HDRPropertyData.Find(Property);
		const TArray<FColor>* SDRPixels = Output.PropertyData.Find(Property);
		const FIntPoint* Size = Output.PropertySizes.Find(Property);
		bool bSuccess = Test.TestNotNull(*(Label + TEXT(" HDR samples exist")), HDRPixels);
		bSuccess &= Test.TestEqual(*(Label + TEXT(" SDR representation presence")), SDRPixels != nullptr, bExpectSDR);
		bSuccess &= Test.TestNotNull(*(Label + TEXT(" output dimensions exist")), Size);
		if (SDRPixels && Size)
		{
			bSuccess &= Test.TestEqual(*(Label + TEXT(" SDR sample count matches dimensions")), SDRPixels->Num(), Size->X * Size->Y);
		}
		if (HDRPixels && Size && !bExpectSDR)
		{
			bSuccess &= Test.TestEqual(*(Label + TEXT(" HDR-only sample count matches dimensions")), HDRPixels->Num(), Size->X * Size->Y);
		}
		return bSuccess;
	}

	template <typename TOutput, typename TProperty>
	static void SeedStaleOutput(TOutput& Output, const TProperty& Property)
	{
		Output.PropertyData.FindOrAdd(Property).Add(FColor(11, 22, 33, 44));
		Output.PropertySizes.Add(Property, FIntPoint(17, 19));
		Output.HDRPropertyData.FindOrAdd(Property).Add(FFloat16Color(FLinearColor(0.25f, 0.5f, 0.75f, 1.0f)));
		Output.PropertyIsLinearColor.Add(Property, true);
		Output.EmissiveScale = 37.0f;
	}

	template <typename TOutput>
	static void TestOutputIsEmpty(UMaterialBakingMTFTestBase& Test, const FString& Label, const TOutput& Output)
	{
		Test.TestTrue(*(Label + TEXT(" clears SDR data, dimensions, HDR data, and color-space metadata")),
			Output.PropertyData.IsEmpty()
			&& Output.PropertySizes.IsEmpty()
			&& Output.HDRPropertyData.IsEmpty()
			&& Output.PropertyIsLinearColor.IsEmpty());
		Test.TestEqual(*(Label + TEXT(" restores the default emissive scale")), Output.EmissiveScale, 1.0f);
	}

	template <typename TOutput>
	static void TestOutputIsUnchanged(UMaterialBakingMTFTestBase& Test, const FString& Label, const TOutput& Output, const TOutput& Expected)
	{
		Test.TestTrue(*(Label + TEXT(" preserves SDR data")), Output.PropertyData.OrderIndependentCompareEqual(Expected.PropertyData));
		Test.TestTrue(*(Label + TEXT(" preserves dimensions")), Output.PropertySizes.OrderIndependentCompareEqual(Expected.PropertySizes));
		Test.TestTrue(*(Label + TEXT(" preserves HDR data")), Output.HDRPropertyData.OrderIndependentCompareEqual(Expected.HDRPropertyData));
		Test.TestTrue(*(Label + TEXT(" preserves color-space metadata")), Output.PropertyIsLinearColor.OrderIndependentCompareEqual(Expected.PropertyIsLinearColor));
		Test.TestEqual(*(Label + TEXT(" preserves emissive scale")), Output.EmissiveScale, Expected.EmissiveScale);
	}

	template <typename TOutput, typename TProperty>
	static void CheckRecoveredProperty(UMaterialBakingMTFTestBase& Test, const FString& Label, const TOutput& Output, const TProperty& Property, bool bExpectSDR, bool bExpectHDR)
	{
		const FIntPoint* Size = Output.PropertySizes.Find(Property);
		const TArray<FColor>* SDRPixels = Output.PropertyData.Find(Property);
		const TArray<FFloat16Color>* HDRPixels = Output.HDRPropertyData.Find(Property);
		Test.TestNotNull(*(Label + TEXT(" has output dimensions")), Size);
		Test.TestEqual(*(Label + TEXT(" has the expected SDR representation")), SDRPixels != nullptr, bExpectSDR);
		Test.TestEqual(*(Label + TEXT(" has the expected HDR representation")), HDRPixels != nullptr, bExpectHDR);
		if (Size)
		{
			Test.TestEqual(*(Label + TEXT(" retains the requested 31x31 dimensions")), *Size, FIntPoint(TextureSize, TextureSize));
			if (SDRPixels)
			{
				Test.TestEqual(*(Label + TEXT(" SDR pixel count matches the dimensions")), SDRPixels->Num(), TextureSize * TextureSize);
			}
			if (HDRPixels)
			{
				Test.TestEqual(*(Label + TEXT(" HDR pixel count matches the dimensions")), HDRPixels->Num(), TextureSize * TextureSize);
			}
		}
	}
}

void UMaterialBakingHDROutputModesTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::MaterialBaking::HDRTests;

	FMaterialBakingTestMesh TestMesh;
	FMeshData& MeshData = TestMesh.MeshData;
	TStrongObjectPtr<UMaterial> Material(NewHDRTestMaterial(false));
	IMaterialBakingModule& Module = FModuleManager::LoadModuleChecked<IMaterialBakingModule>(TEXT("MaterialBaking"));
	Module.SetLinearBake(true);
	Module.SetEmissiveHDR(false);

	FMaterialData LegacySettings;
	AddStandardProperties(LegacySettings, Material.Get());
	LegacySettings.PerPropertyOutputMode.Add(MP_BaseColor, EMaterialBakeOutputMode::HDR);
	LegacySettings.PerPropertyOutputMode.Add(MP_EmissiveColor, EMaterialBakeOutputMode::HDR);
	FBakeOutput LegacySingle;
	Module.BakeMaterials({ &LegacySettings }, { &MeshData }, LegacySingle);
	CheckHDRData(*this, TEXT("Explicit HDR single-output base color"), LegacySingle, MP_BaseColor, false);
	CheckHDRData(*this, TEXT("Explicit HDR single-output emissive"), LegacySingle, MP_EmissiveColor, false);
	TestTrue(TEXT("Explicit SDR roughness remains SDR alongside HDR properties"), LegacySingle.PropertyData.Contains(MP_Roughness));
	TestFalse(TEXT("Explicit SDR roughness does not create HDR data"), LegacySingle.HDRPropertyData.Contains(MP_Roughness));
	TestEqual(TEXT("HDR-only emissive does not compute an SDR normalization scale"), LegacySingle.EmissiveScale, 1.0f);

	FMaterialData LegacyDualSettings;
	AddStandardProperties(LegacyDualSettings, Material.Get());
	TArray<FBakeOutput> LegacyMultiple;
	Module.BakeMaterials({ &LegacyDualSettings }, { &MeshData }, LegacyMultiple);
	if (TestEqual(TEXT("Legacy multi-output has one output for its one input"), LegacyMultiple.Num(), 1))
	{
		CheckHDRData(*this, TEXT("RawHDRAndSDR multi-output emissive"), LegacyMultiple[0], MP_EmissiveColor, true);
	}

	const TArray<FBakeOutput> PreviousLegacyOutputs = LegacyMultiple;
	Module.BakeMaterials({ &LegacySettings }, { &MeshData }, LegacyMultiple);
	if (TestEqual(TEXT("Reused legacy output array appends a new result"), LegacyMultiple.Num(), 2)
		&& TestEqual(TEXT("The previous legacy bake returned one result"), PreviousLegacyOutputs.Num(), 1))
	{
		TestOutputIsUnchanged(*this, TEXT("Appending to legacy output"), LegacyMultiple[0], PreviousLegacyOutputs[0]);
		CheckHDRData(*this, TEXT("Appended legacy HDR-only result"), LegacyMultiple[1], MP_EmissiveColor, false);
	}

	FMaterialData ReusedSDRSettings = LegacySettings;
	ReusedSDRSettings.PerPropertyOutputMode.Add(MP_BaseColor, EMaterialBakeOutputMode::SDR);
	ReusedSDRSettings.PerPropertyOutputMode.Add(MP_Roughness, EMaterialBakeOutputMode::SDR);
	ReusedSDRSettings.PerPropertyOutputMode.Add(MP_EmissiveColor, EMaterialBakeOutputMode::SDR);
	Module.BakeMaterials({ &ReusedSDRSettings }, { &MeshData }, LegacySingle);
	TestTrue(TEXT("Reused single output discards stale HDR data when output modes change"), LegacySingle.HDRPropertyData.IsEmpty());
	TestEqual(TEXT("Reused single output returns all three SDR properties"), LegacySingle.PropertyData.Num(), 3);

	FMaterialDataEx ExtendedSettings;
	AddStandardProperties(ExtendedSettings, Material.Get());
	FBakeOutputEx ExtendedSingle;
	Module.BakeMaterials({ &ExtendedSettings }, { &MeshData }, ExtendedSingle);
	CheckHDRData(*this, TEXT("Extended RawHDRAndSDR single-output base color"), ExtendedSingle, BaseColorEx, true);
	CheckHDRData(*this, TEXT("Extended RawHDRAndSDR single-output emissive"), ExtendedSingle, EmissiveEx, true);
	const TArray<FFloat16Color>* BaseHDR = ExtendedSingle.HDRPropertyData.Find(BaseColorEx);
	const TArray<FColor>* BaseSDR = ExtendedSingle.PropertyData.Find(BaseColorEx);
	if (BaseHDR && BaseSDR)
	{
		TestTrue(TEXT("HDR base color is the unencoded linear 0.5 sample"), HasNearLinearColor(*BaseHDR, FLinearColor(0.5f, 0.5f, 0.5f, 1.0f), 0.001f));
		TestTrue(TEXT("sRGB SDR fallback encodes linear 0.5 near 188"), HasEncodedColorNear(*BaseSDR, FColor(188, 188, 188, 255), 3));
	}
	const bool* bBaseColorLinear = ExtendedSingle.PropertyIsLinearColor.Find(BaseColorEx);
	TestNotNull(TEXT("SDR metadata exists for base color"), bBaseColorLinear);
	if (bBaseColorLinear)
	{
		TestFalse(TEXT("PropertyIsLinearColor describes the sRGB SDR representation"), *bBaseColorLinear);
	}

	FMaterialDataEx ExtendedHDRSettings;
	AddStandardProperties(ExtendedHDRSettings, Material.Get());
	ExtendedHDRSettings.PerPropertyOutputMode.Add(BaseColorEx, EMaterialBakeOutputMode::HDR);
	ExtendedHDRSettings.PerPropertyOutputMode.Add(EmissiveEx, EMaterialBakeOutputMode::HDR);
	TArray<FBakeOutputEx> ExtendedMultiple;
	Module.BakeMaterials({ &ExtendedHDRSettings }, { &MeshData }, ExtendedMultiple);
	if (TestEqual(TEXT("Extended multi-output has one output for its one input"), ExtendedMultiple.Num(), 1))
	{
		CheckHDRData(*this, TEXT("Extended HDR multi-output emissive"), ExtendedMultiple[0], EmissiveEx, false);
		TestTrue(TEXT("Extended SDR property remains SDR beside explicit HDR"), ExtendedMultiple[0].PropertyData.Contains(RoughnessEx));
	}

	Module.BakeMaterials({ &ExtendedSettings }, { &MeshData }, ExtendedMultiple);
	if (TestEqual(TEXT("Reused extended output array replaces results"), ExtendedMultiple.Num(), 1))
	{
		CheckHDRData(*this, TEXT("Reused extended dual result"), ExtendedMultiple[0], EmissiveEx, true);
	}

	FMaterialData DefaultLegacy;
	AddStandardProperties(DefaultLegacy, Material.Get());
	DefaultLegacy.PerPropertyOutputMode.Reset();
	FBakeOutput DefaultLegacyOutput;
	Module.BakeMaterials({ &DefaultLegacy }, { &MeshData }, DefaultLegacyOutput);
	TestTrue(TEXT("Legacy default keeps non-emissive base color SDR-only"), DefaultLegacyOutput.PropertyData.Contains(MP_BaseColor) && !DefaultLegacyOutput.HDRPropertyData.Contains(MP_BaseColor));
	TestTrue(TEXT("Legacy default with global emissive HDR disabled returns SDR emissive only"), DefaultLegacyOutput.PropertyData.Contains(MP_EmissiveColor) && !DefaultLegacyOutput.HDRPropertyData.Contains(MP_EmissiveColor));

	FMaterialData ExplicitOverride;
	AddStandardProperties(ExplicitOverride, Material.Get());
	FBakeOutput ExplicitOverrideOutput;
	Module.BakeMaterials({ &ExplicitOverride }, { &MeshData }, ExplicitOverrideOutput);
	TestTrue(TEXT("Explicit raw-HDR-and-SDR emissive overrides the disabled legacy setting"), ExplicitOverrideOutput.HDRPropertyData.Contains(MP_EmissiveColor) && ExplicitOverrideOutput.PropertyData.Contains(MP_EmissiveColor));
	FMaterialData AfterExplicitFalse;
	AddStandardProperties(AfterExplicitFalse, Material.Get());
	AfterExplicitFalse.PerPropertyOutputMode.Reset();
	FBakeOutput AfterExplicitFalseOutput;
	Module.BakeMaterials({ &AfterExplicitFalse }, { &MeshData }, AfterExplicitFalseOutput);
	TestFalse(TEXT("Legacy remains SDR emissive after explicit mode with global false"), AfterExplicitFalseOutput.HDRPropertyData.Contains(MP_EmissiveColor));

	Module.SetEmissiveHDR(true);
	FMaterialDataEx ExplicitHDROnly;
	AddStandardProperties(ExplicitHDROnly, Material.Get());
	ExplicitHDROnly.PerPropertyOutputMode.Add(BaseColorEx, EMaterialBakeOutputMode::HDR);
	ExplicitHDROnly.PerPropertyOutputMode.Add(RoughnessEx, EMaterialBakeOutputMode::HDR);
	ExplicitHDROnly.PerPropertyOutputMode.Add(EmissiveEx, EMaterialBakeOutputMode::HDR);
	FBakeOutputEx ExplicitHDROnlyOutput;
	Module.BakeMaterials({ &ExplicitHDROnly }, { &MeshData }, ExplicitHDROnlyOutput);
	TestTrue(TEXT("Explicit HDR emissive overrides global emissive HDR"), ExplicitHDROnlyOutput.HDRPropertyData.Contains(EmissiveEx));
	TestFalse(TEXT("Explicit HDR suppresses emissive SDR despite global true"), ExplicitHDROnlyOutput.PropertyData.Contains(EmissiveEx));
	TestTrue(TEXT("Explicit HDR applies to roughness regardless of its former SDR format"), ExplicitHDROnlyOutput.HDRPropertyData.Contains(RoughnessEx));
	TestFalse(TEXT("Explicit HDR returns no roughness SDR representation"), ExplicitHDROnlyOutput.PropertyData.Contains(RoughnessEx));
	FMaterialDataEx AfterExplicitTrue;
	AddStandardProperties(AfterExplicitTrue, Material.Get());
	AfterExplicitTrue.PerPropertyOutputMode.Reset();
	FBakeOutputEx AfterExplicitTrueOutput;
	Module.BakeMaterials({ &AfterExplicitTrue }, { &MeshData }, AfterExplicitTrueOutput);
	TestTrue(TEXT("Legacy remains HDR emissive after explicit mode with global true"), AfterExplicitTrueOutput.HDRPropertyData.Contains(EmissiveEx));

	FMaterialDataEx EmissiveAsSDR;
	AddStandardProperties(EmissiveAsSDR, Material.Get());
	EmissiveAsSDR.PerPropertyOutputMode.Add(EmissiveEx, EMaterialBakeOutputMode::SDR);
	FBakeOutputEx EmissiveAsSDROutput;
	Module.BakeMaterials({ &EmissiveAsSDR }, { &MeshData }, EmissiveAsSDROutput);
	TestTrue(TEXT("Explicit emissive SDR returns only SDR"), EmissiveAsSDROutput.PropertyData.Contains(EmissiveEx));
	TestFalse(TEXT("Explicit emissive SDR does not return HDR samples"), EmissiveAsSDROutput.HDRPropertyData.Contains(EmissiveEx));
	TestTrue(TEXT("Explicit emissive SDR still normalizes values above one"), EmissiveAsSDROutput.EmissiveScale > 1.0f);
	if (const TArray<FColor>* EmissiveSDR = EmissiveAsSDROutput.PropertyData.Find(EmissiveEx))
	{
		TestTrue(TEXT("Explicit emissive SDR preserves normalized relative channels"), HasEncodedColorNear(*EmissiveSDR, FColor(255, 128, 191, 255), 2));
	}

	const EMaterialBakeLinearMode LinearModes[] =
	{
		EMaterialBakeLinearMode::Default,
		EMaterialBakeLinearMode::Corrected,
		EMaterialBakeLinearMode::Legacy
	};
	for (const bool bGlobalLinearBake : { true, false })
	{
		Module.SetLinearBake(bGlobalLinearBake);
		const uint32 GlobalPolicyCRC = Module.GetCRC();
		const bool bGlobalRoughnessLinear = Module.IsLinearBake(RoughnessEx);
		TestEqual(TEXT("Global roughness query reflects SetLinearBake"), bGlobalRoughnessLinear, bGlobalLinearBake);

		FMaterialData LegacyDefaultMode;
		FMaterialData LegacyCorrectedMode;
		FMaterialData LegacyHistoricalMode;
		SetLinearModeTestProperties(LegacyDefaultMode, Material.Get(), LinearModes[0]);
		SetLinearModeTestProperties(LegacyCorrectedMode, Material.Get(), LinearModes[1]);
		SetLinearModeTestProperties(LegacyHistoricalMode, Material.Get(), LinearModes[2]);
		TArray<FMaterialData*> LegacyRequests = { &LegacyDefaultMode, &LegacyCorrectedMode, &LegacyHistoricalMode };
		TArray<FBakeOutput> LegacyPolicyOutputs;
		Module.BakeMaterials(LegacyRequests, { &MeshData, &MeshData, &MeshData }, LegacyPolicyOutputs);
		if (TestEqual(TEXT("Legacy material-data policy batch returns all three outputs"), LegacyPolicyOutputs.Num(), 3))
		{
			const bool ExpectedRoughnessLinear[] = { bGlobalLinearBake, true, false };
			for (int32 Index = 0; Index < LegacyPolicyOutputs.Num(); ++Index)
			{
				CheckLinearModeTestOutput(*this, FString::Printf(TEXT("Legacy %s policy %d"), bGlobalLinearBake ? TEXT("global true") : TEXT("global false"), Index), LegacyPolicyOutputs[Index], MP_BaseColor, MP_Roughness, ExpectedRoughnessLinear[Index]);
			}
		}

		FMaterialDataEx ExtendedDefaultMode;
		FMaterialDataEx ExtendedCorrectedMode;
		FMaterialDataEx ExtendedHistoricalMode;
		SetLinearModeTestProperties(ExtendedDefaultMode, Material.Get(), LinearModes[0]);
		SetLinearModeTestProperties(ExtendedCorrectedMode, Material.Get(), LinearModes[1]);
		SetLinearModeTestProperties(ExtendedHistoricalMode, Material.Get(), LinearModes[2]);
		TArray<FMaterialDataEx*> ExtendedRequests = { &ExtendedDefaultMode, &ExtendedCorrectedMode, &ExtendedHistoricalMode };
		TArray<FBakeOutputEx> ExtendedPolicyOutputs;
		Module.BakeMaterials(ExtendedRequests, { &MeshData, &MeshData, &MeshData }, ExtendedPolicyOutputs);
		if (TestEqual(TEXT("Extended material-data policy batch returns all three outputs"), ExtendedPolicyOutputs.Num(), 3))
		{
			const bool ExpectedRoughnessLinear[] = { bGlobalLinearBake, true, false };
			for (int32 Index = 0; Index < ExtendedPolicyOutputs.Num(); ++Index)
			{
				CheckLinearModeTestOutput(*this, FString::Printf(TEXT("Extended %s policy %d"), bGlobalLinearBake ? TEXT("global true") : TEXT("global false"), Index), ExtendedPolicyOutputs[Index], BaseColorEx, RoughnessEx, ExpectedRoughnessLinear[Index]);
			}
		}

		TestEqual(TEXT("Per-request modes do not change the global roughness policy"), Module.IsLinearBake(RoughnessEx), bGlobalRoughnessLinear);
		TestEqual(TEXT("Per-request modes do not change the module CRC"), Module.GetCRC(), GlobalPolicyCRC);
	}

	Module.SetLinearBake(true);
	FMaterialData LegacyMismatchCorrected;
	FMaterialData LegacyMismatchHistorical;
	SetLinearModeTestProperties(LegacyMismatchCorrected, Material.Get(), EMaterialBakeLinearMode::Corrected);
	SetLinearModeTestProperties(LegacyMismatchHistorical, Material.Get(), EMaterialBakeLinearMode::Legacy);
	FBakeOutput RejectedColorSpaceMismatch;
	RejectedColorSpaceMismatch.PropertyData.Add(MP_Normal);
	FMaterialDataEx ExtendedMismatchCorrected;
	FMaterialDataEx ExtendedMismatchHistorical;
	SetLinearModeTestProperties(ExtendedMismatchCorrected, Material.Get(), EMaterialBakeLinearMode::Corrected);
	SetLinearModeTestProperties(ExtendedMismatchHistorical, Material.Get(), EMaterialBakeLinearMode::Legacy);
	FBakeOutputEx RejectedExtendedColorSpaceMismatch;
	RejectedExtendedColorSpaceMismatch.PropertyData.Add(BaseColorEx);
	AddExpectedError(TEXT("Single-output material bakes require matching effective color spaces"), 2);
	Module.BakeMaterials({ &LegacyMismatchCorrected, &LegacyMismatchHistorical }, { &MeshData, &MeshData }, RejectedColorSpaceMismatch);
	Module.BakeMaterials({ &ExtendedMismatchCorrected, &ExtendedMismatchHistorical }, { &MeshData, &MeshData }, RejectedExtendedColorSpaceMismatch);
	TestTrue(TEXT("Legacy mismatched effective encodings reject and clear the output"), RejectedColorSpaceMismatch.PropertyData.IsEmpty() && RejectedColorSpaceMismatch.PropertySizes.IsEmpty());
	TestTrue(TEXT("Extended mismatched effective encodings reject and clear the output"), RejectedExtendedColorSpaceMismatch.PropertyData.IsEmpty() && RejectedExtendedColorSpaceMismatch.PropertySizes.IsEmpty());

	FMaterialData LegacySameColorSpaceCorrected;
	FMaterialData LegacySameColorSpaceHistorical;
	LegacySameColorSpaceCorrected.Material = Material.Get();
	LegacySameColorSpaceHistorical.Material = Material.Get();
	AddProperty(LegacySameColorSpaceCorrected, MP_BaseColor, EMaterialBakeOutputMode::RawHDRAndSDR);
	AddProperty(LegacySameColorSpaceHistorical, MP_BaseColor, EMaterialBakeOutputMode::RawHDRAndSDR);
	LegacySameColorSpaceCorrected.LinearBakeMode = EMaterialBakeLinearMode::Corrected;
	LegacySameColorSpaceHistorical.LinearBakeMode = EMaterialBakeLinearMode::Legacy;
	FBakeOutput AcceptedSameColorSpace;
	Module.BakeMaterials({ &LegacySameColorSpaceCorrected, &LegacySameColorSpaceHistorical }, { &MeshData, &MeshData }, AcceptedSameColorSpace);
	TestTrue(TEXT("Legacy single-output accepts distinct modes for base color's shared sRGB encoding"), AcceptedSameColorSpace.PropertySizes.Contains(MP_BaseColor));

	FMaterialDataEx ExtendedSameColorSpaceCorrected;
	FMaterialDataEx ExtendedSameColorSpaceHistorical;
	ExtendedSameColorSpaceCorrected.Material = Material.Get();
	ExtendedSameColorSpaceHistorical.Material = Material.Get();
	AddProperty(ExtendedSameColorSpaceCorrected, BaseColorEx, EMaterialBakeOutputMode::RawHDRAndSDR);
	AddProperty(ExtendedSameColorSpaceHistorical, BaseColorEx, EMaterialBakeOutputMode::RawHDRAndSDR);
	ExtendedSameColorSpaceCorrected.LinearBakeMode = EMaterialBakeLinearMode::Corrected;
	ExtendedSameColorSpaceHistorical.LinearBakeMode = EMaterialBakeLinearMode::Legacy;
	FBakeOutputEx AcceptedExtendedSameColorSpace;
	Module.BakeMaterials({ &ExtendedSameColorSpaceCorrected, &ExtendedSameColorSpaceHistorical }, { &MeshData, &MeshData }, AcceptedExtendedSameColorSpace);
	TestTrue(TEXT("Extended single-output accepts distinct modes for base color's shared sRGB encoding"), AcceptedExtendedSameColorSpace.PropertySizes.Contains(BaseColorEx));

	FMaterialDataEx HDROnlyCorrected;
	SetLinearModeTestProperties(HDROnlyCorrected, Material.Get(), EMaterialBakeLinearMode::Corrected);
	HDROnlyCorrected.PropertySizes.Reset();
	AddProperty(HDROnlyCorrected, RoughnessEx, EMaterialBakeOutputMode::HDR);
	HDROnlyCorrected.BackgroundColor = FColor::Magenta;
	FMaterialDataEx HDROnlyHistorical = HDROnlyCorrected;
	HDROnlyHistorical.LinearBakeMode = EMaterialBakeLinearMode::Legacy;
	FBakeOutputEx AcceptedHDROnly;
	Module.BakeMaterials({ &HDROnlyCorrected, &HDROnlyHistorical }, { &MeshData, &MeshData }, AcceptedHDROnly);
	TestTrue(TEXT("HDR-only sharing ignores unused SDR policy when the clear colors agree"), AcceptedHDROnly.HDRPropertyData.Contains(RoughnessEx));
	TestTrue(TEXT("Shared HDR-only output omits SDR"), AcceptedHDROnly.PropertyData.IsEmpty());

	HDROnlyCorrected.BackgroundColor = FColor(64, 64, 64, 255);
	HDROnlyHistorical.BackgroundColor = HDROnlyCorrected.BackgroundColor;
	AddExpectedError(TEXT("Single-output material bakes require matching effective color spaces"), 1);
	FBakeOutputEx RejectedHDROnly;
	Module.BakeMaterials({ &HDROnlyCorrected, &HDROnlyHistorical }, { &MeshData, &MeshData }, RejectedHDROnly);
	TestOutputIsEmpty(*this, TEXT("HDR-only sharing rejects different linear clear values"), RejectedHDROnly);

	Module.SetLinearBake(true);
	Module.SetEmissiveHDR(false);
	Module.ReleaseResources();
	return;
}

void UMaterialBakingHDRProcessingTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::MaterialBaking::HDRTests;

	FMaterialBakingTestMesh TestMesh;
	FMeshData& MeshData = TestMesh.MeshData;
	TStrongObjectPtr<UMaterial> ConstantMaterial(NewHDRTestMaterial(false));
	TStrongObjectPtr<UMaterial> GradientMaterial(NewHDRTestMaterial(true));
	IMaterialBakingModule& Module = FModuleManager::LoadModuleChecked<IMaterialBakingModule>(TEXT("MaterialBaking"));
	Module.SetLinearBake(true);
	Module.SetEmissiveHDR(false);

	FMaterialDataEx ConstantSettings;
	ConstantSettings.Material = ConstantMaterial.Get();
	AddProperty(ConstantSettings, BaseColorEx, EMaterialBakeOutputMode::RawHDRAndSDR);
	AddProperty(ConstantSettings, EmissiveEx, EMaterialBakeOutputMode::RawHDRAndSDR);
	ConstantSettings.bPerformBorderSmear = false;
	ConstantSettings.bPerformShrinking = true;
	FBakeOutputEx ConstantOutput;
	Module.BakeMaterials({ &ConstantSettings }, { &MeshData }, ConstantOutput);
	CheckHDRData(*this, TEXT("Constant base color"), ConstantOutput, BaseColorEx, true);
	CheckHDRData(*this, TEXT("Constant emissive"), ConstantOutput, EmissiveEx, true);
	const TArray<FFloat16Color>* BaseHDR = ConstantOutput.HDRPropertyData.Find(BaseColorEx);
	const TArray<FColor>* BaseSDR = ConstantOutput.PropertyData.Find(BaseColorEx);
	const TArray<FFloat16Color>* EmissiveHDR = ConstantOutput.HDRPropertyData.Find(EmissiveEx);
	const TArray<FColor>* EmissiveSDR = ConstantOutput.PropertyData.Find(EmissiveEx);
	if (BaseHDR && BaseSDR && EmissiveHDR && EmissiveSDR)
	{
		TestTrue(TEXT("HDR constant base sample remains linear 0.5"), HasNearLinearColor(*BaseHDR, FLinearColor(0.5f, 0.5f, 0.5f, 1.0f), 0.001f));
		TestTrue(TEXT("Constant emissive HDR sample preserves values above one"), HasNearLinearColor(*EmissiveHDR, FLinearColor(4.0f, 2.0f, 3.0f, 1.0f), 0.001f));
		TestTrue(TEXT("Normalized emissive SDR representation preserves relative channels"), HasEncodedColorNear(*EmissiveSDR, FColor(255, 128, 191, 255), 2));
		TestTrue(TEXT("Dual output keeps emissive normalization scale above one"), ConstantOutput.EmissiveScale > 1.0f);
	}

	for (const bool bShrink : { false, true })
	{
		FMaterialData SDRSettings;
		SDRSettings.Material = ConstantMaterial.Get();
		AddProperty(SDRSettings, MP_BaseColor, EMaterialBakeOutputMode::SDR);
		AddProperty(SDRSettings, MP_Roughness, EMaterialBakeOutputMode::SDR);
		SDRSettings.LinearBakeMode = EMaterialBakeLinearMode::Corrected;
		SDRSettings.bPerformBorderSmear = false;
		SDRSettings.bPerformShrinking = bShrink;
		FBakeOutput SingleSDR;
		Module.BakeMaterials({ &SDRSettings }, { &MeshData }, SingleSDR);
		TArray<FBakeOutput> MultipleSDR;
		Module.BakeMaterials({ &SDRSettings }, { &MeshData }, MultipleSDR);
		if (TestEqual(TEXT("8-bit multi-output bake returns one result"), MultipleSDR.Num(), 1))
		{
			TestOutputIsUnchanged(*this, TEXT("Single/multi-output 8-bit finalization agrees"), SingleSDR, MultipleSDR[0]);
		}

		FMaterialDataEx ExtendedSDRSettings;
		ExtendedSDRSettings.Material = ConstantMaterial.Get();
		AddProperty(ExtendedSDRSettings, BaseColorEx, EMaterialBakeOutputMode::SDR);
		AddProperty(ExtendedSDRSettings, RoughnessEx, EMaterialBakeOutputMode::SDR);
		ExtendedSDRSettings.LinearBakeMode = EMaterialBakeLinearMode::Corrected;
		ExtendedSDRSettings.bPerformBorderSmear = false;
		ExtendedSDRSettings.bPerformShrinking = bShrink;
		FBakeOutputEx ExtendedSingleSDR;
		Module.BakeMaterials({ &ExtendedSDRSettings }, { &MeshData }, ExtendedSingleSDR);
		TArray<FBakeOutputEx> ExtendedMultipleSDR;
		Module.BakeMaterials({ &ExtendedSDRSettings }, { &MeshData }, ExtendedMultipleSDR);
		if (TestEqual(TEXT("Extended 8-bit multi-output bake returns one result"), ExtendedMultipleSDR.Num(), 1))
		{
			TestOutputIsUnchanged(*this, TEXT("Extended single/multi-output 8-bit finalization agrees"), ExtendedSingleSDR, ExtendedMultipleSDR[0]);
		}

		const auto CheckSDRShape = [this, bShrink](const auto& Output, const auto& Property)
		{
			const FIntPoint ExpectedSize = bShrink ? FIntPoint(1, 1) : FIntPoint(TextureSize, TextureSize);
			const FIntPoint* Size = Output.PropertySizes.Find(Property);
			const TArray<FColor>* Pixels = Output.PropertyData.Find(Property);
			TestNotNull(TEXT("8-bit constant output has dimensions"), Size);
			TestNotNull(TEXT("8-bit constant output has SDR samples"), Pixels);
			if (Size && Pixels)
			{
				TestEqual(TEXT("Standalone 8-bit shrinking follows its flag without border smearing"), *Size, ExpectedSize);
				TestEqual(TEXT("8-bit sample count matches the expected shrink result"), Pixels->Num(), ExpectedSize.X * ExpectedSize.Y);
			}
			TestTrue(TEXT("8-bit targets do not return HDR samples"), Output.HDRPropertyData.IsEmpty());
		};
		CheckSDRShape(SingleSDR, MP_BaseColor);
		CheckSDRShape(SingleSDR, MP_Roughness);
		CheckSDRShape(ExtendedSingleSDR, BaseColorEx);
		CheckSDRShape(ExtendedSingleSDR, RoughnessEx);
	}

	// Legacy emissive keeps its float readback raw while the SDR output follows the historical processing path.
	TStrongObjectPtr<UMaterial> BlackEmissiveMaterial(NewHDRTestMaterial(false, false, FLinearColor(0.0f, 0.0f, 0.0f, 1.0f)));
	FMaterialData LegacyBlackSettings;
	LegacyBlackSettings.Material = BlackEmissiveMaterial.Get();
	LegacyBlackSettings.PropertySizes.Add(MP_EmissiveColor, FIntPoint(TextureSize, TextureSize));
	LegacyBlackSettings.bPerformBorderSmear = false;
	LegacyBlackSettings.bPerformShrinking = true;
	Module.SetEmissiveHDR(true);

	FBakeOutput LegacyBlackSingle;
	Module.BakeMaterials({ &LegacyBlackSettings }, { &MeshData }, LegacyBlackSingle);
	const TArray<FFloat16Color>* LegacyBlackSingleHDR = LegacyBlackSingle.HDRPropertyData.Find(MP_EmissiveColor);
	const TArray<FColor>* LegacyBlackSingleSDR = LegacyBlackSingle.PropertyData.Find(MP_EmissiveColor);
	const FIntPoint* LegacyBlackSingleSize = LegacyBlackSingle.PropertySizes.Find(MP_EmissiveColor);
	TestNotNull(TEXT("Legacy single-output black emissive retains float16 readback"), LegacyBlackSingleHDR);
	TestNotNull(TEXT("Legacy single-output black emissive returns SDR"), LegacyBlackSingleSDR);
	TestNotNull(TEXT("Legacy single-output black emissive has dimensions"), LegacyBlackSingleSize);
	if (LegacyBlackSingleHDR && LegacyBlackSingleSDR && LegacyBlackSingleSize)
	{
		TestEqual(TEXT("Legacy single-output retains every raw HDR sample"), LegacyBlackSingleHDR->Num(), TextureSize * TextureSize);
		TestEqual(TEXT("Legacy single-output shrinking-only reduces constant SDR to one sample"), LegacyBlackSingleSDR->Num(), 1);
		TestEqual(TEXT("Legacy single-output shares the shrunk SDR dimensions"), *LegacyBlackSingleSize, FIntPoint(1, 1));
		TestTrue(TEXT("Legacy single-output raw HDR includes black emissive samples"), HasNearLinearColor(*LegacyBlackSingleHDR, FLinearColor::Black, GradientTolerance));
	}

	TArray<FBakeOutput> LegacyBlackMultiple;
	Module.BakeMaterials({ &LegacyBlackSettings }, { &MeshData }, LegacyBlackMultiple);
	if (TestEqual(TEXT("Legacy multi-output black emissive produces one result"), LegacyBlackMultiple.Num(), 1))
	{
		const FBakeOutput& Output = LegacyBlackMultiple[0];
		TestOutputIsUnchanged(*this, TEXT("Single/multi-output Legacy shrinking produces the same result"), LegacyBlackSingle, Output);
		const TArray<FFloat16Color>* HDRPixels = Output.HDRPropertyData.Find(MP_EmissiveColor);
		const TArray<FColor>* SDRPixels = Output.PropertyData.Find(MP_EmissiveColor);
		const FIntPoint* Size = Output.PropertySizes.Find(MP_EmissiveColor);
		TestNotNull(TEXT("Legacy multi-output black emissive retains float16 readback"), HDRPixels);
		TestNotNull(TEXT("Legacy multi-output black emissive returns SDR"), SDRPixels);
		TestNotNull(TEXT("Legacy multi-output black emissive has dimensions"), Size);
		if (HDRPixels && SDRPixels && Size)
		{
			TestEqual(TEXT("Legacy multi-output preserves original raw HDR sample count after SDR shrinking"), HDRPixels->Num(), TextureSize * TextureSize);
			TestEqual(TEXT("Legacy multi-output shrinking-only reduces constant SDR to one sample"), SDRPixels->Num(), 1);
			TestEqual(TEXT("Legacy multi-output shares the shrunk SDR dimensions"), *Size, FIntPoint(1, 1));
			TestTrue(TEXT("Legacy multi-output raw HDR includes black emissive samples"), HasNearLinearColor(*HDRPixels, FLinearColor::Black, GradientTolerance));
		}
	}

	Module.SetEmissiveHDR(false);
	FBakeOutput LegacyBlackSingleSDROnly;
	Module.BakeMaterials({ &LegacyBlackSettings }, { &MeshData }, LegacyBlackSingleSDROnly);
	TestFalse(TEXT("Legacy single-output omits emissive HDR when the global switch is disabled"), LegacyBlackSingleSDROnly.HDRPropertyData.Contains(MP_EmissiveColor));
	const FIntPoint* LegacyBlackSingleSDROnlySize = LegacyBlackSingleSDROnly.PropertySizes.Find(MP_EmissiveColor);
	const TArray<FColor>* LegacyBlackSingleSDROnlySDR = LegacyBlackSingleSDROnly.PropertyData.Find(MP_EmissiveColor);
	if (LegacyBlackSingleSize && LegacyBlackSingleSDROnlySize && LegacyBlackSingleSDR)
	{
		TestEqual(TEXT("Legacy single-output SDR dimensions do not depend on the global HDR switch"), *LegacyBlackSingleSDROnlySize, *LegacyBlackSingleSize);
	}
	if (LegacyBlackSingleSDR && LegacyBlackSingleSDROnlySDR)
	{
		TestEqual(TEXT("Legacy single-output SDR shrink decision does not depend on the global HDR switch"), LegacyBlackSingleSDROnlySDR->Num(), LegacyBlackSingleSDR->Num());
	}

	FMaterialData ExplicitRawBlackSettings = LegacyBlackSettings;
	ExplicitRawBlackSettings.PerPropertyOutputMode.Add(MP_EmissiveColor, EMaterialBakeOutputMode::RawHDRAndSDR);
	FBakeOutput ExplicitRawBlackOutput;
	Module.BakeMaterials({ &ExplicitRawBlackSettings }, { &MeshData }, ExplicitRawBlackOutput);
	const TArray<FFloat16Color>* ExplicitRawBlackHDR = ExplicitRawBlackOutput.HDRPropertyData.Find(MP_EmissiveColor);
	const TArray<FColor>* ExplicitRawBlackSDR = ExplicitRawBlackOutput.PropertyData.Find(MP_EmissiveColor);
	const FIntPoint* ExplicitRawBlackSize = ExplicitRawBlackOutput.PropertySizes.Find(MP_EmissiveColor);
	TestNotNull(TEXT("Explicit RawHDRAndSDR overrides the disabled global emissive HDR setting"), ExplicitRawBlackHDR);
	TestNotNull(TEXT("Explicit RawHDRAndSDR still returns processed emissive SDR"), ExplicitRawBlackSDR);
	TestNotNull(TEXT("RawHDRAndSDR dimensions describe the processed SDR output"), ExplicitRawBlackSize);
	if (ExplicitRawBlackHDR && ExplicitRawBlackSDR && ExplicitRawBlackSize)
	{
		TestEqual(TEXT("RawHDRAndSDR preserves HDR at the requested dimensions"), ExplicitRawBlackHDR->Num(), TextureSize * TextureSize);
		TestEqual(TEXT("RawHDRAndSDR shrinks constant SDR independently"), ExplicitRawBlackSDR->Num(), 1);
		TestEqual(TEXT("PropertySizes describes shrunk SDR, not raw HDR"), *ExplicitRawBlackSize, FIntPoint(1, 1));
	}

	FMaterialData HDRBlackSettings = LegacyBlackSettings;
	HDRBlackSettings.PerPropertyOutputMode.Add(MP_EmissiveColor, EMaterialBakeOutputMode::HDR);
	FBakeOutput HDRBlackSingle;
	Module.BakeMaterials({ &HDRBlackSettings }, { &MeshData }, HDRBlackSingle);
	CheckHDRData(*this, TEXT("HDR-only black emissive shrinking"), HDRBlackSingle, MP_EmissiveColor, false);
	if (const FIntPoint* Size = HDRBlackSingle.PropertySizes.Find(MP_EmissiveColor))
	{
		TestEqual(TEXT("HDR-only standalone shrinking reduces constant HDR dimensions"), *Size, FIntPoint(1, 1));
	}
	TestEqual(TEXT("HDR-only shrinking does not compute emissive normalization"), HDRBlackSingle.EmissiveScale, 1.0f);
	TArray<FBakeOutput> HDRBlackMultiple;
	Module.BakeMaterials({ &HDRBlackSettings }, { &MeshData }, HDRBlackMultiple);
	if (TestEqual(TEXT("HDR-only shrinking produces one multi-output result"), HDRBlackMultiple.Num(), 1))
	{
		CheckHDRData(*this, TEXT("Multi-output HDR-only black emissive shrinking"), HDRBlackMultiple[0], MP_EmissiveColor, false);
		TestOutputIsUnchanged(*this, TEXT("Single/multi-output HDR-only shrinking agrees"), HDRBlackSingle, HDRBlackMultiple[0]);
	}

	TArray<FBakeOutput> LegacyBlackMultipleSDROnly;
	Module.BakeMaterials({ &LegacyBlackSettings }, { &MeshData }, LegacyBlackMultipleSDROnly);
	if (TestEqual(TEXT("Legacy multi-output SDR-only black emissive produces one result"), LegacyBlackMultipleSDROnly.Num(), 1))
	{
		const FBakeOutput& Output = LegacyBlackMultipleSDROnly[0];
		TestOutputIsUnchanged(*this, TEXT("Single/multi-output Legacy SDR-only shrinking produces the same result"), LegacyBlackSingleSDROnly, Output);
		const FIntPoint* Size = Output.PropertySizes.Find(MP_EmissiveColor);
		const TArray<FColor>* SDRPixels = Output.PropertyData.Find(MP_EmissiveColor);
		TestFalse(TEXT("Legacy multi-output omits emissive HDR when the global switch is disabled"), Output.HDRPropertyData.Contains(MP_EmissiveColor));
		TestNotNull(TEXT("Legacy multi-output SDR-only bake retains dimensions"), Size);
		TestNotNull(TEXT("Legacy multi-output SDR-only bake retains samples"), SDRPixels);
		if (Size && SDRPixels && LegacyBlackMultiple.Num() == 1)
		{
			const FIntPoint* PreviousSize = LegacyBlackMultiple[0].PropertySizes.Find(MP_EmissiveColor);
			const TArray<FColor>* PreviousSDR = LegacyBlackMultiple[0].PropertyData.Find(MP_EmissiveColor);
			TestNotNull(TEXT("Legacy multi-output HDR-enabled bake has SDR dimensions for comparison"), PreviousSize);
			TestNotNull(TEXT("Legacy multi-output HDR-enabled bake has SDR samples for comparison"), PreviousSDR);
			if (PreviousSize && PreviousSDR)
			{
				TestEqual(TEXT("Legacy multi-output SDR dimensions do not depend on the global HDR switch"), *Size, *PreviousSize);
				TestEqual(TEXT("Legacy multi-output SDR shrink decision does not depend on the global HDR switch"), SDRPixels->Num(), PreviousSDR->Num());
			}
		}
	}

	Module.SetEmissiveHDR(true);
	FMaterialData LegacySmearBlackSettings = LegacyBlackSettings;
	LegacySmearBlackSettings.bPerformShrinking = false;
	LegacySmearBlackSettings.bPerformBorderSmear = true;
	FBakeOutput LegacySmearBlack;
	Module.BakeMaterials({ &LegacySmearBlackSettings }, { &MeshData }, LegacySmearBlack);
	const TArray<FFloat16Color>* LegacySmearBlackHDR = LegacySmearBlack.HDRPropertyData.Find(MP_EmissiveColor);
	const TArray<FColor>* LegacySmearBlackSDR = LegacySmearBlack.PropertyData.Find(MP_EmissiveColor);
	const FIntPoint* LegacySmearBlackSize = LegacySmearBlack.PropertySizes.Find(MP_EmissiveColor);
	TestNotNull(TEXT("Legacy smear-and-shrink returns raw HDR"), LegacySmearBlackHDR);
	TestNotNull(TEXT("Legacy smear-and-shrink returns SDR"), LegacySmearBlackSDR);
	TestNotNull(TEXT("Legacy smear-and-shrink returns dimensions"), LegacySmearBlackSize);
	if (LegacySmearBlackHDR && LegacySmearBlackSDR && LegacySmearBlackSize)
	{
		TestEqual(TEXT("Legacy smear-and-shrink retains the original raw HDR samples when shrinking is disabled"), LegacySmearBlackHDR->Num(), TextureSize * TextureSize);
		TestEqual(TEXT("Legacy smear-and-shrink reduces constant SDR to one sample when shrinking is disabled"), LegacySmearBlackSDR->Num(), 1);
		TestEqual(TEXT("Legacy smear-and-shrink updates shared dimensions when shrinking is disabled"), *LegacySmearBlackSize, FIntPoint(1, 1));
	}

	FMaterialData LegacyCustomClearSettings = LegacySmearBlackSettings;
	LegacyCustomClearSettings.BackgroundColor = FColor(17, 33, 65, 255);
	for (const bool bReturnHDR : { false, true })
	{
		Module.SetEmissiveHDR(bReturnHDR);
		const auto CheckCustomClear = [this, bReturnHDR, &LegacyCustomClearSettings](const FBakeOutput& Output)
		{
			TestEqual(TEXT("Legacy custom-clear background does not contribute to emissive normalization"), Output.EmissiveScale, 1.0f);
			const FIntPoint* Size = Output.PropertySizes.Find(MP_EmissiveColor);
			const TArray<FColor>* SDRPixels = Output.PropertyData.Find(MP_EmissiveColor);
			TestNotNull(TEXT("Legacy custom-clear bake returns dimensions"), Size);
			TestNotNull(TEXT("Legacy custom-clear bake returns SDR"), SDRPixels);
			if (Size && SDRPixels)
			{
				TestEqual(TEXT("Legacy custom-clear background is filled and constant SDR shrinks"), *Size, FIntPoint(1, 1));
				if (TestEqual(TEXT("Legacy custom-clear SDR contains one sample"), SDRPixels->Num(), 1))
				{
					TestEqual(TEXT("Legacy custom-clear smearing fills every uncovered pixel with black"), (*SDRPixels)[0], FColor::Black);
				}
			}
			TestEqual(TEXT("Legacy custom-clear HDR availability follows the global switch"), Output.HDRPropertyData.Contains(MP_EmissiveColor), bReturnHDR);
			if (const TArray<FFloat16Color>* HDRPixels = Output.HDRPropertyData.Find(MP_EmissiveColor))
			{
				TestEqual(TEXT("Legacy custom-clear HDR retains its original readback size"), HDRPixels->Num(), TextureSize * TextureSize);
				TestTrue(TEXT("Legacy custom-clear HDR retains uncovered pixels"), HDRPixels->Contains(FFloat16Color(LegacyCustomClearSettings.BackgroundColor.ReinterpretAsLinear())));
			}
		};

		FBakeOutput SingleCustomClear;
		Module.BakeMaterials({ &LegacyCustomClearSettings }, { &MeshData }, SingleCustomClear);
		CheckCustomClear(SingleCustomClear);
		TArray<FBakeOutput> MultipleCustomClear;
		Module.BakeMaterials({ &LegacyCustomClearSettings }, { &MeshData }, MultipleCustomClear);
		if (TestEqual(TEXT("Legacy custom-clear multi-output bake returns one result"), MultipleCustomClear.Num(), 1))
		{
			CheckCustomClear(MultipleCustomClear[0]);
		}
	}
	Module.SetEmissiveHDR(true);

	TStrongObjectPtr<UMaterial> GradientEmissiveMaterial(NewHDRTestMaterial(false, true));
	FMaterialData LegacyGradientEmissiveSettings;
	LegacyGradientEmissiveSettings.Material = GradientEmissiveMaterial.Get();
	LegacyGradientEmissiveSettings.PropertySizes.Add(MP_EmissiveColor, FIntPoint(TextureSize, TextureSize));
	LegacyGradientEmissiveSettings.bPerformBorderSmear = true;
	LegacyGradientEmissiveSettings.bPerformShrinking = false;
	LegacyGradientEmissiveSettings.BackgroundColor = FColor::Magenta;
	FBakeOutput LegacyGradientEmissive;
	Module.BakeMaterials({ &LegacyGradientEmissiveSettings }, { &MeshData }, LegacyGradientEmissive);
	const TArray<FFloat16Color>* LegacyGradientEmissiveHDR = LegacyGradientEmissive.HDRPropertyData.Find(MP_EmissiveColor);
	const TArray<FColor>* LegacyGradientEmissiveSDR = LegacyGradientEmissive.PropertyData.Find(MP_EmissiveColor);
	TestNotNull(TEXT("Legacy emissive gradient retains HDR samples"), LegacyGradientEmissiveHDR);
	TestNotNull(TEXT("Legacy emissive gradient retains SDR samples"), LegacyGradientEmissiveSDR);
	if (LegacyGradientEmissiveHDR && LegacyGradientEmissiveSDR)
	{
		const FFloat16Color MagentaClear(FColor::Magenta.ReinterpretAsLinear());
		TestEqual(TEXT("Legacy gradient emissive retains the raw HDR readback shape"), LegacyGradientEmissiveHDR->Num(), TextureSize * TextureSize);
		TestEqual(TEXT("Legacy gradient SDR retains its original dimensions without shrinking"), LegacyGradientEmissiveSDR->Num(), TextureSize * TextureSize);
		TestTrue(TEXT("Legacy gradient HDR preserves original magenta clear pixels"), LegacyGradientEmissiveHDR->Contains(MagentaClear));
		TestFalse(TEXT("Legacy gradient SDR is smeared despite raw HDR retaining clear pixels"), LegacyGradientEmissiveSDR->Contains(FColor::Magenta));
		float MinimumEmissive = MAX_flt;
		float MaximumEmissive = -MAX_flt;
		for (const FFloat16Color& Pixel : *LegacyGradientEmissiveHDR)
		{
			if (Pixel != MagentaClear)
			{
				MinimumEmissive = FMath::Min(MinimumEmissive, Pixel.R.GetFloat());
				MaximumEmissive = FMath::Max(MaximumEmissive, Pixel.R.GetFloat());
			}
		}
		TestTrue(TEXT("Legacy emissive gradient has substantial rendered variation"), MaximumEmissive - MinimumEmissive > 0.05f);
	}

	FMaterialData ExplicitGradientEmissiveSettings = LegacyGradientEmissiveSettings;
	ExplicitGradientEmissiveSettings.PerPropertyOutputMode.Add(MP_EmissiveColor, EMaterialBakeOutputMode::RawHDRAndSDR);
	FBakeOutput ExplicitGradientEmissive;
	Module.BakeMaterials({ &ExplicitGradientEmissiveSettings }, { &MeshData }, ExplicitGradientEmissive);
	CheckHDRData(*this, TEXT("Explicit RawHDRAndSDR gradient emissive"), ExplicitGradientEmissive, MP_EmissiveColor, true);
	const TArray<FFloat16Color>* ExplicitGradientEmissiveHDR = ExplicitGradientEmissive.HDRPropertyData.Find(MP_EmissiveColor);
	const TArray<FColor>* ExplicitGradientEmissiveSDR = ExplicitGradientEmissive.PropertyData.Find(MP_EmissiveColor);
	TestNotNull(TEXT("Explicit RawHDRAndSDR emissive gradient returns HDR samples"), ExplicitGradientEmissiveHDR);
	TestNotNull(TEXT("Explicit RawHDRAndSDR emissive gradient returns SDR samples"), ExplicitGradientEmissiveSDR);
	if (ExplicitGradientEmissiveHDR && ExplicitGradientEmissiveSDR)
	{
		TestTrue(TEXT("Raw HDR-and-SDR preserves the unsmeared HDR clear pixels"), ExplicitGradientEmissiveHDR->Contains(FFloat16Color(FColor::Magenta.ReinterpretAsLinear())));
		TestFalse(TEXT("Raw HDR-and-SDR processes SDR after smearing"), ExplicitGradientEmissiveSDR->Contains(FColor::Magenta));
	}
	Module.SetEmissiveHDR(false);

	FMaterialDataEx GradientSettings;
	GradientSettings.Material = GradientMaterial.Get();
	AddProperty(GradientSettings, RoughnessEx, EMaterialBakeOutputMode::RawHDRAndSDR);
	GradientSettings.bPerformBorderSmear = false;
	GradientSettings.bPerformShrinking = true;
	FBakeOutputEx GradientSingle;
	Module.BakeMaterials({ &GradientSettings }, { &MeshData }, GradientSingle);
	CheckHDRData(*this, TEXT("Gradient single output"), GradientSingle, RoughnessEx, true);
	const TArray<FFloat16Color>* GradientHDR = GradientSingle.HDRPropertyData.Find(RoughnessEx);
	const TArray<FColor>* GradientSDR = GradientSingle.PropertyData.Find(RoughnessEx);
	if (GradientHDR && GradientSDR)
	{
		CheckGradientSamples(*this, TEXT("Single-output gradient"), *GradientHDR, *GradientSDR, FColor::Magenta);
		CheckGradientMapping(*this, TEXT("Single-output gradient"), *GradientHDR, FColor::Magenta);
		TestTrue(TEXT("Varying image retains requested dimensions"), GradientSingle.PropertySizes.FindChecked(RoughnessEx) == FIntPoint(TextureSize, TextureSize));
		TestEqual(TEXT("Single-output SDR retains every pixel"), GradientSDR->Num(), TextureSize * TextureSize);
		TestEqual(TEXT("Single-output raw HDR retains the requested sample count"), GradientHDR->Num(), TextureSize * TextureSize);
	}

	TArray<FBakeOutputEx> GradientMultiple;
	Module.BakeMaterials({ &GradientSettings }, { &MeshData }, GradientMultiple);
	if (TestEqual(TEXT("Gradient multi-output produced one result"), GradientMultiple.Num(), 1))
	{
		CheckHDRData(*this, TEXT("Gradient multi output"), GradientMultiple[0], RoughnessEx, true);
		const TArray<FFloat16Color>* MultiHDR = GradientMultiple[0].HDRPropertyData.Find(RoughnessEx);
		const TArray<FColor>* MultiSDR = GradientMultiple[0].PropertyData.Find(RoughnessEx);
		if (MultiHDR && MultiSDR)
		{
			CheckGradientSamples(*this, TEXT("Multi-output gradient"), *MultiHDR, *MultiSDR, FColor::Magenta);
			CheckGradientMapping(*this, TEXT("Multi-output gradient"), *MultiHDR, FColor::Magenta);
			TestTrue(TEXT("Multi-output HDR and SDR dimensions remain at the requested size"), GradientMultiple[0].PropertySizes.FindChecked(RoughnessEx) == FIntPoint(TextureSize, TextureSize));
			TestEqual(TEXT("Multi-output SDR retains every pixel"), MultiSDR->Num(), TextureSize * TextureSize);
			TestEqual(TEXT("Multi-output HDR retains every pixel"), MultiHDR->Num(), TextureSize * TextureSize);
		}
	}

	const FColor BackgroundA(19, 47, 83, 255);
	const FColor BackgroundB(73, 23, 41, 255);
	FMaterialData SingleRawSettings;
	SingleRawSettings.Material = GradientMaterial.Get();
	AddProperty(SingleRawSettings, MP_Roughness, EMaterialBakeOutputMode::RawHDRAndSDR);
	SingleRawSettings.bPerformBorderSmear = false;
	SingleRawSettings.bPerformShrinking = false;
	SingleRawSettings.BackgroundColor = BackgroundA;
	FBakeOutput SingleRaw;
	Module.BakeMaterials({ &SingleRawSettings }, { &MeshData }, SingleRaw);
	CheckHDRData(*this, TEXT("Single raw borders"), SingleRaw, MP_Roughness, true);

	FMaterialData SingleSmearedSettings = SingleRawSettings;
	SingleSmearedSettings.bPerformBorderSmear = true;
	FBakeOutput SingleSmeared;
	Module.BakeMaterials({ &SingleSmearedSettings }, { &MeshData }, SingleSmeared);
	CheckHDRData(*this, TEXT("Single smeared borders"), SingleSmeared, MP_Roughness, true);
	const TArray<FFloat16Color>* SingleRawHDR = SingleRaw.HDRPropertyData.Find(MP_Roughness);
	const TArray<FFloat16Color>* SingleSmearedHDR = SingleSmeared.HDRPropertyData.Find(MP_Roughness);
	const TArray<FColor>* SingleSmearedSDR = SingleSmeared.PropertyData.Find(MP_Roughness);
	if (SingleRawHDR && SingleSmearedHDR && SingleSmearedSDR)
	{
		const bool bRawHasClear = SingleRawHDR->ContainsByPredicate([BackgroundA](const FFloat16Color& Pixel)
		{
			return IsExpectedHDRBackground(Pixel, BackgroundA);
		});
		TestTrue(TEXT("Single-output HDR readback contains the requested non-default clear sentinel"), bRawHasClear);
		const bool bSmearedHDRHasClear = SingleSmearedHDR->ContainsByPredicate([BackgroundA](const FFloat16Color& Pixel)
		{
			return IsExpectedHDRBackground(Pixel, BackgroundA);
		});
		const FFloat16Color ExpectedClear(BackgroundA.ReinterpretAsLinear());
		TestTrue(TEXT("GPU clearing and CPU float16 background conversion agree exactly"), SingleRawHDR->Contains(ExpectedClear));
		TestTrue(TEXT("Raw HDR remains untouched when SDR border smearing is enabled"), bSmearedHDRHasClear && *SingleRawHDR == *SingleSmearedHDR);
		TestFalse(TEXT("Single-output SDR smear fills every clear sentinel"), SingleSmearedSDR->Contains(BackgroundA));
		CheckGradientSamples(*this, TEXT("Single-output smeared SDR gradient"), *SingleSmearedHDR, *SingleSmearedSDR, BackgroundA);
		TestTrue(TEXT("Raw HDR samples remain unchanged by SDR processing"), AreRenderedPixelsNear(*SingleRawHDR, *SingleSmearedHDR, BackgroundA));
	}

	FMaterialDataEx MultiRawSettings;
	MultiRawSettings.Material = GradientMaterial.Get();
	AddProperty(MultiRawSettings, RoughnessEx, EMaterialBakeOutputMode::RawHDRAndSDR);
	MultiRawSettings.bPerformBorderSmear = false;
	MultiRawSettings.bPerformShrinking = false;
	MultiRawSettings.BackgroundColor = BackgroundA;
	TArray<FBakeOutputEx> MultiRawOutputs;
	Module.BakeMaterials({ &MultiRawSettings }, { &MeshData }, MultiRawOutputs);
	FMaterialDataEx MultiSmearedSettings = MultiRawSettings;
	MultiSmearedSettings.bPerformBorderSmear = true;
	TArray<FBakeOutputEx> MultiSmearedOutputs;
	Module.BakeMaterials({ &MultiSmearedSettings }, { &MeshData }, MultiSmearedOutputs);
	if (TestEqual(TEXT("Multi-output raw HDR result exists"), MultiRawOutputs.Num(), 1)
		&& TestEqual(TEXT("Multi-output smeared HDR result exists"), MultiSmearedOutputs.Num(), 1))
	{
		CheckHDRData(*this, TEXT("Multi raw borders"), MultiRawOutputs[0], RoughnessEx, true);
		CheckHDRData(*this, TEXT("Multi smeared borders"), MultiSmearedOutputs[0], RoughnessEx, true);
		const TArray<FFloat16Color>* RawHDR = MultiRawOutputs[0].HDRPropertyData.Find(RoughnessEx);
		const TArray<FFloat16Color>* SmearedHDR = MultiSmearedOutputs[0].HDRPropertyData.Find(RoughnessEx);
		const TArray<FColor>* SmearedSDR = MultiSmearedOutputs[0].PropertyData.Find(RoughnessEx);
		if (RawHDR && SmearedHDR && SmearedSDR)
		{
			TestTrue(TEXT("Multi-output HDR clear uses requested non-default sentinel"), RawHDR->ContainsByPredicate([BackgroundA](const FFloat16Color& Pixel)
			{
				return IsExpectedHDRBackground(Pixel, BackgroundA);
			}));
			TestTrue(TEXT("Multi-output raw HDR retains the clear sentinel during SDR smearing"), SmearedHDR->ContainsByPredicate([BackgroundA](const FFloat16Color& Pixel)
			{
				return IsExpectedHDRBackground(Pixel, BackgroundA);
			}) && *RawHDR == *SmearedHDR);
			TestFalse(TEXT("Multi-output SDR smear removes the clear sentinel"), SmearedSDR->Contains(BackgroundA));
			CheckGradientSamples(*this, TEXT("Multi-output smeared gradient"), *SmearedHDR, *SmearedSDR, BackgroundA);
			TestTrue(TEXT("Multi-output raw HDR samples remain unchanged by SDR processing"), AreRenderedPixelsNear(*RawHDR, *SmearedHDR, BackgroundA));
		}
	}

	const auto CheckHDRBorderOutput = [this, BackgroundA](const FString& Label, const auto& Output, const auto& Property, const TArray<FFloat16Color>& RawPixels)
	{
		CheckHDRData(*this, Label, Output, Property, false);
		if (const TArray<FFloat16Color>* Pixels = Output.HDRPropertyData.Find(Property))
		{
			TestFalse(*(Label + TEXT(" fills the HDR clear sentinel")), Pixels->ContainsByPredicate([BackgroundA](const FFloat16Color& Pixel)
			{
				return IsExpectedHDRBackground(Pixel, BackgroundA);
			}));
			TestTrue(*(Label + TEXT(" preserves rendered samples within float16 tolerance")), AreRenderedPixelsNear(RawPixels, *Pixels, BackgroundA));
		}
	};
	FMaterialData SingleHDRBorderSettings = SingleSmearedSettings;
	SingleHDRBorderSettings.PerPropertyOutputMode.Add(MP_Roughness, EMaterialBakeOutputMode::HDR);
	FBakeOutput SingleHDRBorderOutput;
	Module.BakeMaterials({ &SingleHDRBorderSettings }, { &MeshData }, SingleHDRBorderOutput);
	if (SingleRawHDR)
	{
		CheckHDRBorderOutput(TEXT("Single-output HDR-only smearing"), SingleHDRBorderOutput, MP_Roughness, *SingleRawHDR);
	}
	FMaterialDataEx MultiHDRBorderSettings = MultiSmearedSettings;
	MultiHDRBorderSettings.PerPropertyOutputMode.Add(RoughnessEx, EMaterialBakeOutputMode::HDR);
	TArray<FBakeOutputEx> MultiHDRBorderOutputs;
	Module.BakeMaterials({ &MultiHDRBorderSettings }, { &MeshData }, MultiHDRBorderOutputs);
	if (TestEqual(TEXT("HDR-only smearing produces one multi-output result"), MultiHDRBorderOutputs.Num(), 1) && SingleRawHDR)
	{
		CheckHDRBorderOutput(TEXT("Multi-output HDR-only smearing"), MultiHDRBorderOutputs[0], RoughnessEx, *SingleRawHDR);
	}

	MultiRawSettings.BackgroundColor = BackgroundB;
	TArray<FBakeOutputEx> ChangedBackgroundOutputs;
	Module.BakeMaterials({ &MultiRawSettings }, { &MeshData }, ChangedBackgroundOutputs);
	if (TestEqual(TEXT("Changed-background pooled output exists"), ChangedBackgroundOutputs.Num(), 1))
	{
		CheckHDRData(*this, TEXT("Changed pooled background"), ChangedBackgroundOutputs[0], RoughnessEx, true);
		const TArray<FFloat16Color>* ChangedHDR = ChangedBackgroundOutputs[0].HDRPropertyData.Find(RoughnessEx);
		if (ChangedHDR)
		{
			TestTrue(TEXT("Pooled render target readback uses new background instead of stale clear color"), ChangedHDR->ContainsByPredicate([BackgroundB](const FFloat16Color& Pixel)
			{
				return IsExpectedHDRBackground(Pixel, BackgroundB);
			}));
			TestFalse(TEXT("New background readback does not retain previous sentinel"), ChangedHDR->ContainsByPredicate([BackgroundA](const FFloat16Color& Pixel)
			{
				return IsExpectedHDRBackground(Pixel, BackgroundA);
			}));
		}
	}
	MultiRawSettings.bPerformBorderSmear = true;
	TArray<FBakeOutputEx> ChangedBackgroundSmearedOutputs;
	Module.BakeMaterials({ &MultiRawSettings }, { &MeshData }, ChangedBackgroundSmearedOutputs);
	if (TestEqual(TEXT("Changed-background smeared output exists"), ChangedBackgroundSmearedOutputs.Num(), 1))
	{
		CheckHDRData(*this, TEXT("Changed background smear"), ChangedBackgroundSmearedOutputs[0], RoughnessEx, true);
		const TArray<FFloat16Color>* ChangedSmearedHDR = ChangedBackgroundSmearedOutputs[0].HDRPropertyData.Find(RoughnessEx);
		const TArray<FColor>* ChangedSmearedSDR = ChangedBackgroundSmearedOutputs[0].PropertyData.Find(RoughnessEx);
		if (ChangedSmearedHDR && ChangedSmearedSDR)
		{
			TestTrue(TEXT("Multi-output raw HDR retains the changed clear sentinel during SDR smearing"), ChangedSmearedHDR->ContainsByPredicate([BackgroundB](const FFloat16Color& Pixel)
			{
				return IsExpectedHDRBackground(Pixel, BackgroundB);
			}));
			TestFalse(TEXT("Multi-output SDR smear fills changed clear sentinel"), ChangedSmearedSDR->Contains(BackgroundB));
			CheckGradientSamples(*this, TEXT("Changed-background smeared gradient"), *ChangedSmearedHDR, *ChangedSmearedSDR, BackgroundB);
		}
	}

	Module.SetEmissiveHDR(false);
	Module.ReleaseResources();
	return;
}

void UMaterialBakingHDRValidationTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::MaterialBaking::HDRTests;

	FMaterialBakingTestMesh TestMesh;
	FMeshData& MeshData = TestMesh.MeshData;
	TStrongObjectPtr<UMaterial> Material(NewHDRTestMaterial(false));
	IMaterialBakingModule& Module = FModuleManager::LoadModuleChecked<IMaterialBakingModule>(TEXT("MaterialBaking"));
	Module.SetLinearBake(true);
	Module.SetEmissiveHDR(false);

	FMaterialData InvalidLegacy;
	InvalidLegacy.Material = Material.Get();
	InvalidLegacy.PropertySizes.Add(MP_BaseColor, FIntPoint(TextureSize, TextureSize));
	InvalidLegacy.PerPropertyOutputMode.Add(MP_BaseColor, static_cast<EMaterialBakeOutputMode>(MAX_uint8));
	FBakeOutput RejectedLegacy;
	RejectedLegacy.PropertyData.Add(MP_Normal);
	AddExpectedError(TEXT("Unsupported material bake output mode"), 2);
	Module.BakeMaterials({ &InvalidLegacy }, { &MeshData }, RejectedLegacy);
	TestTrue(TEXT("Rejected legacy single-output request resets its output"), RejectedLegacy.PropertyData.IsEmpty() && RejectedLegacy.PropertySizes.IsEmpty() && RejectedLegacy.HDRPropertyData.IsEmpty());

	FMaterialDataEx InvalidExtended;
	InvalidExtended.Material = Material.Get();
	InvalidExtended.PropertySizes.Add(BaseColorEx, FIntPoint(TextureSize, TextureSize));
	InvalidExtended.PerPropertyOutputMode.Add(BaseColorEx, static_cast<EMaterialBakeOutputMode>(MAX_uint8));
	TArray<FBakeOutputEx> RejectedExtended;
	RejectedExtended.Emplace();
	RejectedExtended[0].PropertyData.Add(BaseColorEx);
	Module.BakeMaterials({ &InvalidExtended }, { &MeshData }, RejectedExtended);
	TestTrue(TEXT("Rejected extended multi-output request resets its output list"), RejectedExtended.IsEmpty());

	FMaterialData LegacyMismatchA;
	FMaterialData LegacyMismatchB;
	LegacyMismatchA.Material = Material.Get();
	LegacyMismatchB.Material = Material.Get();
	LegacyMismatchA.PropertySizes.Add(MP_BaseColor, FIntPoint(TextureSize, TextureSize));
	LegacyMismatchA.PropertySizes.Add(MP_Roughness, FIntPoint(TextureSize, TextureSize));
	LegacyMismatchB.PropertySizes.Add(MP_BaseColor, FIntPoint(TextureSize, TextureSize));
	LegacyMismatchA.PerPropertyOutputMode.Add(MP_BaseColor, EMaterialBakeOutputMode::HDR);
	LegacyMismatchB.PerPropertyOutputMode.Add(MP_BaseColor, EMaterialBakeOutputMode::SDR);
	FBakeOutput RejectedMixedLegacy;
	RejectedMixedLegacy.PropertyData.Add(MP_Normal);
	AddExpectedError(TEXT("Single-output material bakes require matching effective output modes for"), 2);
	Module.BakeMaterials({ &LegacyMismatchA, &LegacyMismatchB }, { &MeshData, &MeshData }, RejectedMixedLegacy);
	TestTrue(TEXT("Legacy shared-target output-mode mismatch resets single output"), RejectedMixedLegacy.PropertyData.IsEmpty() && RejectedMixedLegacy.PropertySizes.IsEmpty());

	FMaterialDataEx ExtendedMismatchA;
	FMaterialDataEx ExtendedMismatchB;
	ExtendedMismatchA.Material = Material.Get();
	ExtendedMismatchB.Material = Material.Get();
	ExtendedMismatchA.PropertySizes.Add(BaseColorEx, FIntPoint(TextureSize, TextureSize));
	ExtendedMismatchA.PropertySizes.Add(RoughnessEx, FIntPoint(TextureSize, TextureSize));
	ExtendedMismatchB.PropertySizes.Add(BaseColorEx, FIntPoint(TextureSize, TextureSize));
	ExtendedMismatchA.PerPropertyOutputMode.Add(BaseColorEx, EMaterialBakeOutputMode::HDR);
	ExtendedMismatchB.PerPropertyOutputMode.Add(BaseColorEx, EMaterialBakeOutputMode::SDR);
	FBakeOutputEx RejectedMixedExtended;
	RejectedMixedExtended.PropertyData.Add(BaseColorEx);
	Module.BakeMaterials({ &ExtendedMismatchA, &ExtendedMismatchB }, { &MeshData, &MeshData }, RejectedMixedExtended);
	TestTrue(TEXT("Extended shared-target output-mode mismatch resets single output"), RejectedMixedExtended.PropertyData.IsEmpty() && RejectedMixedExtended.PropertySizes.IsEmpty());

	FMaterialDataEx SameEffectiveA;
	FMaterialDataEx SameEffectiveB;
	SameEffectiveA.Material = Material.Get();
	SameEffectiveB.Material = Material.Get();
	SameEffectiveA.PropertySizes.Add(BaseColorEx, FIntPoint(TextureSize, TextureSize));
	SameEffectiveB.PropertySizes.Add(BaseColorEx, FIntPoint(TextureSize, TextureSize));
	SameEffectiveB.PerPropertyOutputMode.Add(BaseColorEx, EMaterialBakeOutputMode::SDR);
	SameEffectiveB.PerPropertyOutputMode.Add(RoughnessEx, EMaterialBakeOutputMode::HDR);
	FBakeOutputEx AcceptedSameEffective;
	Module.BakeMaterials({ &SameEffectiveA, &SameEffectiveB }, { &MeshData, &MeshData }, AcceptedSameEffective);
	TestTrue(TEXT("Missing legacy default and explicit SDR agree despite unused map entries"), AcceptedSameEffective.PropertySizes.Contains(BaseColorEx));
	TestTrue(TEXT("Accepted same-effective-mode bake returns the SDR representation"), AcceptedSameEffective.PropertyData.Contains(BaseColorEx));
	TestFalse(TEXT("Accepted same-effective-mode bake does not return HDR"), AcceptedSameEffective.HDRPropertyData.Contains(BaseColorEx));

	FMaterialBakingTestMesh FirstContributionMesh;
	FMaterialBakingTestMesh SubsetContributionMesh;
	FMaterialBakingTestMesh* ContributionMeshes[] = { &FirstContributionMesh, &SubsetContributionMesh };
	// Disjoint UV regions let us verify each material's contribution without depending on draw order.
	for (FMaterialBakingTestMesh* ContributionMesh : ContributionMeshes)
	{
		FStaticMeshAttributes Attributes(ContributionMesh->MeshDescription);
		TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
		const float OffsetY = ContributionMesh == &SubsetContributionMesh ? 0.5f : 0.0f;
		for (const FVertexInstanceID Instance : ContributionMesh->MeshDescription.VertexInstances().GetElementIDs())
		{
			FVector2f UV = UVs.Get(Instance, 1);
			UV.Y = UV.Y * 0.5f + OffsetY;
			UVs.Set(Instance, 1, UV);
		}
	}

	TStrongObjectPtr<UMaterial> SubsetMaterial(NewHDRTestMaterial(false, false, FLinearColor(1.0f, 6.0f, 2.0f, 1.0f)));
	const auto ConfigureSubsetSettings = [&Material, &SubsetMaterial](auto& First, auto& Subset, auto& Empty, const auto& BaseColorProperty, const auto& EmissiveProperty)
	{
		First.Material = Material.Get();
		First.bPerformBorderSmear = false;
		First.bPerformShrinking = false;
		AddProperty(First, BaseColorProperty, EMaterialBakeOutputMode::HDR);
		AddProperty(First, EmissiveProperty, EMaterialBakeOutputMode::HDR);
		Subset = First;
		Subset.Material = SubsetMaterial.Get();
		Subset.PropertySizes.Remove(BaseColorProperty);
		Subset.PerPropertyOutputMode.Add(BaseColorProperty, EMaterialBakeOutputMode::SDR);
		Empty = First;
		Empty.PropertySizes.Reset();
		Empty.PerPropertyOutputMode.Add(EmissiveProperty, EMaterialBakeOutputMode::SDR);
	};
	const auto CheckSubsetOutput = [this](const FString& Label, const auto& Output, const auto& BaseColorProperty, const auto& EmissiveProperty)
	{
		const bool bHasBaseColor = CheckHDRData(*this, Label + TEXT(" base color"), Output, BaseColorProperty, false);
		const bool bHasEmissive = CheckHDRData(*this, Label + TEXT(" emissive"), Output, EmissiveProperty, false);
		TestEqual(*(Label + TEXT(" retains both outputs defined by the first material")), Output.PropertySizes.Num(), 2);
		if (!bHasBaseColor || !bHasEmissive)
		{
			return;
		}
		const bool bHasBaseColorSize = TestEqual(*(Label + TEXT(" base-color dimensions")), Output.PropertySizes.FindChecked(BaseColorProperty), FIntPoint(TextureSize, TextureSize));
		const bool bHasEmissiveSize = TestEqual(*(Label + TEXT(" emissive dimensions")), Output.PropertySizes.FindChecked(EmissiveProperty), FIntPoint(TextureSize, TextureSize));
		if (!bHasBaseColorSize || !bHasEmissiveSize)
		{
			return;
		}

		const TArray<FFloat16Color>& BaseColorPixels = Output.HDRPropertyData.FindChecked(BaseColorProperty);
		const TArray<FFloat16Color>& EmissivePixels = Output.HDRPropertyData.FindChecked(EmissiveProperty);
		const int32 FirstSampleIndex = (TextureSize / 4) * TextureSize + TextureSize / 4;
		const int32 SubsetSampleIndex = (TextureSize * 3 / 4) * TextureSize + TextureSize / 4;
		TestTrue(*(Label + TEXT(" first material contributes base color")), BaseColorPixels[FirstSampleIndex].GetFloats().Equals(FLinearColor(0.5f, 0.5f, 0.5f, 1.0f), GradientTolerance));
		TestTrue(*(Label + TEXT(" subset leaves its unrequested base-color region clear")), BaseColorPixels[SubsetSampleIndex] == FFloat16Color(FLinearColor(1.0f, 0.0f, 1.0f, 1.0f)));
		TestTrue(*(Label + TEXT(" first material contributes emissive")), EmissivePixels[FirstSampleIndex].GetFloats().Equals(FLinearColor(4.0f, 2.0f, 3.0f, 1.0f), GradientTolerance));
		TestTrue(*(Label + TEXT(" subset material contributes emissive")), EmissivePixels[SubsetSampleIndex].GetFloats().Equals(FLinearColor(1.0f, 6.0f, 2.0f, 1.0f), GradientTolerance));
	};

	FMaterialData LegacyFirst;
	FMaterialData LegacySubset;
	FMaterialData LegacyEmpty;
	ConfigureSubsetSettings(LegacyFirst, LegacySubset, LegacyEmpty, MP_BaseColor, MP_EmissiveColor);
	FBakeOutput AcceptedLegacySubset;
	Module.BakeMaterials({ &LegacyFirst, &LegacySubset, &LegacyEmpty }, { &FirstContributionMesh.MeshData, &SubsetContributionMesh.MeshData, &FirstContributionMesh.MeshData }, AcceptedLegacySubset);
	CheckSubsetOutput(TEXT("Legacy subset and empty contributors"), AcceptedLegacySubset, MP_BaseColor, MP_EmissiveColor);

	FMaterialDataEx ExtendedFirst;
	FMaterialDataEx ExtendedSubset;
	FMaterialDataEx ExtendedEmpty;
	ConfigureSubsetSettings(ExtendedFirst, ExtendedSubset, ExtendedEmpty, BaseColorEx, EmissiveEx);
	FBakeOutputEx AcceptedExtendedSubset;
	Module.BakeMaterials({ &ExtendedFirst, &ExtendedSubset, &ExtendedEmpty }, { &FirstContributionMesh.MeshData, &SubsetContributionMesh.MeshData, &FirstContributionMesh.MeshData }, AcceptedExtendedSubset);
	CheckSubsetOutput(TEXT("Extended subset and empty contributors"), AcceptedExtendedSubset, BaseColorEx, EmissiveEx);

	Module.SetEmissiveHDR(false);
	Module.ReleaseResources();
	return;
}

void UMaterialBakingDimensionValidationTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::MaterialBaking::HDRTests;

	const int32 MaxBakeTextureSize = IMaterialBakingModule::GetMaxBakeTextureSize();
	if (!TestTrue(TEXT("The public material bake size limit is positive and permits an over-limit test value"), MaxBakeTextureSize > 0 && MaxBakeTextureSize < MAX_int32))
	{
		return;
	}

	struct FInvalidSizeCase
	{
		const TCHAR* Name;
		FIntPoint Size;
	};
	const FInvalidSizeCase InvalidSizes[] =
	{
		{ TEXT("zero width"), FIntPoint(0, 1) },
		{ TEXT("negative width"), FIntPoint(-1, 1) },
		{ TEXT("zero height"), FIntPoint(1, 0) },
		{ TEXT("negative height"), FIntPoint(1, -1) },
		{ TEXT("width above maximum"), FIntPoint(MaxBakeTextureSize + 1, 1) },
		{ TEXT("height above maximum"), FIntPoint(1, MaxBakeTextureSize + 1) },
		{ TEXT("MAX_int32 width"), FIntPoint(MAX_int32, 1) },
		{ TEXT("MAX_int32 height"), FIntPoint(1, MAX_int32) },
	};
	const EMaterialBakeOutputMode OutputModes[] = { EMaterialBakeOutputMode::SDR, EMaterialBakeOutputMode::HDR, EMaterialBakeOutputMode::RawHDRAndSDR };
	const TCHAR* OutputModeNames[] = { TEXT("SDR"), TEXT("HDR"), TEXT("RawHDRAndSDR") };
	AddExpectedError(TEXT("Invalid material bake size"), 108);

	TStrongObjectPtr<UMaterial> Material(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
	if (!TestNotNull(TEXT("A transient uncompiled material is available"), Material.Get()))
	{
		return;
	}
	// Deliberately do not call PostEditChange or finish compilation: invalid dimensions must be rejected before material resources are needed.
	FMeshData MeshData;
	IMaterialBakingModule& Module = FModuleManager::LoadModuleChecked<IMaterialBakingModule>(TEXT("MaterialBaking"));

	FMaterialData LegacySettings;
	LegacySettings.Material = Material.Get();
	FMaterialDataEx ExtendedSettings;
	ExtendedSettings.Material = Material.Get();
	FBakeOutput LegacySingle;
	FBakeOutputEx ExtendedSingle;
	TArray<FBakeOutput> LegacyMultiple;
	TArray<FBakeOutputEx> ExtendedMultiple;

	for (int32 ModeIndex = 0; ModeIndex < UE_ARRAY_COUNT(OutputModes); ++ModeIndex)
	{
		const EMaterialBakeOutputMode OutputMode = OutputModes[ModeIndex];
		LegacySettings.PerPropertyOutputMode.Add(MP_BaseColor, OutputMode);
		ExtendedSettings.PerPropertyOutputMode.Add(FMaterialPropertyEx(MP_BaseColor), OutputMode);

		for (const FInvalidSizeCase& InvalidSize : InvalidSizes)
		{
			const FString Label = FString::Printf(TEXT("%s %s (%d x %d)"), OutputModeNames[ModeIndex], InvalidSize.Name, InvalidSize.Size.X, InvalidSize.Size.Y);
			LegacySettings.PropertySizes.Add(MP_BaseColor, InvalidSize.Size);
			ExtendedSettings.PropertySizes.Add(FMaterialPropertyEx(MP_BaseColor), InvalidSize.Size);

			SeedStaleOutput(LegacySingle, MP_BaseColor);
			Module.BakeMaterials({ &LegacySettings }, { &MeshData }, LegacySingle);
			TestOutputIsEmpty(*this, Label + TEXT(" legacy single"), LegacySingle);

			LegacyMultiple.Reset();
			LegacyMultiple.Emplace();
			SeedStaleOutput(LegacyMultiple[0], MP_BaseColor);
			const FBakeOutput PreviousLegacyOutput = LegacyMultiple[0];
			Module.BakeMaterials({ &LegacySettings }, { &MeshData }, LegacyMultiple);
			if (TestEqual(*(Label + TEXT(" legacy multi appends no rejected results")), LegacyMultiple.Num(), 1))
			{
				TestOutputIsUnchanged(*this, Label + TEXT(" legacy multi rejection"), LegacyMultiple[0], PreviousLegacyOutput);
			}

			SeedStaleOutput(ExtendedSingle, FMaterialPropertyEx(MP_BaseColor));
			Module.BakeMaterials({ &ExtendedSettings }, { &MeshData }, ExtendedSingle);
			TestOutputIsEmpty(*this, Label + TEXT(" extended single"), ExtendedSingle);

			ExtendedMultiple.Reset();
			ExtendedMultiple.Emplace();
			SeedStaleOutput(ExtendedMultiple[0], FMaterialPropertyEx(MP_BaseColor));
			Module.BakeMaterials({ &ExtendedSettings }, { &MeshData }, ExtendedMultiple);
			TestTrue(*(Label + TEXT(" extended multi clears stale output entries")), ExtendedMultiple.IsEmpty());
		}
	}

	// A valid first entry must not begin rendering before the invalid second entry is checked.
	// Mesh settings intentionally match the material-settings cardinality for all four public overloads.
	FMaterialData LegacyValid;
	FMaterialData LegacyInvalid;
	LegacyValid.Material = Material.Get();
	LegacyInvalid.Material = Material.Get();
	FMaterialDataEx ExtendedValid;
	FMaterialDataEx ExtendedInvalid;
	ExtendedValid.Material = Material.Get();
	ExtendedInvalid.Material = Material.Get();
	TArray<FMeshData*> BatchMeshSettings = { &MeshData, &MeshData };
	const FIntPoint ValidSkinnySize(1, 1);
	const FIntPoint InvalidBatchSize(1, 0);
	const FString BatchLabel(TEXT("Mixed valid/invalid two-item batch"));
	FBakeOutput MixedLegacySingle;
	FBakeOutputEx MixedExtendedSingle;
	TArray<FBakeOutput> MixedLegacyMultiple;
	TArray<FBakeOutputEx> MixedExtendedMultiple;

	for (int32 ModeIndex = 0; ModeIndex < UE_ARRAY_COUNT(OutputModes); ++ModeIndex)
	{
		const EMaterialBakeOutputMode OutputMode = OutputModes[ModeIndex];
		LegacyValid.PropertySizes.Add(MP_BaseColor, ValidSkinnySize);
		LegacyInvalid.PropertySizes.Add(MP_BaseColor, InvalidBatchSize);
		LegacyValid.PerPropertyOutputMode.Add(MP_BaseColor, OutputMode);
		LegacyInvalid.PerPropertyOutputMode.Add(MP_BaseColor, OutputMode);
		ExtendedValid.PropertySizes.Add(FMaterialPropertyEx(MP_BaseColor), ValidSkinnySize);
		ExtendedInvalid.PropertySizes.Add(FMaterialPropertyEx(MP_BaseColor), InvalidBatchSize);
		ExtendedValid.PerPropertyOutputMode.Add(FMaterialPropertyEx(MP_BaseColor), OutputMode);
		ExtendedInvalid.PerPropertyOutputMode.Add(FMaterialPropertyEx(MP_BaseColor), OutputMode);
		const FString Label = FString::Printf(TEXT("%s %s"), OutputModeNames[ModeIndex], *BatchLabel);

		SeedStaleOutput(MixedLegacySingle, MP_BaseColor);
		Module.BakeMaterials({ &LegacyValid, &LegacyInvalid }, BatchMeshSettings, MixedLegacySingle);
		TestOutputIsEmpty(*this, Label + TEXT(" legacy single"), MixedLegacySingle);

		MixedLegacyMultiple.Reset();
		MixedLegacyMultiple.Emplace();
		SeedStaleOutput(MixedLegacyMultiple[0], MP_BaseColor);
		const FBakeOutput PreviousLegacyOutput = MixedLegacyMultiple[0];
		Module.BakeMaterials({ &LegacyValid, &LegacyInvalid }, BatchMeshSettings, MixedLegacyMultiple);
		if (TestEqual(*(Label + TEXT(" legacy multi appends no partial batch results")), MixedLegacyMultiple.Num(), 1))
		{
			TestOutputIsUnchanged(*this, Label + TEXT(" legacy multi batch rejection"), MixedLegacyMultiple[0], PreviousLegacyOutput);
		}

		SeedStaleOutput(MixedExtendedSingle, FMaterialPropertyEx(MP_BaseColor));
		Module.BakeMaterials({ &ExtendedValid, &ExtendedInvalid }, BatchMeshSettings, MixedExtendedSingle);
		TestOutputIsEmpty(*this, Label + TEXT(" extended single"), MixedExtendedSingle);

		MixedExtendedMultiple.Reset();
		MixedExtendedMultiple.Emplace();
		SeedStaleOutput(MixedExtendedMultiple[0], FMaterialPropertyEx(MP_BaseColor));
		Module.BakeMaterials({ &ExtendedValid, &ExtendedInvalid }, BatchMeshSettings, MixedExtendedMultiple);
		TestTrue(*(Label + TEXT(" extended multi clears the entire batch output")), MixedExtendedMultiple.IsEmpty());
	}

	FMaterialData LinearCorrected;
	LinearCorrected.Material = Material.Get();
	LinearCorrected.PropertySizes.Add(MP_Roughness, FIntPoint(1, 1));
	LinearCorrected.LinearBakeMode = EMaterialBakeLinearMode::Corrected;
	FMaterialData LinearHistorical = LinearCorrected;
	LinearHistorical.LinearBakeMode = EMaterialBakeLinearMode::Legacy;
	AddExpectedError(TEXT("Single-output material bakes require matching effective color spaces"), 1);
	FBakeOutput RejectedLinearMismatch;
	Module.BakeMaterials({ &LinearCorrected, &LinearHistorical }, BatchMeshSettings, RejectedLinearMismatch);
	TestOutputIsEmpty(*this, TEXT("Incompatible linear policies reject before compiling or rendering"), RejectedLinearMismatch);

	FMaterialData SharedOutputs;
	SharedOutputs.Material = Material.Get();
	SharedOutputs.PropertySizes.Add(MP_BaseColor, FIntPoint(1, 1));
	SharedOutputs.PropertySizes.Add(MP_Roughness, FIntPoint(1, 1));
	FMaterialDataEx ExtendedSharedOutputs;
	ExtendedSharedOutputs.Material = Material.Get();
	ExtendedSharedOutputs.PropertySizes.Add(BaseColorEx, FIntPoint(1, 1));
	ExtendedSharedOutputs.PropertySizes.Add(RoughnessEx, FIntPoint(1, 1));
	struct FInvalidContributorCase
	{
		const TCHAR* Name;
		EMaterialProperty Property;
		FIntPoint Size;
	};
	const FInvalidContributorCase InvalidContributors[] =
	{
		{ TEXT("subset size mismatch"), MP_Roughness, FIntPoint(2, 1) },
		{ TEXT("property absent from the first material"), MP_Normal, FIntPoint(1, 1) },
	};
	AddExpectedError(TEXT("Single-output material bakes require requested properties and sizes to match the first material"), 4);
	for (const FInvalidContributorCase& InvalidContributor : InvalidContributors)
	{
		FMaterialData Contributor = SharedOutputs;
		Contributor.PropertySizes.Reset();
		Contributor.PropertySizes.Add(InvalidContributor.Property, InvalidContributor.Size);
		FBakeOutput RejectedContributor;
		SeedStaleOutput(RejectedContributor, MP_BaseColor);
		Module.BakeMaterials({ &SharedOutputs, &Contributor }, BatchMeshSettings, RejectedContributor);
		TestOutputIsEmpty(*this, FString(InvalidContributor.Name) + TEXT(" legacy rejection"), RejectedContributor);

		FMaterialDataEx ExtendedContributor = ExtendedSharedOutputs;
		ExtendedContributor.PropertySizes.Reset();
		ExtendedContributor.PropertySizes.Add(FMaterialPropertyEx(InvalidContributor.Property), InvalidContributor.Size);
		FBakeOutputEx RejectedExtendedContributor;
		SeedStaleOutput(RejectedExtendedContributor, BaseColorEx);
		Module.BakeMaterials({ &ExtendedSharedOutputs, &ExtendedContributor }, BatchMeshSettings, RejectedExtendedContributor);
		TestOutputIsEmpty(*this, FString(InvalidContributor.Name) + TEXT(" extended rejection"), RejectedExtendedContributor);
	}

	return;
}

void UMaterialBakingHDRReadbackFailureRecoveryTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::MaterialBaking::HDRTests;

	FMaterialBakingTestMesh TestMesh;
	FMeshData& MeshData = TestMesh.MeshData;
	TStrongObjectPtr<UMaterial> MaterialA(NewHDRTestMaterial(false));
	TStrongObjectPtr<UMaterial> MaterialB(NewHDRTestMaterial(true));
	IMaterialBakingModule& Module = FModuleManager::LoadModuleChecked<IMaterialBakingModule>(TEXT("MaterialBaking"));
	Module.SetLinearBake(true);
	Module.SetEmissiveHDR(false);

	FMaterialBakingTestAccess::SetReadbackFailureForTests(false);
	ON_SCOPE_EXIT
	{
		FMaterialBakingTestAccess::SetReadbackFailureForTests(false);
	};

	FMaterialData LegacyDefault;
	AddStandardProperties(LegacyDefault, MaterialA.Get());
	LegacyDefault.PerPropertyOutputMode.Reset();
	FMaterialData LegacyHDRA;
	FMaterialData LegacyHDRB;
	AddStandardProperties(LegacyHDRA, MaterialA.Get());
	AddStandardProperties(LegacyHDRB, MaterialB.Get());
	LegacyHDRA.PerPropertyOutputMode.Add(MP_BaseColor, EMaterialBakeOutputMode::HDR);
	LegacyHDRA.PerPropertyOutputMode.Add(MP_EmissiveColor, EMaterialBakeOutputMode::HDR);
	LegacyHDRB.PerPropertyOutputMode.Add(MP_BaseColor, EMaterialBakeOutputMode::HDR);
	LegacyHDRB.PerPropertyOutputMode.Add(MP_EmissiveColor, EMaterialBakeOutputMode::HDR);
	FMaterialDataEx ExtendedDual;
	AddStandardProperties(ExtendedDual, MaterialA.Get());
	FMaterialDataEx ExtendedDualA;
	FMaterialDataEx ExtendedDualB;
	AddStandardProperties(ExtendedDualA, MaterialA.Get());
	AddStandardProperties(ExtendedDualB, MaterialB.Get());

	const TArray<FMeshData*> SingleMeshSettings = { &MeshData };
	const TArray<FMeshData*> MultipleMeshSettings = { &MeshData, &MeshData };
	const int32 ExpectedMultiFailureCount = 2 * 3 - 1; // One property succeeds before failures across the remaining requests.

	FBakeOutput LegacySingle;
	SeedStaleOutput(LegacySingle, MP_BaseColor);
	FMaterialBakingTestAccess::SetReadbackFailureForTests(true, 1);
	AddExpectedError(TEXT("Material bake readback failed"), 1);
	Module.BakeMaterials({ &LegacyDefault }, SingleMeshSettings, LegacySingle);
	TestOutputIsEmpty(*this, TEXT("Legacy single failed readback"), LegacySingle);
	FMaterialBakingTestAccess::SetReadbackFailureForTests(false);
	Module.BakeMaterials({ &LegacyDefault }, SingleMeshSettings, LegacySingle);
	CheckRecoveredProperty(*this, TEXT("Legacy base color"), LegacySingle, MP_BaseColor, true, false);
	CheckRecoveredProperty(*this, TEXT("Legacy roughness"), LegacySingle, MP_Roughness, true, false);
	CheckRecoveredProperty(*this, TEXT("Legacy emissive SDR conversion"), LegacySingle, MP_EmissiveColor, true, false);

	TArray<FBakeOutput> LegacyMultiple;
	LegacyMultiple.Emplace();
	SeedStaleOutput(LegacyMultiple[0], MP_BaseColor);
	const FBakeOutput PreviousLegacyOutput = LegacyMultiple[0];
	FMaterialBakingTestAccess::SetReadbackFailureForTests(true, 1);
	AddExpectedError(TEXT("Material bake readback failed"), ExpectedMultiFailureCount);
	Module.BakeMaterials({ &LegacyHDRA, &LegacyHDRB }, MultipleMeshSettings, LegacyMultiple);
	if (TestEqual(TEXT("Legacy multi appends no partial results after readback failures"), LegacyMultiple.Num(), 1))
	{
		TestOutputIsUnchanged(*this, TEXT("Legacy multi failed readback"), LegacyMultiple[0], PreviousLegacyOutput);
	}
	FMaterialBakingTestAccess::SetReadbackFailureForTests(false);
	Module.BakeMaterials({ &LegacyHDRA, &LegacyHDRB }, MultipleMeshSettings, LegacyMultiple);
	if (TestEqual(TEXT("Legacy multi recovery appends one output per material"), LegacyMultiple.Num(), 3))
	{
		TestOutputIsUnchanged(*this, TEXT("Legacy multi recovery"), LegacyMultiple[0], PreviousLegacyOutput);
		for (int32 Index = 1; Index < LegacyMultiple.Num(); ++Index)
		{
			const FString Label = FString::Printf(TEXT("Legacy per-property HDR recovered material %d"), Index);
			CheckRecoveredProperty(*this, Label + TEXT(" base color"), LegacyMultiple[Index], MP_BaseColor, false, true);
			CheckRecoveredProperty(*this, Label + TEXT(" roughness"), LegacyMultiple[Index], MP_Roughness, true, false);
			CheckRecoveredProperty(*this, Label + TEXT(" emissive"), LegacyMultiple[Index], MP_EmissiveColor, false, true);
		}
	}

	FBakeOutputEx ExtendedSingle;
	SeedStaleOutput(ExtendedSingle, BaseColorEx);
	FMaterialBakingTestAccess::SetReadbackFailureForTests(true);
	AddExpectedError(TEXT("Material bake readback failed"), 1);
	Module.BakeMaterials({ &ExtendedDual }, SingleMeshSettings, ExtendedSingle);
	TestOutputIsEmpty(*this, TEXT("Extended single failed readback"), ExtendedSingle);
	FMaterialBakingTestAccess::SetReadbackFailureForTests(false);
	Module.BakeMaterials({ &ExtendedDual }, SingleMeshSettings, ExtendedSingle);
	CheckRecoveredProperty(*this, TEXT("Extended dual base color"), ExtendedSingle, BaseColorEx, true, true);
	CheckRecoveredProperty(*this, TEXT("Extended dual roughness"), ExtendedSingle, RoughnessEx, true, false);
	CheckRecoveredProperty(*this, TEXT("Extended dual emissive"), ExtendedSingle, EmissiveEx, true, true);

	TArray<FBakeOutputEx> ExtendedMultiple;
	ExtendedMultiple.Emplace();
	SeedStaleOutput(ExtendedMultiple[0], BaseColorEx);
	FMaterialBakingTestAccess::SetReadbackFailureForTests(true, 1);
	AddExpectedError(TEXT("Material bake readback failed"), ExpectedMultiFailureCount);
	Module.BakeMaterials({ &ExtendedDualA, &ExtendedDualB }, MultipleMeshSettings, ExtendedMultiple);
	TestTrue(TEXT("Extended multi clears every output after failures across all properties and materials"), ExtendedMultiple.IsEmpty());
	FMaterialBakingTestAccess::SetReadbackFailureForTests(false);
	Module.BakeMaterials({ &ExtendedDualA, &ExtendedDualB }, MultipleMeshSettings, ExtendedMultiple);
	if (TestEqual(TEXT("Extended multi recovery returns one output per material"), ExtendedMultiple.Num(), 2))
	{
		for (int32 Index = 0; Index < ExtendedMultiple.Num(); ++Index)
		{
			const FString Label = FString::Printf(TEXT("Extended dual recovered material %d"), Index);
			CheckRecoveredProperty(*this, Label + TEXT(" base color"), ExtendedMultiple[Index], BaseColorEx, true, true);
			CheckRecoveredProperty(*this, Label + TEXT(" roughness"), ExtendedMultiple[Index], RoughnessEx, true, false);
			CheckRecoveredProperty(*this, Label + TEXT(" emissive"), ExtendedMultiple[Index], EmissiveEx, true, true);
		}
	}

	FMaterialBakingTestAccess::SetReadbackFailureForTests(false);
	Module.SetEmissiveHDR(false);
	Module.ReleaseResources();
	return;
}

#else

void UMaterialBakingHDROutputModesTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	MarkSkipped(TEXT("Material baking rendering tests require editor-only material data."));
}

void UMaterialBakingHDRProcessingTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	MarkSkipped(TEXT("Material baking rendering tests require editor-only material data."));
}

void UMaterialBakingHDRValidationTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	MarkSkipped(TEXT("Material baking rendering tests require editor-only material data."));
}

void UMaterialBakingDimensionValidationTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	MarkSkipped(TEXT("Material baking material-validation tests require editor-only material data."));
}

void UMaterialBakingHDRReadbackFailureRecoveryTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	MarkSkipped(TEXT("Material baking rendering tests require editor-only material data."));
}

#endif // WITH_EDITORONLY_DATA
