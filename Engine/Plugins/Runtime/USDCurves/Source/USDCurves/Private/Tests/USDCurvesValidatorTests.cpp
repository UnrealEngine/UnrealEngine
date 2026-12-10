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
#include "pxr/base/ts/knot.h"
#include "pxr/base/ts/knotMap.h"
#include "pxr/base/ts/types.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/attribute.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/stage.h"
#include "USDIncludesEnd.h"

#include <string>

namespace UE::USDCurves::Tests::ValidatorTestsPrivate
{
	bool HasMessage(const TArray<FString>& Messages, const TCHAR* Text)
	{
		return Messages.ContainsByPredicate([Text](const FString& Message)
		{
			return Message.Contains(Text);
		});
	}

	/** A double curve with a weighted Break key and a timecode. */
	FCurve MakeCleanCurve()
	{
		FCurve Curve;
		Curve.Name = TEXT("Clean");
		Curve.ValueType = ECurveValueType::Double;
		Curve.Keys = {
			MakeKey(0.0, 0.0, RCIM_Cubic, RCTM_User, 1.0, 1.0),
			MakeKey(0.5, 1.0, RCIM_Cubic, RCTM_Break, 0.5, -0.5, RCTWM_WeightedBoth, 0.4, 0.4) };
		Curve.Timecode = FCurveTimecode();
		Curve.Timecode->Timecode = MakeTimecode(1, 0, 0, 0, false);
		Curve.Timecode->Rate = FFrameRate(24, 1);
		Curve.Timecode->Slate = TEXT("Take 1");
		return Curve;
	}

	FDiscreteCurve MakeEnumCurve()
	{
		FDiscreteCurve Curve;
		Curve.Name = TEXT("Enum");
		Curve.ValueType = EDiscreteValueType::Enum;
		Curve.Times = { 0.0 };
		Curve.IntValues = { 1 };
		Curve.EnumPath = TEXT("/Script/Engine.ERichCurveInterpMode");
		return Curve;
	}

	/** The data with a knot replaced by what Edit makes of it. */
	FCurveAttributeData WithEditedKnot(FCurveAttributeData Data, double TimeCode, TFunctionRef<void(pxr::TsKnot&)> Edit)
	{
		for (const pxr::TsKnot& Knot : Data.Spline.GetKnots())
		{
			if (Knot.GetTime() == TimeCode)
			{
				pxr::TsKnot Edited = Knot;
				Edit(Edited);
				Data.Spline.SetKnot(Edited);
				break;
			}
		}
		return Data;
	}
}
#endif // USE_USD_SDK

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesValidationTest,
	"Plugins.USDCurves.Validation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesValidationTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;
	using namespace UE::USDCurves::Tests::ValidatorTestsPrivate;

	FScopedUsdAllocs UsdAllocs;
	const pxr::UsdStageRefPtr Stage = pxr::UsdStage::CreateInMemory();
	const pxr::UsdPrim Prim = Stage->DefinePrim(pxr::SdfPath("/Curves"), pxr::TfToken("Scope"));
	int32 NumAttributes = 0;
	const auto MakeAttribute = [&Prim, &NumAttributes](const pxr::SdfValueTypeName& Type)
	{
		return Prim.CreateAttribute(pxr::TfToken("curve" + std::to_string(NumAttributes++)), Type);
	};
	const auto CheckClean = [this](const TCHAR* What, const pxr::UsdAttribute& Attribute)
	{
		TArray<FString> Errors;
		TArray<FString> Warnings;
		ValidateCurveAttribute(Attribute, Errors, Warnings);
		if (!TestTrue(FString::Printf(TEXT("%s has no errors and no warnings"), What), Errors.IsEmpty() && Warnings.IsEmpty()))
		{
			AddInfo(FString::Join(Errors, TEXT(" | ")) + TEXT(" || ") + FString::Join(Warnings, TEXT(" | ")));
		}
	};
	const auto CheckFinding = [this](const TCHAR* What, const pxr::UsdAttribute& Attribute, const TCHAR* Text, bool bError)
	{
		TArray<FString> Errors;
		TArray<FString> Warnings;
		ValidateCurveAttribute(Attribute, Errors, Warnings);
		if (!TestTrue(FString::Printf(TEXT("%s gives %s containing '%s'"), What, bError ? TEXT("an error") : TEXT("a warning"), Text), HasMessage(bError ? Errors : Warnings, Text)))
		{
			AddInfo(FString::Join(Errors, TEXT(" | ")) + TEXT(" || ") + FString::Join(Warnings, TEXT(" | ")));
		}
	};
	const auto WriteClean = [&MakeAttribute]()
	{
		const pxr::UsdAttribute Attribute = MakeAttribute(pxr::SdfValueTypeNames->Double);
		WriteCurveAttribute(Attribute, CurveToUsd(MakeCleanCurve(), TickMapping(), SequencerRules()));
		return Attribute;
	};
	const auto WriteEnum = [&MakeAttribute]()
	{
		const pxr::UsdAttribute Attribute = MakeAttribute(pxr::SdfValueTypeNames->UChar);
		WriteCurveAttribute(Attribute, DiscreteCurveToUsd(MakeEnumCurve(), TickMapping()));
		return Attribute;
	};

	CheckClean(TEXT("A curve the plugin wrote"), WriteClean());
	CheckClean(TEXT("An enum curve the plugin wrote"), WriteEnum());
	{
		FDiscreteCurve NoPath = MakeEnumCurve();
		NoPath.EnumPath.Empty();
		const pxr::UsdAttribute Attribute = MakeAttribute(pxr::SdfValueTypeNames->UChar);
		WriteCurveAttribute(Attribute, DiscreteCurveToUsd(NoPath, TickMapping()));
		CheckClean(TEXT("An enum curve without an enum path"), Attribute);
	}
	{
		FDiscreteCurve Wide;
		Wide.Name = TEXT("Int64");
		Wide.ValueType = EDiscreteValueType::Int64;
		Wide.Times = { 0.0 };
		Wide.Int64Values = { int64(1) << 40 };
		const pxr::UsdAttribute Attribute = MakeAttribute(pxr::SdfValueTypeNames->Int64);
		WriteCurveAttribute(Attribute, DiscreteCurveToUsd(Wide, TickMapping()));
		CheckClean(TEXT("An int64 curve the plugin wrote"), Attribute);
	}

	// CycleWithOffset post-extrapolation, which .usdc reads back as a value block
	{
		FCurve Looping = MakeCleanCurve();
		Looping.PostInfinity = RCCE_CycleWithOffset;
		ThroughFile(CurveToUsd(Looping, TickMapping(), SequencerRules()), TEXT(".usdc"), nullptr, [this, &CheckClean](const pxr::UsdAttribute& Attribute)
		{
			TestTrue(TEXT("CycleWithOffset post-extrapolation reads back from .usdc as a value block"),
				Attribute.GetSpline().GetPostExtrapolation().mode == pxr::TsExtrapValueBlock);
			CheckClean(TEXT("A curve with CycleWithOffset post-extrapolation through .usdc"), Attribute);
		});
	}

	// Errors
	{
		const pxr::UsdAttribute Attribute = MakeAttribute(pxr::SdfValueTypeNames->Double);
		WriteCurveAttribute(Attribute, WithEditedKnot(CurveToUsd(MakeCleanCurve(), TickMapping(), SequencerRules()), 0.0, [](pxr::TsKnot& Knot)
		{
			Knot.SetCustomDataByKey(Keys::TangentMode, pxr::VtValue(std::string("Sideways")));
		}));
		CheckFinding(TEXT("An unknown knot tangent mode"), Attribute, TEXT("Sideways"), true);
	}
	{
		const pxr::UsdAttribute Attribute = WriteClean();
		Attribute.SetCustomDataByKey(pxr::TfToken(Keys::Version), pxr::VtValue(2));
		CheckFinding(TEXT("A newer version"), Attribute, TEXT("newer"), true);
	}
	{
		const pxr::UsdAttribute Attribute = WriteClean();
		Attribute.SetCustomDataByKey(pxr::TfToken(Keys::Name), pxr::VtValue(3));
		CheckFinding(TEXT("A name that isn't a string"), Attribute, TEXT("curve:name isn't a string"), true);
	}
	{
		const pxr::UsdAttribute Attribute = WriteEnum();
		Attribute.SetCustomDataByKey(pxr::TfToken(Keys::Enum), pxr::VtValue(std::string("ERichCurveInterpMode")));
		CheckFinding(TEXT("An enum path that isn't a path"), Attribute, TEXT("isn't an enum path"), true);
	}
	{
		const pxr::UsdAttribute Attribute = WriteClean();
		Attribute.SetCustomDataByKey(pxr::TfToken(Keys::Timecode), pxr::VtValue(std::string("01:-2:00:00")));
		CheckFinding(TEXT("A timecode with a negative field"), Attribute, TEXT("isn't a timecode"), true);
	}
	{
		const pxr::UsdAttribute Attribute = WriteClean();
		Attribute.SetCustomDataByKey(pxr::TfToken(Keys::TimecodeRate), pxr::VtValue(std::string("24")));
		CheckFinding(TEXT("A rate without a denominator"), Attribute, TEXT("isn't a rate"), true);
	}
	{
		const pxr::UsdAttribute Attribute = WriteClean();
		Attribute.ClearCustomDataByKey(pxr::TfToken(Keys::TimecodeRate));
		CheckFinding(TEXT("A timecode without its rate"), Attribute, TEXT("has no curve:timecodeRate"), true);
	}
	{
		const pxr::UsdAttribute Attribute = MakeAttribute(pxr::SdfValueTypeNames->Matrix4d);
		Attribute.SetCustomDataByKey(pxr::TfToken(Keys::Version), pxr::VtValue(1));
		CheckFinding(TEXT("A matrix attribute with curve data"), Attribute, TEXT("can't hold a curve"), true);
	}
	{
		const pxr::UsdAttribute Attribute = MakeAttribute(pxr::SdfValueTypeNames->Double);
		WriteCurveAttribute(Attribute, WithEditedKnot(CurveToUsd(MakeCleanCurve(), TickMapping(), SequencerRules()), 12000.0, [](pxr::TsKnot& Knot)
		{
			Knot.SetPreValue(0.25);
		}));
		CheckFinding(TEXT("A dual-valued knot"), Attribute, TEXT("dual-valued"), true);
	}

	// Warnings
	{
		const pxr::UsdAttribute Attribute = WriteClean();
		Attribute.SetCustomDataByKey(pxr::TfToken("curve:extra"), pxr::VtValue(1));
		CheckFinding(TEXT("An unknown key"), Attribute, TEXT("unknown key"), false);
	}
	{
		const pxr::UsdAttribute Attribute = MakeAttribute(pxr::SdfValueTypeNames->Float);
		Attribute.Set(pxr::VtValue(1.0f));
		CheckFinding(TEXT("A float attribute without curve data"), Attribute, TEXT("written by another tool"), false);
	}
#endif // USE_USD_SDK
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_USDCURVES_TESTS
