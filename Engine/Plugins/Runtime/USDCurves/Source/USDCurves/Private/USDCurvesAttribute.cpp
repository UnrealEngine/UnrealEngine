// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "USDCurvesConversion.h"

#if USE_USD_SDK
#include "Misc/FrameRate.h"
#include "Misc/Timecode.h"
#include "USDCurvesInternal.h"
#include "USDCurvesKeys.h"
#include "USDCurvesTime.h"
#include "USDCurvesTokens.h"

#include "USDIncludesStart.h"
#include "pxr/base/tf/token.h"
#include "pxr/base/ts/knot.h"
#include "pxr/base/ts/knotMap.h"
#include "pxr/base/vt/array.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/sdf/propertySpec.h"
#include "pxr/usd/sdf/schema.h"
#include "pxr/usd/usd/interpolation.h"
#include "pxr/usd/usd/resolveInfo.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usd/timeCode.h"
#include "USDIncludesEnd.h"

#include <vector>

namespace UE::USDCurves
{
	FCurveAttributeData ReadCurveAttribute(const pxr::UsdAttribute& Attribute)
	{
		FCurveAttributeData Data;
		if (!Attribute)
		{
			return Data;
		}
		Data.ValueType = Attribute.GetTypeName();

		const pxr::UsdResolveInfoSource Source = Attribute.GetResolveInfo().GetSource();
		if (Source == pxr::UsdResolveInfoSourceSpline)
		{
			Data.Spline = Attribute.GetSpline();
		}
		else if (Source == pxr::UsdResolveInfoSourceTimeSamples || Source == pxr::UsdResolveInfoSourceValueClips)
		{
			std::vector<double> Times;
			Attribute.GetTimeSamples(&Times);
			for (const double Time : Times)
			{
				// A blocked sample is kept as a block, which the readers reject
				pxr::VtValue Value;
				Data.TimeSamples[Time] = Attribute.Get(&Value, pxr::UsdTimeCode(Time)) ? Value : pxr::VtValue(pxr::SdfValueBlock());
			}
		}

		// An authored default, not a schema's fallback
		pxr::VtValue DefaultValue;
		if (Attribute.GetResolveInfo(pxr::UsdTimeCode::Default()).GetSource() == pxr::UsdResolveInfoSourceDefault
			&& Attribute.Get(&DefaultValue, pxr::UsdTimeCode::Default()) && !DefaultValue.IsEmpty())
		{
			Data.DefaultValue = DefaultValue;
		}
		Data.CustomData = Attribute.GetCustomData();
		// The curve keys of the strongest layer that has them, not merged with weaker layers' keys. Values in a stronger layer without curve keys
		// are another tool's, written over the curve, so curve:version is left out and they read as that tool's.
		bool bValuesAbove = false;
		for (const pxr::SdfPropertySpecHandle& Spec : Attribute.GetPropertyStack())
		{
			const pxr::VtValue SpecData = Spec->GetInfo(pxr::SdfFieldKeys->CustomData);
			if (SpecData.IsHolding<pxr::VtDictionary>())
			{
				const pxr::VtDictionary& Dictionary = SpecData.UncheckedGet<pxr::VtDictionary>();
				const pxr::VtDictionary::const_iterator Curve = Dictionary.find(Keys::Scope);
				if (Curve != Dictionary.end())
				{
					Data.CustomData[Keys::Scope] = Curve->second;
					if (bValuesAbove)
					{
						Data.CustomData.EraseValueAtPath(Keys::Version);
					}
					break;
				}
			}
			bValuesAbove = bValuesAbove || Spec->HasField(pxr::SdfFieldKeys->Default) || Spec->HasField(pxr::SdfFieldKeys->TimeSamples)
				|| Spec->HasField(pxr::SdfFieldKeys->Spline);
		}
		if (const pxr::UsdStageWeakPtr Stage = Attribute.GetStage())
		{
			Data.bHeldTimeSamples = Stage->GetInterpolationType() == pxr::UsdInterpolationTypeHeld;
		}
		return Data;
	}

	void WriteCurveAttribute(const pxr::UsdAttribute& Attribute, const FCurveAttributeData& Data)
	{
		// Data of another value type is ignored, so the attribute keeps what it holds
		if (!Attribute || Attribute.GetTypeName() != Data.ValueType)
		{
			return;
		}
		Attribute.Clear();
		if (!Data.DefaultValue.IsEmpty())
		{
			Attribute.Set(Data.DefaultValue, pxr::UsdTimeCode::Default());
		}
		if (!Data.Spline.GetKnots().empty())
		{
			pxr::UsdAttribute SplineAttribute = Attribute;
			SplineAttribute.SetSpline(Data.Spline);
		}
		else
		{
			for (const std::pair<const double, pxr::VtValue>& Sample : Data.TimeSamples)
			{
				Attribute.Set(Sample.second, pxr::UsdTimeCode(Sample.first));
			}
		}

		// A blocked default over another layer's default, spline or samples
		const pxr::UsdResolveInfoSource DefaultSource = Attribute.GetResolveInfo(pxr::UsdTimeCode::Default()).GetSource();
		const pxr::UsdResolveInfoSource ValueSource = Attribute.GetResolveInfo().GetSource();
		const bool bHasValues = !Data.Spline.GetKnots().empty() || !Data.TimeSamples.empty();
		const bool bOtherValues = ValueSource == pxr::UsdResolveInfoSourceSpline || ValueSource == pxr::UsdResolveInfoSourceTimeSamples
			|| ValueSource == pxr::UsdResolveInfoSourceValueClips;
		if (Data.DefaultValue.IsEmpty() && (DefaultSource == pxr::UsdResolveInfoSourceDefault || (!bHasValues && bOtherValues)))
		{
			Attribute.Set(pxr::VtValue(pxr::SdfValueBlock()), pxr::UsdTimeCode::Default());
		}
		const pxr::VtDictionary::const_iterator CurveData = Data.CustomData.find(Keys::Scope);
		if (CurveData != Data.CustomData.end())
		{
			Attribute.SetCustomDataByKey(pxr::TfToken(Keys::Scope), CurveData->second);
		}
		else
		{
			Attribute.ClearCustomDataByKey(pxr::TfToken(Keys::Scope));
		}
	}

	namespace AttributePrivate
	{
		enum class EKeyType : uint8
		{
			Int,
			String,
			Double,
			Bool,
			DoubleArray,
		};

		/** A key under "curve", by its name without the "curve:" prefix. */
		struct FKeySpec
		{
			const char* Name;
			EKeyType Type;
		};

		const FKeySpec AttributeKeys[] = {
			{ "version", EKeyType::Int }, { "name", EKeyType::String }, { "defaultTangentMode", EKeyType::String }, { "preInfinity", EKeyType::String },
			{ "postInfinity", EKeyType::String }, { "enum", EKeyType::String }, { "useDefaultValueBeforeFirstKey", EKeyType::Bool },
			{ "timecode", EKeyType::String }, { "timecodeRate", EKeyType::String }, { "timecodeTime", EKeyType::Double }, { "slate", EKeyType::String },
			{ "seconds", EKeyType::DoubleArray } };
		const FKeySpec KnotKeys[] = {
			{ "tangentMode", EKeyType::String }, { "weightMode", EKeyType::String }, { "interpMode", EKeyType::String }, { "arriveWeight", EKeyType::Double },
			{ "leaveWeight", EKeyType::Double }, { "arriveTangent", EKeyType::Double }, { "leaveTangent", EKeyType::Double } };

		bool IsOfType(const pxr::VtValue& Value, EKeyType Type)
		{
			switch (Type)
			{
			case EKeyType::Int:
				return Value.IsHolding<int>();
			case EKeyType::String:
				return Value.IsHolding<std::string>();
			case EKeyType::Double:
				return Value.IsHolding<double>() || Value.IsHolding<float>();
			case EKeyType::DoubleArray:
				return Value.IsHolding<pxr::VtArray<double>>();
			default:
				return Value.IsHolding<bool>();
			}
		}

		const TCHAR* TypeName(EKeyType Type)
		{
			switch (Type)
			{
			case EKeyType::Int:
				return TEXT("an int");
			case EKeyType::String:
				return TEXT("a string");
			case EKeyType::Double:
				return TEXT("a double");
			case EKeyType::DoubleArray:
				return TEXT("a double array");
			default:
				return TEXT("a bool");
			}
		}

		/** The "curve" dictionary of some custom data, or empty. */
		pxr::VtDictionary GetCurveDictionary(const pxr::VtDictionary& CustomData, bool& bOutHasDictionary)
		{
			const pxr::VtDictionary::const_iterator Found = CustomData.find(Keys::Scope);
			bOutHasDictionary = Found != CustomData.end() && Found->second.IsHolding<pxr::VtDictionary>();
			return bOutHasDictionary ? Found->second.UncheckedGet<pxr::VtDictionary>() : pxr::VtDictionary();
		}

		template<SIZE_T Num>
		void CheckKeys(const pxr::VtDictionary& Curve, const FKeySpec (&Specs)[Num], const FString& Where, TArray<FString>& OutErrors, TArray<FString>& OutWarnings)
		{
			for (const std::pair<const std::string, pxr::VtValue>& Entry : Curve)
			{
				const FKeySpec* Spec = nullptr;
				for (const FKeySpec& Candidate : Specs)
				{
					if (Entry.first == Candidate.Name)
					{
						Spec = &Candidate;
						break;
					}
				}
				const FString Key = FString::Printf(TEXT("curve:%s"), UTF8_TO_TCHAR(Entry.first.c_str()));
				if (!Spec)
				{
					OutWarnings.Add(FString::Printf(TEXT("%s: unknown key %s, which this reader ignores"), *Where, *Key));
				}
				else if (!IsOfType(Entry.second, Spec->Type))
				{
					OutErrors.Add(FString::Printf(TEXT("%s: %s isn't %s"), *Where, *Key, TypeName(Spec->Type)));
				}
			}
		}

		template<typename EnumType>
		void CheckToken(const pxr::VtDictionary& CustomData, const char* KeyPath, const FString& Where, TArray<FString>& OutErrors)
		{
			const char* Token = Internal::GetString(CustomData, KeyPath);
			EnumType Ignored;
			if (Token && !Tokens::FromToken(Token, Ignored))
			{
				OutErrors.Add(FString::Printf(TEXT("%s: %s has the unknown token '%s'"), *Where, UTF8_TO_TCHAR(KeyPath), UTF8_TO_TCHAR(Token)));
			}
		}
	}

	void ValidateCurveAttribute(const pxr::UsdAttribute& Attribute, TArray<FString>& OutErrors, TArray<FString>& OutWarnings)
	{
		using namespace AttributePrivate;
		if (!Attribute)
		{
			OutErrors.Add(TEXT("The attribute isn't valid"));
			return;
		}
		const FString Path = UTF8_TO_TCHAR(Attribute.GetPath().GetString().c_str());
		const FCurveAttributeData Data = ReadCurveAttribute(Attribute);

		const pxr::SdfValueTypeName& Type = Data.ValueType;
		const bool bNumeric = Type == pxr::SdfValueTypeNames->Float || Type == pxr::SdfValueTypeNames->Double || Type == pxr::SdfValueTypeNames->Half;
		const bool bDiscrete = Type == pxr::SdfValueTypeNames->Bool || Type == pxr::SdfValueTypeNames->Int || Type == pxr::SdfValueTypeNames->Int64
			|| Type == pxr::SdfValueTypeNames->UChar
			|| Type == pxr::SdfValueTypeNames->Token || Type == pxr::SdfValueTypeNames->String;
		if (!bNumeric && !bDiscrete)
		{
			OutErrors.Add(FString::Printf(TEXT("%s: a %s attribute can't hold a curve"), *Path, UTF8_TO_TCHAR(Type.GetAsToken().GetText())));
			return;
		}

		bool bHasCurveData = false;
		const pxr::VtDictionary Curve = GetCurveDictionary(Data.CustomData, bHasCurveData);
		const TOptional<int32> Version = Internal::GetVersion(Data.CustomData);
		if (!Version.IsSet())
		{
			OutWarnings.Add(FString::Printf(TEXT("%s: no curve:version, so the curve was written by another tool"), *Path));
		}
		else if (Version.GetValue() > Keys::CurrentVersion)
		{
			OutErrors.Add(FString::Printf(TEXT("%s: curve:version %d is newer than %d, the version this reader knows"), *Path, Version.GetValue(), Keys::CurrentVersion));
		}

		CheckKeys(Curve, AttributeKeys, Path, OutErrors, OutWarnings);
		CheckToken<ERichCurveTangentMode>(Data.CustomData, Keys::DefaultTangentMode, Path, OutErrors);
		CheckToken<ERichCurveExtrapolation>(Data.CustomData, Keys::PreInfinity, Path, OutErrors);
		CheckToken<ERichCurveExtrapolation>(Data.CustomData, Keys::PostInfinity, Path, OutErrors);

		if (Type == pxr::SdfValueTypeNames->UChar && bHasCurveData)
		{
			const char* EnumPath = Internal::GetString(Data.CustomData, Keys::Enum);
			const FString EnumText = EnumPath ? FString(UTF8_TO_TCHAR(EnumPath)) : FString();
			if (EnumPath && (!EnumText.StartsWith(TEXT("/")) || !EnumText.Contains(TEXT("."))))
			{
				OutErrors.Add(FString::Printf(TEXT("%s: curve:enum '%s' isn't an enum path"), *Path, *EnumText));
			}
		}

		const char* TimecodeText = Internal::GetString(Data.CustomData, Keys::Timecode);
		if (TimecodeText)
		{
			FTimecode Timecode;
			if (!Time::ParseTimecode(UTF8_TO_TCHAR(TimecodeText), Timecode))
			{
				OutErrors.Add(FString::Printf(TEXT("%s: curve:timecode '%s' isn't a timecode"), *Path, UTF8_TO_TCHAR(TimecodeText)));
			}
			const char* RateText = Internal::GetString(Data.CustomData, Keys::TimecodeRate);
			FFrameRate Rate;
			if (!RateText)
			{
				OutErrors.Add(FString::Printf(TEXT("%s: curve:timecode has no curve:timecodeRate"), *Path));
			}
			else if (!Time::ParseRate(UTF8_TO_TCHAR(RateText), Rate))
			{
				OutErrors.Add(FString::Printf(TEXT("%s: curve:timecodeRate '%s' isn't a rate"), *Path, UTF8_TO_TCHAR(RateText)));
			}
			if (!Internal::GetNumber(Data.CustomData, Keys::TimecodeTime).IsSet())
			{
				OutErrors.Add(FString::Printf(TEXT("%s: curve:timecode has no curve:timecodeTime"), *Path));
			}
		}

		for (const std::pair<const double, pxr::VtValue>& Sample : Data.TimeSamples)
		{
			if (Sample.second.IsHolding<pxr::SdfValueBlock>())
			{
				OutErrors.Add(FString::Printf(TEXT("%s: the time sample at %g is blocked, which Unreal curves can't hold"), *Path, Sample.first));
				break;
			}
		}

		if (bNumeric && !Data.Spline.GetKnots().empty())
		{
			const FString Unsupported = Internal::FindUnsupportedSplineFeature(Data.Spline, Data.CustomData);
			if (!Unsupported.IsEmpty())
			{
				OutErrors.Add(FString::Printf(TEXT("%s: the curve has %s, which Unreal curves can't hold"), *Path, *Unsupported));
			}
			for (const pxr::TsKnot& Knot : Data.Spline.GetKnots())
			{
				const pxr::VtDictionary KnotData = Knot.GetCustomData();
				bool bHasKnotData = false;
				const pxr::VtDictionary KnotCurve = GetCurveDictionary(KnotData, bHasKnotData);
				if (!bHasKnotData)
				{
					continue;
				}
				const FString Where = FString::Printf(TEXT("%s, knot at %g"), *Path, Knot.GetTime());
				CheckKeys(KnotCurve, KnotKeys, Where, OutErrors, OutWarnings);
				CheckToken<ERichCurveTangentMode>(KnotData, Keys::TangentMode, Where, OutErrors);
				CheckToken<ERichCurveTangentWeightMode>(KnotData, Keys::WeightMode, Where, OutErrors);
				CheckToken<ERichCurveInterpMode>(KnotData, Keys::InterpMode, Where, OutErrors);
			}
		}
	}

	void WriteTimeHeader(const pxr::SdfLayerHandle& Layer, const FTimeMapping& Mapping)
	{
		if (!Layer)
		{
			return;
		}
		Layer->SetTimeCodesPerSecond(Mapping.TimeCodesPerSecond);
		Layer->SetFramesPerSecond(Mapping.DisplayRate.AsDecimal());
		pxr::VtDictionary LayerData = Layer->GetCustomLayerData();
		LayerData.SetValueAtPath(Keys::TickResolution, pxr::VtValue(Internal::ToStdString(Time::FormatRate(Mapping.TickResolution))));
		LayerData.SetValueAtPath(Keys::DisplayRate, pxr::VtValue(Internal::ToStdString(Time::FormatRate(Mapping.DisplayRate))));
		LayerData.SetValueAtPath(Keys::TimeCodeAtSecondZero, pxr::VtValue(Mapping.TimeCodeAtSecondZero));
		Layer->SetCustomLayerData(LayerData);
	}

	bool ReadTimeHeader(const pxr::SdfLayerHandle& Layer, FTimeMapping& OutTime, FString& OutError)
	{
		if (!Layer)
		{
			OutError = TEXT("The layer isn't valid");
			return false;
		}
		const pxr::VtDictionary LayerData = Layer->GetCustomLayerData();
		const char* TickText = Internal::GetString(LayerData, Keys::TickResolution);
		const char* DisplayText = Internal::GetString(LayerData, Keys::DisplayRate);
		const TOptional<double> SecondZero = Internal::GetNumber(LayerData, Keys::TimeCodeAtSecondZero);
		if (!TickText && !DisplayText && !SecondZero.IsSet())
		{
			OutError = TEXT("The layer has no curve time header");
			return false;
		}
		FTimeMapping Mapping;
		if (!TickText || !Time::ParseRate(UTF8_TO_TCHAR(TickText), Mapping.TickResolution))
		{
			OutError = TEXT("The layer's curve:tickResolution is missing or isn't a rate");
			return false;
		}
		if (!DisplayText || !Time::ParseRate(UTF8_TO_TCHAR(DisplayText), Mapping.DisplayRate))
		{
			OutError = TEXT("The layer's curve:displayRate is missing or isn't a rate");
			return false;
		}
		if (!SecondZero.IsSet())
		{
			OutError = TEXT("The layer has no curve:timeCodeAtSecondZero");
			return false;
		}
		Mapping.TimeCodesPerSecond = Layer->GetTimeCodesPerSecond();
		Mapping.TimeCodeAtSecondZero = SecondZero.GetValue();
		OutTime = Mapping;
		return true;
	}
}
#endif // USE_USD_SDK
