// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "USDCurvesInternal.h"

#if USE_USD_SDK
#include "Math/UnrealMathUtility.h"
#include "USDCurvesKeys.h"
#include "USDCurvesTime.h"
#include "USDCurvesTokens.h"

#include "USDIncludesStart.h"
#include "pxr/base/ts/knotMap.h"
#include "pxr/base/ts/types.h"
#include "pxr/base/vt/array.h"
#include "pxr/base/vt/value.h"
#include "USDIncludesEnd.h"

namespace UE::USDCurves::Internal
{
	const char* GetString(const pxr::VtDictionary& Dictionary, const char* KeyPath)
	{
		const pxr::VtValue* Value = Dictionary.GetValueAtPath(KeyPath);
		return Value && Value->IsHolding<std::string>() ? Value->UncheckedGet<std::string>().c_str() : nullptr;
	}

	TOptional<double> GetNumber(const pxr::VtDictionary& Dictionary, const char* KeyPath)
	{
		const pxr::VtValue* Value = Dictionary.GetValueAtPath(KeyPath);
		if (!Value)
		{
			return TOptional<double>();
		}
		if (Value->IsHolding<double>())
		{
			return Value->UncheckedGet<double>();
		}
		if (Value->IsHolding<float>())
		{
			return static_cast<double>(Value->UncheckedGet<float>());
		}
		if (Value->IsHolding<int>())
		{
			return static_cast<double>(Value->UncheckedGet<int>());
		}
		return TOptional<double>();
	}

	void SetString(pxr::VtDictionary& Dictionary, const char* KeyPath, const char* Value)
	{
		if (Value)
		{
			Dictionary.SetValueAtPath(KeyPath, pxr::VtValue(std::string(Value)));
		}
	}

	void SetKnotString(pxr::TsKnot& Knot, const char* KeyPath, const char* Value)
	{
		if (Value)
		{
			Knot.SetCustomDataByKey(KeyPath, pxr::VtValue(std::string(Value)));
		}
	}

	std::string ToStdString(const FString& Text)
	{
		return std::string(TCHAR_TO_UTF8(*Text));
	}

	FString ToFString(const std::string& Text)
	{
		return FString(UTF8_TO_TCHAR(Text.c_str()));
	}

	TOptional<int32> GetVersion(const pxr::VtDictionary& CustomData)
	{
		const pxr::VtValue* Value = CustomData.GetValueAtPath(Keys::Version);
		if (Value && Value->IsHolding<int>())
		{
			return Value->UncheckedGet<int>();
		}
		return TOptional<int32>();
	}

	void WriteCommonKeys(pxr::VtDictionary& CustomData, const FString& Name, ERichCurveExtrapolation PreInfinity, ERichCurveExtrapolation PostInfinity,
		const TOptional<FCurveTimecode>& Timecode, const FTimeMapping& Mapping)
	{
		CustomData.SetValueAtPath(Keys::Version, pxr::VtValue(static_cast<int>(Keys::CurrentVersion)));
		CustomData.SetValueAtPath(Keys::Name, pxr::VtValue(ToStdString(Name)));
		if (PreInfinity != RCCE_Constant)
		{
			SetString(CustomData, Keys::PreInfinity, Tokens::ToToken(PreInfinity));
		}
		if (PostInfinity != RCCE_Constant)
		{
			SetString(CustomData, Keys::PostInfinity, Tokens::ToToken(PostInfinity));
		}
		if (Timecode.IsSet())
		{
			CustomData.SetValueAtPath(Keys::Timecode, pxr::VtValue(ToStdString(Time::FormatTimecode(Timecode->Timecode))));
			CustomData.SetValueAtPath(Keys::TimecodeRate, pxr::VtValue(ToStdString(Time::FormatRate(Timecode->Rate))));
			CustomData.SetValueAtPath(Keys::TimecodeTime, pxr::VtValue(Time::SecondsToTimeCode(Timecode->Seconds, Mapping)));
			if (!Timecode->Slate.IsEmpty())
			{
				CustomData.SetValueAtPath(Keys::Slate, pxr::VtValue(ToStdString(Timecode->Slate)));
			}
		}
	}

	FString FindUnsupportedSplineFeature(const pxr::TsSpline& Spline, const pxr::VtDictionary& CustomData)
	{
		const bool bOwnCurve = GetVersion(CustomData).IsSet();
		const bool bPreBlocked = Spline.GetPreExtrapolation().mode == pxr::TsExtrapValueBlock && !(bOwnCurve && GetString(CustomData, Keys::PreInfinity) != nullptr);
		const bool bPostBlocked = Spline.GetPostExtrapolation().mode == pxr::TsExtrapValueBlock && !(bOwnCurve && GetString(CustomData, Keys::PostInfinity) != nullptr);
		if (bPreBlocked || bPostBlocked)
		{
			return TEXT("a value block");
		}
		for (const pxr::TsKnot& Knot : Spline.GetKnots())
		{
			if (Knot.GetNextInterpolation() == pxr::TsInterpValueBlock)
			{
				return TEXT("a value block");
			}
			if (Knot.IsDualValued())
			{
				return TEXT("a dual-valued knot");
			}
			if (Knot.GetPreTanAlgorithm() == pxr::TsTangentAlgorithmAutoEase || Knot.GetPostTanAlgorithm() == pxr::TsTangentAlgorithmAutoEase)
			{
				return TEXT("an AutoEase knot");
			}
		}
		return FString();
	}

	void ReadCommonKeys(const pxr::VtDictionary& CustomData, const FTimeMapping& Mapping, FString& OutName, ERichCurveExtrapolation& InOutPreInfinity,
		ERichCurveExtrapolation& InOutPostInfinity, TOptional<FCurveTimecode>& OutTimecode)
	{
		const char* Name = GetString(CustomData, Keys::Name);
		OutName = Name ? FString(UTF8_TO_TCHAR(Name)) : FString();
		Tokens::FromToken(GetString(CustomData, Keys::PreInfinity), InOutPreInfinity);
		Tokens::FromToken(GetString(CustomData, Keys::PostInfinity), InOutPostInfinity);

		OutTimecode.Reset();
		const char* TimecodeText = GetString(CustomData, Keys::Timecode);
		const char* RateText = GetString(CustomData, Keys::TimecodeRate);
		const TOptional<double> TimeCode = GetNumber(CustomData, Keys::TimecodeTime);
		FCurveTimecode Timecode;
		if (TimecodeText && RateText && TimeCode.IsSet() && Time::ParseTimecode(UTF8_TO_TCHAR(TimecodeText), Timecode.Timecode)
			&& Time::ParseRate(UTF8_TO_TCHAR(RateText), Timecode.Rate))
		{
			Timecode.Seconds = Time::TimeCodeToSeconds(TimeCode.GetValue(), Mapping);
			const char* Slate = GetString(CustomData, Keys::Slate);
			Timecode.Slate = Slate ? FString(UTF8_TO_TCHAR(Slate)) : FString();
			OutTimecode = Timecode;
		}
	}

	void WriteSeconds(pxr::VtDictionary& CustomData, const TArray<double>& Seconds)
	{
		if (Seconds.IsEmpty())
		{
			return;
		}
		pxr::VtArray<double> Values;
		Values.assign(Seconds.GetData(), Seconds.GetData() + Seconds.Num());
		CustomData.SetValueAtPath(Keys::Seconds, pxr::VtValue(Values));
	}

	TMap<double, double> ReadSeconds(const pxr::VtDictionary& CustomData, const FTimeMapping& Mapping)
	{
		TMap<double, double> StoredSeconds;
		const pxr::VtValue* Value = CustomData.GetValueAtPath(Keys::Seconds);
		if (Value && Value->IsHolding<pxr::VtArray<double>>())
		{
			for (const double Seconds : Value->UncheckedGet<pxr::VtArray<double>>())
			{
				if (FMath::IsFinite(Seconds))
				{
					StoredSeconds.Add(Time::SecondsToTicks(Seconds, Mapping), Seconds);
				}
			}
		}
		return StoredSeconds;
	}

	double KeySeconds(double TimeCode, const TMap<double, double>& StoredSeconds, const FTimeMapping& Mapping)
	{
		const double* Stored = StoredSeconds.Find(Time::TimeCodeToTicks(TimeCode, Mapping));
		return Stored ? *Stored : Time::TimeCodeToSeconds(TimeCode, Mapping);
	}
}
#endif // USE_USD_SDK
