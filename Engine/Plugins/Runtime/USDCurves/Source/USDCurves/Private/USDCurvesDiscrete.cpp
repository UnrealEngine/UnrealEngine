// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "USDCurvesConversion.h"

#if USE_USD_SDK
#include "Math/UnrealMathUtility.h"
#include "USDCurvesInternal.h"
#include "USDCurvesKeys.h"
#include "USDCurvesTime.h"

#include "USDIncludesStart.h"
#include "pxr/base/tf/token.h"
#include "pxr/usd/sdf/types.h"
#include "USDIncludesEnd.h"

namespace UE::USDCurves
{
	namespace DiscretePrivate
	{
		pxr::SdfValueTypeName ToValueTypeName(EDiscreteValueType Type)
		{
			switch (Type)
			{
			case EDiscreteValueType::Bool:
				return pxr::SdfValueTypeNames->Bool;
			case EDiscreteValueType::Int:
				return pxr::SdfValueTypeNames->Int;
			case EDiscreteValueType::Int64:
				return pxr::SdfValueTypeNames->Int64;
			case EDiscreteValueType::Enum:
				return pxr::SdfValueTypeNames->UChar;
			case EDiscreteValueType::Name:
				return pxr::SdfValueTypeNames->Token;
			default:
				return pxr::SdfValueTypeNames->String;
			}
		}

		bool ToDiscreteType(const pxr::SdfValueTypeName& TypeName, EDiscreteValueType& OutType)
		{
			if (TypeName == pxr::SdfValueTypeNames->Bool)
			{
				OutType = EDiscreteValueType::Bool;
			}
			else if (TypeName == pxr::SdfValueTypeNames->Int)
			{
				OutType = EDiscreteValueType::Int;
			}
			else if (TypeName == pxr::SdfValueTypeNames->Int64)
			{
				OutType = EDiscreteValueType::Int64;
			}
			else if (TypeName == pxr::SdfValueTypeNames->UChar)
			{
				OutType = EDiscreteValueType::Enum;
			}
			else if (TypeName == pxr::SdfValueTypeNames->Token)
			{
				OutType = EDiscreteValueType::Name;
			}
			else if (TypeName == pxr::SdfValueTypeNames->String)
			{
				OutType = EDiscreteValueType::String;
			}
			else
			{
				return false;
			}
			return true;
		}

		int32 NumValues(const FDiscreteCurve& Curve)
		{
			switch (Curve.ValueType)
			{
			case EDiscreteValueType::Bool:
				return Curve.BoolValues.Num();
			case EDiscreteValueType::Int:
			case EDiscreteValueType::Enum:
				return Curve.IntValues.Num();
			case EDiscreteValueType::Int64:
				return Curve.Int64Values.Num();
			case EDiscreteValueType::Name:
				return Curve.NameValues.Num();
			default:
				return Curve.StringValues.Num();
			}
		}

		/** The value at an index of the curve's array, or the default for INDEX_NONE. */
		pxr::VtValue ToValue(const FDiscreteCurve& Curve, int32 Index)
		{
			const bool bDefault = Index == INDEX_NONE;
			switch (Curve.ValueType)
			{
			case EDiscreteValueType::Bool:
				return pxr::VtValue(static_cast<bool>(bDefault ? Curve.BoolDefault : Curve.BoolValues[Index]));
			case EDiscreteValueType::Int:
				return pxr::VtValue(static_cast<int>(bDefault ? Curve.IntDefault : Curve.IntValues[Index]));
			case EDiscreteValueType::Int64:
				return pxr::VtValue(static_cast<int64_t>(bDefault ? Curve.Int64Default : Curve.Int64Values[Index]));
			case EDiscreteValueType::Enum:
				return pxr::VtValue(static_cast<unsigned char>(bDefault ? Curve.IntDefault : Curve.IntValues[Index]));
			case EDiscreteValueType::Name:
				return pxr::VtValue(pxr::TfToken(Internal::ToStdString((bDefault ? Curve.NameDefault : Curve.NameValues[Index]).ToString())));
			default:
				return pxr::VtValue(Internal::ToStdString(bDefault ? Curve.StringDefault : Curve.StringValues[Index]));
			}
		}

		/** Reads a value of the curve's type into the default, or appends it to the curve's array; false when it is of another type. */
		bool ReadValue(FDiscreteCurve& Curve, const pxr::VtValue& Value, bool bDefault)
		{
			switch (Curve.ValueType)
			{
			case EDiscreteValueType::Bool:
				if (!Value.IsHolding<bool>())
				{
					return false;
				}
				if (bDefault)
				{
					Curve.BoolDefault = Value.UncheckedGet<bool>();
				}
				else
				{
					Curve.BoolValues.Add(Value.UncheckedGet<bool>());
				}
				return true;
			case EDiscreteValueType::Int64:
				if (!Value.IsHolding<int64_t>())
				{
					return false;
				}
				if (bDefault)
				{
					Curve.Int64Default = Value.UncheckedGet<int64_t>();
				}
				else
				{
					Curve.Int64Values.Add(Value.UncheckedGet<int64_t>());
				}
				return true;
			case EDiscreteValueType::Int:
			case EDiscreteValueType::Enum:
			{
				const bool bEnum = Curve.ValueType == EDiscreteValueType::Enum;
				if (bEnum ? !Value.IsHolding<unsigned char>() : !Value.IsHolding<int>())
				{
					return false;
				}
				const int32 Number = bEnum ? static_cast<int32>(Value.UncheckedGet<unsigned char>()) : static_cast<int32>(Value.UncheckedGet<int>());
				if (bDefault)
				{
					Curve.IntDefault = Number;
				}
				else
				{
					Curve.IntValues.Add(Number);
				}
				return true;
			}
			case EDiscreteValueType::Name:
			{
				if (!Value.IsHolding<pxr::TfToken>())
				{
					return false;
				}
				const FName Name(UTF8_TO_TCHAR(Value.UncheckedGet<pxr::TfToken>().GetText()));
				if (bDefault)
				{
					Curve.NameDefault = Name;
				}
				else
				{
					Curve.NameValues.Add(Name);
				}
				return true;
			}
			default:
			{
				if (!Value.IsHolding<std::string>())
				{
					return false;
				}
				const FString Text = Internal::ToFString(Value.UncheckedGet<std::string>());
				if (bDefault)
				{
					Curve.StringDefault = Text;
				}
				else
				{
					Curve.StringValues.Add(Text);
				}
				return true;
			}
			}
		}
	}

	FCurveAttributeData DiscreteCurveToUsd(const FDiscreteCurve& Curve, const FTimeMapping& Mapping)
	{
		FCurveAttributeData Data;
		Data.ValueType = DiscretePrivate::ToValueTypeName(Curve.ValueType);
		const int32 NumKeys = FMath::Min(Curve.Times.Num(), DiscretePrivate::NumValues(Curve));
		TArray<double> Seconds;
		Seconds.Reserve(NumKeys);
		double LastTimeCode = 0.0;
		for (int32 Index = 0; Index < NumKeys; ++Index)
		{
			// One sample per tick: the last of the keys at each
			const double TimeCode = Time::KeyTimeCode(Curve.Times[Index], Mapping);
			Data.TimeSamples[TimeCode] = DiscretePrivate::ToValue(Curve, Index);
			if (!Seconds.IsEmpty() && TimeCode == LastTimeCode)
			{
				Seconds.Last() = Curve.Times[Index];
			}
			else
			{
				Seconds.Add(Curve.Times[Index]);
			}
			LastTimeCode = TimeCode;
		}
		if (Curve.bHasDefaultValue)
		{
			Data.DefaultValue = DiscretePrivate::ToValue(Curve, INDEX_NONE);
		}
		Internal::WriteCommonKeys(Data.CustomData, Curve.Name, Curve.PreInfinity, Curve.PostInfinity, Curve.Timecode, Mapping);
		Internal::WriteSeconds(Data.CustomData, Seconds);
		if (Curve.ValueType == EDiscreteValueType::Enum && !Curve.EnumPath.IsEmpty())
		{
			Data.CustomData.SetValueAtPath(Keys::Enum, pxr::VtValue(Internal::ToStdString(Curve.EnumPath)));
		}
		if (Curve.bUseDefaultValueBeforeFirstKey)
		{
			Data.CustomData.SetValueAtPath(Keys::UseDefaultValueBeforeFirstKey, pxr::VtValue(true));
		}
		return Data;
	}

	bool UsdToDiscreteCurve(const FCurveAttributeData& Data, const FTimeMapping& Mapping, FDiscreteCurve& OutCurve, FString& OutError)
	{
		const TOptional<int32> Version = Internal::GetVersion(Data.CustomData);
		if (Version.IsSet() && Version.GetValue() > Keys::CurrentVersion)
		{
			OutError = FString::Printf(TEXT("curve:version %d is newer than %d, the version this reader knows"), Version.GetValue(), Keys::CurrentVersion);
			return false;
		}

		FDiscreteCurve Curve;
		if (!DiscretePrivate::ToDiscreteType(Data.ValueType, Curve.ValueType))
		{
			OutError = TEXT("The attribute is not a discrete curve: it isn't a bool, int, int64, uchar, token or string attribute");
			return false;
		}
		const TMap<double, double> StoredSeconds = Internal::ReadSeconds(Data.CustomData, Mapping);
		for (const std::pair<const double, pxr::VtValue>& Sample : Data.TimeSamples)
		{
			if (Sample.second.IsHolding<pxr::SdfValueBlock>())
			{
				OutError = FString::Printf(TEXT("The time sample at %g is blocked, which Unreal curves can't hold"), Sample.first);
				return false;
			}
			if (!DiscretePrivate::ReadValue(Curve, Sample.second, false))
			{
				OutError = FString::Printf(TEXT("The time sample at %g isn't of the attribute's type"), Sample.first);
				return false;
			}
			Curve.Times.Add(Internal::KeySeconds(Sample.first, StoredSeconds, Mapping));
		}
		if (!Data.DefaultValue.IsEmpty())
		{
			Curve.bHasDefaultValue = DiscretePrivate::ReadValue(Curve, Data.DefaultValue, true);
		}

		Internal::ReadCommonKeys(Data.CustomData, Mapping, Curve.Name, Curve.PreInfinity, Curve.PostInfinity, Curve.Timecode);
		if (Curve.ValueType == EDiscreteValueType::Enum)
		{
			const char* EnumPath = Internal::GetString(Data.CustomData, Keys::Enum);
			Curve.EnumPath = EnumPath ? FString(UTF8_TO_TCHAR(EnumPath)) : FString();
		}
		const pxr::VtValue* UseDefault = Data.CustomData.GetValueAtPath(Keys::UseDefaultValueBeforeFirstKey);
		Curve.bUseDefaultValueBeforeFirstKey = UseDefault && UseDefault->IsHolding<bool>() && UseDefault->UncheckedGet<bool>();
		OutCurve = MoveTemp(Curve);
		return true;
	}
}
#endif // USE_USD_SDK
