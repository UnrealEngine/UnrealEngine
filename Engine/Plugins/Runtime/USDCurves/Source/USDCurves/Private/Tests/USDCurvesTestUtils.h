// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Templates/Function.h"
#include "USDCurvesConversion.h"
#include "USDCurvesTime.h"
#include "USDCurvesTokens.h"
#include "USDCurvesTypes.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/base/tf/token.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/attribute.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/stage.h"
#include "USDIncludesEnd.h"
#endif // USE_USD_SDK

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::USDCurves::Tests
{
	inline FTimeMapping MakeMapping(double TimeCodesPerSecond, double TimeCodeAtSecondZero, FFrameRate TickResolution = FFrameRate(24000, 1))
	{
		FTimeMapping Mapping;
		Mapping.TimeCodesPerSecond = TimeCodesPerSecond;
		Mapping.TimeCodeAtSecondZero = TimeCodeAtSecondZero;
		Mapping.TickResolution = TickResolution;
		return Mapping;
	}

	/** Sequencer's time base: time codes are ticks. */
	inline FTimeMapping TickMapping()
	{
		return MakeMapping(24000.0, 0.0, FFrameRate(24000, 1));
	}

	/** A frame-rate time base whose second 0 isn't time code 0. */
	inline FTimeMapping FrameMapping()
	{
		return MakeMapping(30.0, 100.0);
	}

	/** Sequencer's rules: every rule on. */
	inline FShapeRules SequencerRules()
	{
		FShapeRules Rules;
		Rules.bLinearToCubicIsCurve = true;
		Rules.bAvoidOverlappingWeightedTangents = true;
		Rules.bLinearExtrapolationFromEdgeKey = true;
		Rules.bNoneInterpolationIsHeld = true;
		return Rules;
	}

	inline FCurveKey MakeKey(double Time, double Value, ERichCurveInterpMode InterpMode = RCIM_Cubic, ERichCurveTangentMode TangentMode = RCTM_User,
		double ArriveTangent = 0.0, double LeaveTangent = 0.0, ERichCurveTangentWeightMode WeightMode = RCTWM_WeightedNone, double ArriveWeight = 0.0, double LeaveWeight = 0.0)
	{
		FCurveKey Key;
		Key.Time = Time;
		Key.Value = Value;
		Key.InterpMode = InterpMode;
		Key.TangentMode = TangentMode;
		Key.WeightMode = WeightMode;
		Key.ArriveTangent = ArriveTangent;
		Key.LeaveTangent = LeaveTangent;
		Key.ArriveWeight = ArriveWeight;
		Key.LeaveWeight = LeaveWeight;
		return Key;
	}

	inline FTimecode MakeTimecode(int32 Hours, int32 Minutes, int32 Seconds, int32 Frames, bool bDropFrame, float Subframe = 0.0f)
	{
		FTimecode Timecode(Hours, Minutes, Seconds, Frames, bDropFrame);
		Timecode.Subframe = Subframe;
		return Timecode;
	}

	/** The curve with its values, tangents, weights and default rounded to float, as float sources give them. */
	inline FCurve RoundedToFloat(FCurve Curve)
	{
		const auto Round = [](double Value)
		{
			return static_cast<double>(static_cast<float>(Value));
		};
		Curve.ValueType = ECurveValueType::Float;
		for (FCurveKey& Key : Curve.Keys)
		{
			Key.Value = Round(Key.Value);
			Key.ArriveTangent = Round(Key.ArriveTangent);
			Key.LeaveTangent = Round(Key.LeaveTangent);
			Key.ArriveWeight = Round(Key.ArriveWeight);
			Key.LeaveWeight = Round(Key.LeaveWeight);
		}
		if (Curve.DefaultValue.IsSet())
		{
			Curve.DefaultValue = Round(Curve.DefaultValue.GetValue());
		}
		return Curve;
	}

	struct FCase
	{
		FString Name;
		FCurve Curve;
	};

	/** A case with the time base and rules it is written with. */
	struct FMappedCase
	{
		FString Name;
		FCurve Curve;
		FTimeMapping Mapping;
		FShapeRules Rules;
	};

	inline FCase& AddCase(TArray<FCase>& Cases, const FString& Name, TArray<FCurveKey> Keys)
	{
		FCase& Case = Cases.AddDefaulted_GetRef();
		Case.Name = Name;
		Case.Curve.Name = Name;
		Case.Curve.Keys = MoveTemp(Keys);
		return Case;
	}

	/** Curves covering every interpolation, tangent mode, weight mode and extrapolation; their times are exact at TickMapping and FrameMapping. */
	inline TArray<FCase> MakeRoundTripCases()
	{
		TArray<FCase> Cases;
		AddCase(Cases, TEXT("Interpolations"), {
			MakeKey(0.0, 0.0, RCIM_Constant),
			MakeKey(0.25, 1.0, RCIM_Cubic, RCTM_User, 0.5, 0.5),
			MakeKey(0.5, 2.0, RCIM_Linear, RCTM_User, 1.5, -1.5),
			MakeKey(0.75, 3.0, RCIM_Cubic, RCTM_User, 0.5, 0.5),
			MakeKey(1.0, 4.0, RCIM_None, RCTM_User, 2.0, 2.0),
			MakeKey(1.25, 5.0, RCIM_Cubic, RCTM_User, 0.25, 0.25),
			MakeKey(1.5, 6.0, RCIM_Cubic) });
		AddCase(Cases, TEXT("TangentModes"), {
			MakeKey(0.0, 0.0, RCIM_Cubic, RCTM_Auto, 1.0, 1.0),
			MakeKey(0.5, 1.0, RCIM_Cubic, RCTM_SmartAuto, 0.0, 0.0),
			MakeKey(1.0, -1.0, RCIM_Cubic, RCTM_User, -2.0, -2.0),
			MakeKey(1.5, 2.0, RCIM_Cubic, RCTM_Break, 0.75, -1.5),
			MakeKey(2.0, 0.0, RCIM_Cubic, RCTM_User) });
		AddCase(Cases, TEXT("WeightModes"), {
			MakeKey(0.0, 0.0, RCIM_Cubic, RCTM_User, 0.8, 0.8),
			MakeKey(0.5, 1.0, RCIM_Cubic, RCTM_User, 0.8, 0.8, RCTWM_WeightedArrive, 0.4, 0.0),
			MakeKey(1.0, 0.0, RCIM_Cubic, RCTM_Break, -0.6, 0.9, RCTWM_WeightedLeave, 0.0, 1.7),
			MakeKey(1.5, 2.0, RCIM_Cubic, RCTM_User, 0.3, 0.3, RCTWM_WeightedBoth, 0.4, 1.7),
			MakeKey(2.0, 1.0, RCIM_Cubic, RCTM_User) });
		AddCase(Cases, TEXT("OverlappingHandles"), {
			MakeKey(0.0, 0.0, RCIM_Cubic, RCTM_User, 1.0, 1.0, RCTWM_WeightedBoth, 2.0, 2.0),
			MakeKey(0.125, 1.0, RCIM_Cubic, RCTM_User, 1.0, 1.0, RCTWM_WeightedBoth, 2.0, 2.0) });
		for (const ERichCurveExtrapolation Extrapolation : { RCCE_Cycle, RCCE_CycleWithOffset, RCCE_Oscillate, RCCE_Linear, RCCE_Constant, RCCE_None })
		{
			FCase& Case = AddCase(Cases, FString::Printf(TEXT("Extrapolation%s"), UTF8_TO_TCHAR(Tokens::ToToken(Extrapolation))), {
				MakeKey(0.0, 0.0, RCIM_Cubic, RCTM_User, 1.0, 1.0),
				MakeKey(0.5, 2.0, RCIM_Linear),
				MakeKey(1.0, 1.0, RCIM_Cubic, RCTM_User, 3.0, 3.0) });
			Case.Curve.PreInfinity = Extrapolation;
			Case.Curve.PostInfinity = Extrapolation;
		}
		AddCase(Cases, TEXT("Default"), { MakeKey(0.0, 1.0), MakeKey(1.0, 2.0) }).Curve.DefaultValue = 2.5;
		FCurveTimecode Timecode;
		Timecode.Timecode = MakeTimecode(1, 0, 0, 12, false);
		Timecode.Rate = FFrameRate(24, 1);
		Timecode.Seconds = 0.5;
		Timecode.Slate = TEXT("Take 3");
		AddCase(Cases, TEXT("Timecode"), { MakeKey(0.0, 1.0) }).Curve.Timecode = Timecode;
		return Cases;
	}

	inline FMappedCase& AddMappedCase(TArray<FMappedCase>& Cases, const FString& Name, const FCurve& Curve, const FTimeMapping& Mapping, const FShapeRules& Rules)
	{
		FMappedCase& Case = Cases.AddDefaulted_GetRef();
		Case.Name = Name;
		Case.Curve = Curve;
		Case.Curve.Name = Name;
		Case.Mapping = Mapping;
		Case.Rules = Rules;
		return Case;
	}

	/** No keys, one key, keys before second 0 and at negative time codes, weighted keys one tick apart, and large float values. */
	inline TArray<FMappedCase> MakeEdgeCases()
	{
		TArray<FMappedCase> Cases;
		for (const ECurveValueType Type : { ECurveValueType::Float, ECurveValueType::Double })
		{
			FCurve Curve;
			Curve.ValueType = Type;
			Curve.DefaultValue = 2.5;
			AddMappedCase(Cases, Type == ECurveValueType::Float ? TEXT("DefaultOnlyFloat") : TEXT("DefaultOnlyDouble"), Curve, TickMapping(), SequencerRules());
		}
		{
			FCurve Curve;
			Curve.ValueType = ECurveValueType::Double;
			Curve.Keys = { MakeKey(0.5, 3.0) };
			Curve.PreInfinity = RCCE_Linear;
			Curve.PostInfinity = RCCE_Cycle;
			AddMappedCase(Cases, TEXT("OneKey"), Curve, TickMapping(), SequencerRules());
		}
		{
			FCurve Curve;
			Curve.ValueType = ECurveValueType::Double;
			Curve.Keys = { MakeKey(-0.5, 1.0), MakeKey(0.0, 2.0), MakeKey(0.015625, 2.5) };
			AddMappedCase(Cases, TEXT("BeforeSecondZero"), Curve, MakeMapping(24.0, 0.0), SequencerRules());
			AddMappedCase(Cases, TEXT("NegativeTimeCodes"), Curve, MakeMapping(30.0, -60.0), FShapeRules::RichCurve());
		}
		for (const bool bAvoidOverlap : { true, false })
		{
			FShapeRules Rules = SequencerRules();
			Rules.bAvoidOverlappingWeightedTangents = bAvoidOverlap;
			FCurve Curve;
			Curve.Keys = {
				MakeKey(0.0, 0.0, RCIM_Cubic, RCTM_User, 2.0, 2.0, RCTWM_WeightedBoth, 0.5, 0.5),
				MakeKey(1.0 / 24000.0, 1.0, RCIM_Cubic, RCTM_User, 2.0, 2.0, RCTWM_WeightedBoth, 0.5, 0.5) };
			AddMappedCase(Cases, bAvoidOverlap ? TEXT("OneTickApartClamped") : TEXT("OneTickApartUnclamped"), RoundedToFloat(Curve), TickMapping(), Rules);
		}
		{
			FCurve Curve;
			Curve.Keys = {
				MakeKey(0.0, 123456.7, RCIM_Cubic, RCTM_User, 0.001, 0.001),
				MakeKey(0.5, 123457.7, RCIM_Cubic, RCTM_User, 0.001, 0.001) };
			AddMappedCase(Cases, TEXT("LargeValues"), RoundedToFloat(Curve), MakeMapping(30.0, 0.0), SequencerRules());
		}
		return Cases;
	}

	inline FString DescribeTimecode(const TOptional<FCurveTimecode>& Timecode)
	{
		return Timecode.IsSet()
			? FString::Printf(TEXT("%s at %s, %.17g s, slate '%s'"), *Time::FormatTimecode(Timecode->Timecode), *Time::FormatRate(Timecode->Rate), Timecode->Seconds,
				*Timecode->Slate)
			: FString(TEXT("none"));
	}

	inline FString DescribeCurve(const FCurve& Curve)
	{
		FString Text = FString::Printf(TEXT("'%s' %s, pre %d, post %d, default %s, timecode %s"), *Curve.Name,
			Curve.ValueType == ECurveValueType::Float ? TEXT("float") : TEXT("double"), static_cast<int32>(Curve.PreInfinity), static_cast<int32>(Curve.PostInfinity),
			Curve.DefaultValue.IsSet() ? *FString::Printf(TEXT("%.17g"), Curve.DefaultValue.GetValue()) : TEXT("none"), *DescribeTimecode(Curve.Timecode));
		for (const FCurveKey& Key : Curve.Keys)
		{
			Text += FString::Printf(TEXT("\n  t %.17g v %.17g interp %d tangent %d weight %d arrive %.17g leave %.17g weights %.17g %.17g"), Key.Time, Key.Value,
				static_cast<int32>(Key.InterpMode), static_cast<int32>(Key.TangentMode), static_cast<int32>(Key.WeightMode), Key.ArriveTangent, Key.LeaveTangent,
				Key.ArriveWeight, Key.LeaveWeight);
		}
		return Text;
	}

	/** The curve as curves are compared: a Float curve's tangents rounded to float. */
	inline FCurve AsCompared(FCurve Curve)
	{
		if (Curve.ValueType == ECurveValueType::Float)
		{
			for (FCurveKey& Key : Curve.Keys)
			{
				Key.ArriveTangent = static_cast<double>(static_cast<float>(Key.ArriveTangent));
				Key.LeaveTangent = static_cast<double>(static_cast<float>(Key.LeaveTangent));
			}
		}
		return Curve;
	}

	/** Compares at the curve's value type, so a Float curve's tangents, which UsdToCurve returns unrounded, compare as floats. */
	inline void TestCurvesEqual(FAutomationTestBase& Test, const FString& What, const FCurve& Expected, const FCurve& Actual)
	{
		if (!Test.TestTrue(What, AsCompared(Expected) == AsCompared(Actual)))
		{
			Test.AddInfo(FString::Printf(TEXT("Expected %s"), *DescribeCurve(Expected)));
			Test.AddInfo(FString::Printf(TEXT("Got %s"), *DescribeCurve(Actual)));
		}
	}

	inline FString DescribeDiscreteCurve(const FDiscreteCurve& Curve)
	{
		FString Text = FString::Printf(TEXT("'%s' type %d, pre %d, post %d, enum '%s', default before first key %d, default %s, timecode %s:"), *Curve.Name,
			static_cast<int32>(Curve.ValueType), static_cast<int32>(Curve.PreInfinity), static_cast<int32>(Curve.PostInfinity), *Curve.EnumPath,
			Curve.bUseDefaultValueBeforeFirstKey ? 1 : 0, Curve.bHasDefaultValue ? *FString::Printf(TEXT("%d %d %lld '%s' '%s'"), Curve.BoolDefault ? 1 : 0,
			Curve.IntDefault, Curve.Int64Default, *Curve.NameDefault.ToString(), *Curve.StringDefault) : TEXT("none"), *DescribeTimecode(Curve.Timecode));
		for (int32 Index = 0; Index < Curve.Times.Num(); ++Index)
		{
			Text += FString::Printf(TEXT(" %.17g ->"), Curve.Times[Index]);
			Text += Curve.BoolValues.IsValidIndex(Index) ? FString::Printf(TEXT(" bool %d"), Curve.BoolValues[Index] ? 1 : 0) : FString();
			Text += Curve.IntValues.IsValidIndex(Index) ? FString::Printf(TEXT(" int %d"), Curve.IntValues[Index]) : FString();
			Text += Curve.Int64Values.IsValidIndex(Index) ? FString::Printf(TEXT(" int64 %lld"), Curve.Int64Values[Index]) : FString();
			Text += Curve.NameValues.IsValidIndex(Index) ? FString::Printf(TEXT(" name '%s'"), *Curve.NameValues[Index].ToString()) : FString();
			Text += Curve.StringValues.IsValidIndex(Index) ? FString::Printf(TEXT(" string '%s'"), *Curve.StringValues[Index]) : FString();
		}
		return Text;
	}

	inline void TestDiscreteCurvesEqual(FAutomationTestBase& Test, const FString& What, const FDiscreteCurve& Expected, const FDiscreteCurve& Actual)
	{
		if (!Test.TestTrue(What, Expected == Actual))
		{
			Test.AddInfo(FString::Printf(TEXT("Expected %s"), *DescribeDiscreteCurve(Expected)));
			Test.AddInfo(FString::Printf(TEXT("Got %s"), *DescribeDiscreteCurve(Actual)));
		}
	}

#if USE_USD_SDK
	/**
	 * The data written to an attribute, exported to a .usda or .usdc file, opened again without the layer cache and read back. BeforeWrite runs on
	 * the attribute before the data is written, and AfterRead on the attribute read back. Call inside an FScopedUsdAllocs scope.
	 */
	inline FCurveAttributeData ThroughFile(const FCurveAttributeData& Data, const TCHAR* Extension, TFunction<void(const pxr::UsdAttribute&)> BeforeWrite = nullptr,
		TFunction<void(const pxr::UsdAttribute&)> AfterRead = nullptr)
	{
		const FString Path = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("USDCurves-"), Extension);
		const std::string FilePath(TCHAR_TO_UTF8(*Path));
		{
			const pxr::UsdStageRefPtr Stage = pxr::UsdStage::CreateInMemory();
			const pxr::UsdPrim Prim = Stage->DefinePrim(pxr::SdfPath("/Curve"), pxr::TfToken("Scope"));
			const pxr::UsdAttribute Attribute = Prim.CreateAttribute(pxr::TfToken("value"), Data.ValueType);
			if (BeforeWrite)
			{
				BeforeWrite(Attribute);
			}
			WriteCurveAttribute(Attribute, Data);
			Stage->GetRootLayer()->Export(FilePath);
		}
		FCurveAttributeData Read;
		{
			const pxr::SdfLayerRefPtr Layer = pxr::SdfLayer::OpenAsAnonymous(FilePath);
			if (Layer)
			{
				const pxr::UsdStageRefPtr Stage = pxr::UsdStage::Open(Layer);
				const pxr::UsdAttribute Attribute = Stage->GetPrimAtPath(pxr::SdfPath("/Curve")).GetAttribute(pxr::TfToken("value"));
				Read = ReadCurveAttribute(Attribute);
				if (AfterRead)
				{
					AfterRead(Attribute);
				}
			}
		}
		IFileManager::Get().Delete(*Path);
		return Read;
	}
#endif // USE_USD_SDK
}

#endif // WITH_DEV_AUTOMATION_TESTS
