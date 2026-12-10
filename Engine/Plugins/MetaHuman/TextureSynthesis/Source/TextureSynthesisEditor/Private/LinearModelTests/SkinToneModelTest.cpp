// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LinearModelTests/LinearModelTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "LinearModel/ModelData.h"
#include "LinearModel/SkinToneModel.h"
#include "ResourceSource.h"
#include "Tests/TextureSynthesisTestModel.h"

namespace UE::TextureSynthesis::LinearModel::Tests
{
namespace SkinToneModelTestPrivate
{
constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
constexpr int32 GridSteps = 1000;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisNativeSkinToneVUiToVTest, "TextureSynthesis.Native.SkinTone.VUiToVAndSkinTone", SkinToneModelTestPrivate::TestFlags)

bool FTextureSynthesisNativeSkinToneVUiToVTest::RunTest(const FString& Parameters)
{
	using namespace SkinToneModelTestPrivate;

	FModelData Data;
	if (!LoadBundledModel(*this, Data))
	{
		return true;
	}
	const FModelParams& Params = Data.Params;
	const FModelArrays& Arrays = Data.Arrays;
	TestEqual(TEXT("Bundled model axis transform"), Params.VUiAxisTransform, 0);

	const TArray<FVector2f> Grid = MakeVUiGrid(GridSteps);
	FResultDigest GridV;
	FResultDigest GridSkin;
	for (const FVector2f& VUi : Grid)
	{
		const FVector2f V = VUiToV(Params, Arrays, VUi);
		GridV.AddVector2(V);
		GridSkin.AddVector3(SkinToneOfV(Arrays, V));
	}
	ReportDigest(*this, TEXT("SkinTone.Grid.V"), TEXT("VUiToV on the 1001 x 1001 grid"), GridV);
	ReportDigest(*this, TEXT("SkinTone.Grid.SkinTone"), TEXT("SkinToneOfV(VUiToV) on the 1001 x 1001 grid"), GridSkin);

	// The row of v1_ranges changes where (NumV1Ranges - 1) * x crosses an integer.
	FResultDigest BoundaryV;
	FResultDigest BoundarySkin;
	for (const FVector2f& VUi : MakeRowBoundaryVUis(Arrays.NumV1Ranges))
	{
		const FVector2f V = VUiToV(Params, Arrays, VUi);
		BoundaryV.AddVector2(V);
		BoundarySkin.AddVector3(SkinToneOfV(Arrays, V));
	}
	ReportDigest(*this, TEXT("SkinTone.Boundary.V"), TEXT("VUiToV around the v1 row boundaries"), BoundaryV);
	ReportDigest(*this, TEXT("SkinTone.Boundary.SkinTone"), TEXT("SkinToneOfV around the v1 row boundaries"), BoundarySkin);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisNativeSkinToneInterpolateTest, "TextureSynthesis.Native.SkinTone.InterpolatePiecewise", SkinToneModelTestPrivate::TestFlags)

bool FTextureSynthesisNativeSkinToneInterpolateTest::RunTest(const FString& Parameters)
{
	using namespace SkinToneModelTestPrivate;

	FModelData Data;
	if (!LoadBundledModel(*this, Data))
	{
		return true;
	}

	FResultDigest Interpolated;
	FResultDigest Calibrations;
	int64 NumMismatchedCalibrations = 0;
	for (const FCharacterParams& Character : Data.Params.Characters)
	{
		const TArray<float> Values = MakeCalibrationValues(Character.VUiChr0);
		const TPair<const FPiecewiseParam*, float> Cases[] = {{&Character.GainLF, 1.0f}, {&Character.GainHF, 1.0f}, {&Character.RednessHF, 0.0f},
			{&Character.SaturationHF, 1.0f}, {&Character.YellownessLF, 0.0f}};
		for (const TPair<const FPiecewiseParam*, float>& Case : Cases)
		{
			for (const float X : Values)
			{
				Interpolated.AddFloat(InterpolatePiecewise(*Case.Key, X, Character.VUiChr0, Case.Value));
			}
		}
		for (const float X : Values)
		{
			const FCalibration Calibration = GetCalibration(Character, X);
			const float Fields[] = {Calibration.GainLF, Calibration.GainHF, Calibration.RednessHF, Calibration.SaturationHF, Calibration.YellownessLF};
			for (int32 Field = 0; Field < UE_ARRAY_COUNT(Fields); ++Field)
			{
				Calibrations.AddFloat(Fields[Field]);
				const float Direct = InterpolatePiecewise(*Cases[Field].Key, X, Character.VUiChr0, Cases[Field].Value);
				NumMismatchedCalibrations += FMemory::Memcmp(&Direct, &Fields[Field], sizeof(float)) != 0 ? 1 : 0;
			}
		}
	}
	ReportDigest(*this, TEXT("SkinTone.Interpolate.Bundled"), TEXT("InterpolatePiecewise, every character x param x value"), Interpolated);
	ReportDigest(*this, TEXT("SkinTone.Calibration.Bundled"), TEXT("GetCalibration, every character x value"), Calibrations);
	TestEqual(TEXT("GetCalibration equals five InterpolatePiecewise calls"), NumMismatchedCalibrations, static_cast<int64>(0));

	// Characters whose v_ui_chr_0 sits on an end or between the grid points, with extremes that do not cancel.
	FResultDigest Synthetic;
	for (const float VUiChr0 : GetSyntheticVUiChr0Values())
	{
		for (const float X : MakeCalibrationValues(VUiChr0))
		{
			for (const float Baseline : {0.0f, 1.0f})
			{
				Synthetic.AddFloat(InterpolatePiecewise(SyntheticPiecewiseParam, X, VUiChr0, Baseline));
			}
		}
	}
	ReportDigest(*this, TEXT("SkinTone.Interpolate.Synthetic"), TEXT("InterpolatePiecewise, synthetic v_ui_chr_0"), Synthetic);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisNativeSkinToneAxisTransformTest, "TextureSynthesis.Native.SkinTone.AxisTransform", SkinToneModelTestPrivate::TestFlags)

bool FTextureSynthesisNativeSkinToneAxisTransformTest::RunTest(const FString& Parameters)
{
	using namespace SkinToneModelTestPrivate;

	FModelData Probe;
	if (!LoadBundledModel(*this, Probe))
	{
		return true;
	}
	FString BundledJson;
	FString ReadError;
	const TSharedPtr<const IResourceSource> Source = UE::TextureSynthesis::Tests::GetDefaultModelSource(ReadError);
	const bool bRead = Source.IsValid() && ReadBundledParams(*Source, BundledJson, ReadError);
	const TCHAR* const BundledAxis = TEXT("\"v_ui_axis_transform\": 0");
	if (!TestTrue(TEXT("The bundled ts_params.json reads and holds \"v_ui_axis_transform\": 0"), bRead && BundledJson.Contains(BundledAxis)))
	{
		return true;
	}
	const TArray<FVector2f> VUis = MakeAxisTransformVUis(Probe.Arrays.NumV1Ranges);

	for (int32 AxisTransform = 0; AxisTransform < 4; ++AxisTransform)
	{
		FResultDigest Direct;
		for (const FVector2f& VUi : VUis)
		{
			Direct.AddVector2(ApplyAxisTransform(VUi, AxisTransform));
		}
		ReportDigest(*this, FString::Printf(TEXT("SkinTone.AxisTransform.%d.Direct"), AxisTransform), FString::Printf(TEXT("ApplyAxisTransform %d"), AxisTransform), Direct);

		const FString Json = BundledJson.Replace(BundledAxis, *FString::Printf(TEXT("\"v_ui_axis_transform\": %d"), AxisTransform));
		FModelData Data;
		if (!LoadBundledModel(*this, Data, &Json))
		{
			continue;
		}
		TestEqual(TEXT("Overridden axis transform"), Data.Params.VUiAxisTransform, AxisTransform);

		FResultDigest V;
		FResultDigest Skin;
		for (const FVector2f& VUi : VUis)
		{
			const FVector2f Transformed = VUiToV(Data.Params, Data.Arrays, VUi);
			V.AddVector2(Transformed);
			Skin.AddVector3(SkinToneOfV(Data.Arrays, Transformed));
		}
		ReportDigest(*this, FString::Printf(TEXT("SkinTone.AxisTransform.%d.V"), AxisTransform), FString::Printf(TEXT("VUiToV with axis transform %d"), AxisTransform), V);
		ReportDigest(*this, FString::Printf(TEXT("SkinTone.AxisTransform.%d.SkinTone"), AxisTransform), FString::Printf(TEXT("SkinToneOfV with axis transform %d"), AxisTransform), Skin);
	}
	return true;
}
}

#endif
