// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_USDCURVES_TESTS

#include "Tests/USDCurvesTestUtils.h"
#include "USDCurvesConversion.h"
#include "USDCurvesKeys.h"
#include "USDMemory.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/base/tf/token.h"
#include "pxr/base/vt/value.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/sdf/types.h"
#include "pxr/usd/usd/attribute.h"
#include "pxr/base/gf/vec2d.h"
#include "pxr/base/ts/knot.h"
#include "pxr/base/ts/spline.h"
#include "pxr/base/ts/typeHelpers.h"
#include "pxr/base/ts/types.h"
#include "pxr/base/vt/array.h"
#include "pxr/base/vt/types.h"
#include "pxr/usd/sdf/assetPath.h"
#include "pxr/usd/usd/clipsAPI.h"
#include "pxr/usd/usd/editTarget.h"
#include "pxr/usd/usd/resolveInfo.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/stage.h"
#include "USDIncludesEnd.h"

namespace UE::USDCurves::Tests::FileTestsPrivate
{
	/** The curve through CurveToUsd, a file, ReadCurveAttribute and UsdToCurve. Opens its own FScopedUsdAllocs scope. */
	bool ThroughFileRoundTrip(const FCurve& Curve, const FTimeMapping& Mapping, const FShapeRules& Rules, const TCHAR* Extension, FCurve& OutCurve, FString& OutError)
	{
		FScopedUsdAllocs UsdAllocs;
		const FCurveAttributeData Read = ThroughFile(CurveToUsd(Curve, Mapping, Rules), Extension);
		return UsdToCurve(Read, Mapping, OutCurve, OutError);
	}
}
#endif // USE_USD_SDK

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesSplinesFilesTest,
	"Plugins.USDCurves.Splines.Files",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesSplinesFilesTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;
	using namespace UE::USDCurves::Tests::FileTestsPrivate;

	const auto Check = [this](const FString& What, const FCurve& Curve, const FTimeMapping& Mapping, const FShapeRules& Rules)
	{
		for (const TCHAR* Extension : { TEXT(".usda"), TEXT(".usdc") })
		{
			const FString Through = FString::Printf(TEXT("%s through %s"), *What, Extension);
			FCurve Read;
			FString Error;
			if (TestTrue(Through + TEXT(" reads back"), ThroughFileRoundTrip(Curve, Mapping, Rules, Extension, Read, Error)))
			{
				TestCurvesEqual(*this, Through + TEXT(" comes back identically"), Curve, Read);
			}
			else
			{
				AddInfo(Error);
			}
		}
	};

	// Every round-trip case, which includes each looping post-extrapolation .usdc corrupts
	const TArray<TPair<const TCHAR*, FShapeRules>> RuleSets = { { TEXT("Sequencer rules"), SequencerRules() }, { TEXT("FRichCurve rules"), FShapeRules::RichCurve() } };
	const TArray<TPair<const TCHAR*, FTimeMapping>> Mappings = { { TEXT("ticks"), TickMapping() }, { TEXT("frames from 100"), FrameMapping() } };
	for (const FCase& Case : MakeRoundTripCases())
	{
		for (int32 MappingIndex = 0; MappingIndex < Mappings.Num(); ++MappingIndex)
		{
			for (const TPair<const TCHAR*, FShapeRules>& Rules : RuleSets)
			{
				for (const ECurveValueType Type : { ECurveValueType::Float, ECurveValueType::Double })
				{
					FCurve Curve = Case.Curve;
					Curve.ValueType = Type;
					if (Type == ECurveValueType::Float)
					{
						Curve = RoundedToFloat(Curve);
					}
					if (Curve.Timecode.IsSet() && MappingIndex == 1)
					{
						Curve.Timecode->Seconds = 0.53125;
					}
					Check(FString::Printf(TEXT("%s (%s, %s, %s)"), *Case.Name, Type == ECurveValueType::Float ? TEXT("float") : TEXT("double"), Mappings[MappingIndex].Key,
						Rules.Key), Curve, Mappings[MappingIndex].Value, Rules.Value);
				}
			}
		}
	}
	for (const FMappedCase& Case : MakeEdgeCases())
	{
		Check(Case.Name, Case.Curve, Case.Mapping, Case.Rules);
	}

	// .usdc writes -0 as 0, which compares equal
	FCurve NegativeZero;
	NegativeZero.Name = TEXT("NegativeZero");
	NegativeZero.ValueType = ECurveValueType::Double;
	NegativeZero.Keys = { MakeKey(0.0, -0.0), MakeKey(0.5, 1.0) };
	Check(TEXT("A key value of -0"), NegativeZero, TickMapping(), SequencerRules());

	// .usda doesn't write the tangents of a Linear key between held segments
	FCurve LinearBetweenHeld;
	LinearBetweenHeld.Name = TEXT("LinearBetweenHeld");
	LinearBetweenHeld.Keys = { MakeKey(0.0, 0.0, RCIM_Constant), MakeKey(0.5, 1.0, RCIM_Linear, RCTM_User, 0.5, -0.5), MakeKey(1.0, 2.0, RCIM_Constant) };
	Check(TEXT("A Linear key with tangents between held segments, Sequencer rules"), RoundedToFloat(LinearBetweenHeld), TickMapping(), SequencerRules());
	Check(TEXT("A Linear key with tangents between held segments, FRichCurve rules"), RoundedToFloat(LinearBetweenHeld), TickMapping(), FShapeRules::RichCurve());

	// The attribute's other custom data stays
	bool bOtherKept = false;
	bool bCurveKeys = false;
	{
		FScopedUsdAllocs UsdAllocs;
		FCurve Curve;
		Curve.Name = TEXT("OtherCustomData");
		Curve.Keys = { MakeKey(0.0, 1.0) };
		const FCurveAttributeData Read = ThroughFile(CurveToUsd(Curve, TickMapping(), SequencerRules()), TEXT(".usda"), [](const pxr::UsdAttribute& Attribute)
		{
			Attribute.SetCustomDataByKey(pxr::TfToken("other"), pxr::VtValue(1));
		});
		bOtherKept = Read.CustomData.GetValueAtPath("other") != nullptr;
		bCurveKeys = Read.CustomData.GetValueAtPath(Keys::Name) != nullptr;
	}
	TestTrue(TEXT("Writing the curve keeps the attribute's other custom data"), bOtherKept);
	TestTrue(TEXT("The curve keys are written"), bCurveKeys);
#endif // USE_USD_SDK
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesAttributeTest,
	"Plugins.USDCurves.Attribute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesAttributeTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;

	// A curve written over another, with no keys and no default
	FCurve First;
	First.Name = TEXT("First");
	First.ValueType = ECurveValueType::Double;
	First.Keys = { MakeKey(0.0, 1.0), MakeKey(0.5, 2.0) };
	First.DefaultValue = 4.0;
	FCurve Second;
	Second.Name = TEXT("Second");
	Second.ValueType = ECurveValueType::Double;
	bool bReadSecond = false;
	FCurve ReadSecond;
	FString SecondError;

	// A curve on a sphere's radius, which has a schema fallback, with no default
	FCurve Radius;
	Radius.Name = TEXT("Radius");
	Radius.ValueType = ECurveValueType::Double;
	Radius.Keys = { MakeKey(0.0, 2.0), MakeKey(0.5, 3.0) };
	bool bHasFallback = false;
	bool bReadRadius = false;
	FCurve ReadRadius;
	FString RadiusError;

	// Curves written in a stronger layer over a looping curve with a default in a weaker one: one with keys and no default, then an empty one
	FCurve Weak;
	Weak.Name = TEXT("Weak");
	Weak.ValueType = ECurveValueType::Double;
	Weak.Keys = { MakeKey(0.0, 1.0), MakeKey(0.5, 2.0) };
	Weak.PostInfinity = RCCE_Cycle;
	Weak.DefaultValue = 4.0;
	FCurve Strong;
	Strong.Name = TEXT("Strong");
	Strong.ValueType = ECurveValueType::Double;
	Strong.Keys = { MakeKey(0.0, 5.0), MakeKey(1.0, 6.0) };
	FCurve Empty;
	Empty.Name = TEXT("Empty");
	Empty.ValueType = ECurveValueType::Double;
	bool bReadStrong = false;
	FCurve ReadStrong;
	FString StrongError;
	bool bReadEmpty = false;
	FCurve ReadEmpty;
	FString EmptyError;
	{
		FScopedUsdAllocs UsdAllocs;
		const pxr::UsdStageRefPtr Stage = pxr::UsdStage::CreateInMemory();
		const pxr::UsdAttribute Attribute = Stage->DefinePrim(pxr::SdfPath("/Curves"), pxr::TfToken("Scope")).CreateAttribute(pxr::TfToken("value"),
			pxr::SdfValueTypeNames->Double);
		WriteCurveAttribute(Attribute, CurveToUsd(First, TickMapping(), SequencerRules()));
		WriteCurveAttribute(Attribute, CurveToUsd(Second, TickMapping(), SequencerRules()));
		bReadSecond = UsdToCurve(ReadCurveAttribute(Attribute), TickMapping(), ReadSecond, SecondError);

		const pxr::UsdAttribute SphereRadius = Stage->DefinePrim(pxr::SdfPath("/Sphere"), pxr::TfToken("Sphere")).GetAttribute(pxr::TfToken("radius"));
		pxr::VtValue Fallback;
		bHasFallback = SphereRadius.GetFallbackValue(&Fallback);
		WriteCurveAttribute(SphereRadius, CurveToUsd(Radius, TickMapping(), SequencerRules()));
		bReadRadius = UsdToCurve(ReadCurveAttribute(SphereRadius), TickMapping(), ReadRadius, RadiusError);

		const pxr::SdfLayerRefPtr WeakLayer = pxr::SdfLayer::CreateAnonymous("weak.usda");
		const pxr::SdfLayerRefPtr StrongLayer = pxr::SdfLayer::CreateAnonymous("strong.usda");
		const pxr::SdfLayerRefPtr RootLayer = pxr::SdfLayer::CreateAnonymous("root.usda");
		RootLayer->InsertSubLayerPath(StrongLayer->GetIdentifier());
		RootLayer->InsertSubLayerPath(WeakLayer->GetIdentifier());
		const pxr::UsdStageRefPtr Layered = pxr::UsdStage::Open(RootLayer);
		Layered->SetEditTarget(pxr::UsdEditTarget(WeakLayer));
		const pxr::UsdAttribute LayeredAttribute = Layered->DefinePrim(pxr::SdfPath("/Curves"), pxr::TfToken("Scope")).CreateAttribute(pxr::TfToken("value"),
			pxr::SdfValueTypeNames->Double);
		WriteCurveAttribute(LayeredAttribute, CurveToUsd(Weak, TickMapping(), SequencerRules()));
		Layered->SetEditTarget(pxr::UsdEditTarget(StrongLayer));
		WriteCurveAttribute(LayeredAttribute, CurveToUsd(Strong, TickMapping(), SequencerRules()));
		bReadStrong = UsdToCurve(ReadCurveAttribute(LayeredAttribute), TickMapping(), ReadStrong, StrongError);
		WriteCurveAttribute(LayeredAttribute, CurveToUsd(Empty, TickMapping(), SequencerRules()));
		bReadEmpty = UsdToCurve(ReadCurveAttribute(LayeredAttribute), TickMapping(), ReadEmpty, EmptyError);
	}
	if (TestTrue(TEXT("The curve written over another reads back"), bReadSecond))
	{
		TestCurvesEqual(*this, TEXT("A curve written over another replaces its keys and default"), Second, ReadSecond);
	}
	else
	{
		AddInfo(SecondError);
	}
	TestTrue(TEXT("A sphere's radius has a schema fallback"), bHasFallback);
	if (TestTrue(TEXT("The curve on a sphere's radius reads back"), bReadRadius))
	{
		TestCurvesEqual(*this, TEXT("A schema's fallback isn't read as the curve's default"), Radius, ReadRadius);
	}
	else
	{
		AddInfo(RadiusError);
	}
	if (TestTrue(TEXT("A curve written in a stronger layer reads back"), bReadStrong))
	{
		TestCurvesEqual(*this, TEXT("A weaker layer's default, extrapolation and keys don't show through a stronger layer's curve"), Strong, ReadStrong);
	}
	else
	{
		AddInfo(StrongError);
	}
	if (TestTrue(TEXT("An empty curve written in a stronger layer reads back"), bReadEmpty))
	{
		TestCurvesEqual(*this, TEXT("A weaker layer's default and spline don't show through a stronger layer's empty curve"), Empty, ReadEmpty);
	}
	else
	{
		AddInfo(EmptyError);
	}
#endif // USE_USD_SDK
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesAttributeOtherWritesTest,
	"Plugins.USDCurves.Attribute.OtherWrites",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesAttributeOtherWritesTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;

	FCurve Written;
	Written.Name = TEXT("Written");
	Written.ValueType = ECurveValueType::Double;
	Written.Keys = { MakeKey(0.0, 1.0), MakeKey(0.5, 2.0) };

	FScopedUsdAllocs UsdAllocs;
	const auto MakeAttribute = [](const pxr::UsdStageRefPtr& Stage)
	{
		return Stage->DefinePrim(pxr::SdfPath("/Curves"), pxr::TfToken("Scope")).CreateAttribute(pxr::TfToken("value"), pxr::SdfValueTypeNames->Double);
	};

	// Time samples another tool writes in a stronger layer over a curve the plugin wrote: they read as keys, with the curve's name
	{
		const pxr::SdfLayerRefPtr WeakLayer = pxr::SdfLayer::CreateAnonymous("weak.usda");
		const pxr::SdfLayerRefPtr RootLayer = pxr::SdfLayer::CreateAnonymous("root.usda");
		RootLayer->InsertSubLayerPath(WeakLayer->GetIdentifier());
		const pxr::UsdStageRefPtr Stage = pxr::UsdStage::Open(RootLayer);
		Stage->SetEditTarget(pxr::UsdEditTarget(WeakLayer));
		const pxr::UsdAttribute Attribute = MakeAttribute(Stage);
		WriteCurveAttribute(Attribute, CurveToUsd(Written, TickMapping(), SequencerRules()));
		Stage->SetEditTarget(pxr::UsdEditTarget(RootLayer));
		Attribute.Set(5.0, pxr::UsdTimeCode(0.0));
		Attribute.Set(6.0, pxr::UsdTimeCode(24000.0));
		FCurve Read;
		FString Error;
		if (TestTrue(TEXT("Time samples over a curve the plugin wrote read"), UsdToCurve(ReadCurveAttribute(Attribute), TickMapping(), Read, Error))
			&& TestEqual(TEXT("The stronger layer's time samples read as keys"), Read.Keys.Num(), 2))
		{
			TestEqual(TEXT("The samples keep the curve's name"), Read.Name, Written.Name);
			TestTrue(TEXT("The samples' times and values are read"), Read.Keys[0].Value == 5.0 && Read.Keys[1].Value == 6.0 && Read.Keys[1].Time == 1.0);
		}
		else
		{
			AddInfo(Error);
		}
	}

	// Time samples from value clips read as keys
	{
		const pxr::SdfLayerRefPtr ClipLayer = pxr::SdfLayer::CreateAnonymous("clip.usda");
		{
			const pxr::UsdStageRefPtr ClipStage = pxr::UsdStage::Open(ClipLayer);
			const pxr::UsdAttribute ClipAttribute = ClipStage->DefinePrim(pxr::SdfPath("/Clip"), pxr::TfToken("Scope")).CreateAttribute(pxr::TfToken("value"),
				pxr::SdfValueTypeNames->Double);
			ClipAttribute.Set(1.0, pxr::UsdTimeCode(0.0));
			ClipAttribute.Set(2.0, pxr::UsdTimeCode(12000.0));
		}
		const pxr::UsdStageRefPtr Stage = pxr::UsdStage::CreateInMemory();
		const pxr::UsdAttribute Attribute = MakeAttribute(Stage);
		pxr::UsdClipsAPI Clips(Attribute.GetPrim());
		Clips.SetClipAssetPaths(pxr::VtArray<pxr::SdfAssetPath>{ pxr::SdfAssetPath(ClipLayer->GetIdentifier()) });
		Clips.SetClipPrimPath("/Clip");
		Clips.SetClipActive(pxr::VtVec2dArray{ pxr::GfVec2d(0.0, 0.0) });
		Clips.SetClipTimes(pxr::VtVec2dArray{ pxr::GfVec2d(0.0, 0.0), pxr::GfVec2d(12000.0, 12000.0) });
		TestTrue(TEXT("The attribute's values come from value clips"), Attribute.GetResolveInfo().GetSource() == pxr::UsdResolveInfoSourceValueClips);
		FCurve Read;
		FString Error;
		if (TestTrue(TEXT("Value clips read"), UsdToCurve(ReadCurveAttribute(Attribute), TickMapping(), Read, Error)))
		{
			TestEqual(TEXT("Value clips' time samples read as keys"), Read.Keys.Num(), 2);
		}
		else
		{
			AddInfo(Error);
		}
	}

	// Data without curve keys written over a curve the plugin wrote leaves no curve keys
	{
		const pxr::UsdStageRefPtr Stage = pxr::UsdStage::CreateInMemory();
		const pxr::UsdAttribute Attribute = MakeAttribute(Stage);
		WriteCurveAttribute(Attribute, CurveToUsd(Written, TickMapping(), SequencerRules()));
		FCurveAttributeData Samples;
		Samples.ValueType = pxr::SdfValueTypeNames->Double;
		Samples.TimeSamples[0.0] = pxr::VtValue(7.0);
		WriteCurveAttribute(Attribute, Samples);
		TestFalse(TEXT("Data without curve keys clears the attribute's curve keys"), Attribute.HasCustomDataKey(pxr::TfToken(Keys::Scope)));
	}

	// Data of another value type leaves the attribute's curve as it was
	{
		const pxr::UsdStageRefPtr Stage = pxr::UsdStage::CreateInMemory();
		const pxr::UsdAttribute Attribute = MakeAttribute(Stage);
		WriteCurveAttribute(Attribute, CurveToUsd(Written, TickMapping(), SequencerRules()));
		FDiscreteCurve Flags;
		Flags.Name = TEXT("Flags");
		Flags.ValueType = EDiscreteValueType::Bool;
		Flags.Times = { 0.0 };
		Flags.BoolValues = { true };
		WriteCurveAttribute(Attribute, DiscreteCurveToUsd(Flags, TickMapping()));
		FCurve Read;
		FString Error;
		if (TestTrue(TEXT("The curve reads after data of another value type"), UsdToCurve(ReadCurveAttribute(Attribute), TickMapping(), Read, Error)))
		{
			TestCurvesEqual(*this, TEXT("Data of another value type leaves the curve as it was"), Written, Read);
		}
		else
		{
			AddInfo(Error);
		}
	}

	// Another tool's spline in a stronger layer over a curve the plugin wrote reads as that tool's, with the curve's name
	{
		const pxr::SdfLayerRefPtr WeakLayer = pxr::SdfLayer::CreateAnonymous("weak.usda");
		const pxr::SdfLayerRefPtr RootLayer = pxr::SdfLayer::CreateAnonymous("root.usda");
		RootLayer->InsertSubLayerPath(WeakLayer->GetIdentifier());
		const pxr::UsdStageRefPtr Stage = pxr::UsdStage::Open(RootLayer);
		Stage->SetEditTarget(pxr::UsdEditTarget(WeakLayer));
		pxr::UsdAttribute Attribute = MakeAttribute(Stage);
		WriteCurveAttribute(Attribute, CurveToUsd(Written, TickMapping(), SequencerRules()));
		Stage->SetEditTarget(pxr::UsdEditTarget(RootLayer));
		pxr::TsSpline Foreign(pxr::Ts_GetType<double>());
		pxr::TsTypedKnot<double> First;
		First.SetTime(0.0);
		First.SetValue(0.0);
		First.SetNextInterpolation(pxr::TsInterpCurve);
		First.SetPostTanWidth(12000.0);
		pxr::TsTypedKnot<double> Last;
		Last.SetTime(24000.0);
		Last.SetValue(1.0);
		Last.SetPreTanWidth(8000.0);
		Foreign.SetKnot(First);
		Foreign.SetKnot(Last);
		Attribute.SetSpline(Foreign);
		FCurve Read;
		FString Error;
		if (TestTrue(TEXT("Another tool's spline over a curve the plugin wrote reads"), UsdToCurve(ReadCurveAttribute(Attribute), TickMapping(), Read, Error))
			&& TestEqual(TEXT("The stronger layer's spline reads as its keys"), Read.Keys.Num(), 2))
		{
			TestEqual(TEXT("The other tool's spline keeps the curve's name"), Read.Name, Written.Name);
			TestTrue(TEXT("The other tool's handle widths read as weights"), Read.Keys[0].WeightMode == RCTWM_WeightedLeave && Read.Keys[1].WeightMode == RCTWM_WeightedNone);
		}
		else
		{
			AddInfo(Error);
		}
	}

	// A blocked time sample: the curve is rejected, naming the block, and the validator reports it
	{
		const pxr::UsdStageRefPtr Stage = pxr::UsdStage::CreateInMemory();
		const pxr::UsdAttribute Attribute = MakeAttribute(Stage);
		Attribute.Set(1.0, pxr::UsdTimeCode(0.0));
		Attribute.Set(pxr::VtValue(pxr::SdfValueBlock()), pxr::UsdTimeCode(12000.0));
		Attribute.Set(2.0, pxr::UsdTimeCode(24000.0));
		FCurve Read;
		FString Error;
		TestFalse(TEXT("A curve with a blocked time sample isn't read"), UsdToCurve(ReadCurveAttribute(Attribute), TickMapping(), Read, Error));
		TestTrue(FString::Printf(TEXT("The error names the blocked sample (%s)"), *Error), Error.Contains(TEXT("blocked")));
		TArray<FString> Errors;
		TArray<FString> Warnings;
		ValidateCurveAttribute(Attribute, Errors, Warnings);
		TestTrue(FString::Printf(TEXT("The validator reports the blocked sample (%s)"), *FString::Join(Errors, TEXT(" | "))),
			Errors.ContainsByPredicate([](const FString& Message) { return Message.Contains(TEXT("blocked")); }));

		const pxr::UsdAttribute Flags = Stage->DefinePrim(pxr::SdfPath("/Flags"), pxr::TfToken("Scope")).CreateAttribute(pxr::TfToken("value"),
			pxr::SdfValueTypeNames->Bool);
		Flags.Set(true, pxr::UsdTimeCode(0.0));
		Flags.Set(pxr::VtValue(pxr::SdfValueBlock()), pxr::UsdTimeCode(12000.0));
		FDiscreteCurve ReadFlags;
		FString FlagsError;
		TestFalse(TEXT("A discrete curve with a blocked time sample isn't read"), UsdToDiscreteCurve(ReadCurveAttribute(Flags), TickMapping(), ReadFlags, FlagsError));
		TestTrue(FString::Printf(TEXT("The discrete error names the blocked sample (%s)"), *FlagsError), FlagsError.Contains(TEXT("blocked")));
	}
#endif // USE_USD_SDK
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_USDCURVES_TESTS
