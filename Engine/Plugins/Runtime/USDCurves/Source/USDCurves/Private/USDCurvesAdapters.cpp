// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "USDCurvesAdapters.h"

#include "Containers/ArrayView.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"

#include <cmath>

namespace UE::USDCurves
{
	namespace AdaptersPrivate
	{
		/**
		 * The indices of the times in time order, each with its time as a float. A time that narrows onto the previous one takes the next float,
		 * so keys closer than a float step, such as a switch's keys a tick apart, stay apart and in order.
		 */
		TArray<TPair<float, int32>> ToFloatTimes(TConstArrayView<double> Times)
		{
			TArray<int32> Order;
			Order.Reserve(Times.Num());
			for (int32 Index = 0; Index < Times.Num(); ++Index)
			{
				Order.Add(Index);
			}
			Order.StableSort([Times](int32 A, int32 B) { return Times[A] < Times[B]; });
			TArray<TPair<float, int32>> Result;
			Result.Reserve(Order.Num());
			for (const int32 Index : Order)
			{
				float Time = static_cast<float>(Times[Index]);
				if (!Result.IsEmpty() && Time <= Result.Last().Key)
				{
					Time = std::nextafter(Result.Last().Key, TNumericLimits<float>::Max());
				}
				Result.Emplace(Time, Index);
			}
			return Result;
		}

		TArray<double> KeyTimes(const FCurve& Curve)
		{
			TArray<double> Times;
			Times.Reserve(Curve.Keys.Num());
			for (const FCurveKey& Key : Curve.Keys)
			{
				Times.Add(Key.Time);
			}
			return Times;
		}
	}

	FCurve FromRichCurve(const FRichCurve& Curve, const FString& Name)
	{
		FCurve Result;
		Result.Name = Name;
		Result.ValueType = ECurveValueType::Float;
		for (const FRichCurveKey& Key : Curve.GetConstRefOfKeys())
		{
			FCurveKey& Out = Result.Keys.AddDefaulted_GetRef();
			Out.Time = Key.Time;
			Out.Value = Key.Value;
			Out.InterpMode = Key.InterpMode;
			Out.TangentMode = Key.TangentMode;
			Out.WeightMode = Key.TangentWeightMode;
			Out.ArriveTangent = Key.ArriveTangent;
			Out.LeaveTangent = Key.LeaveTangent;
			Out.ArriveWeight = Key.ArriveTangentWeight;
			Out.LeaveWeight = Key.LeaveTangentWeight;
		}
		Result.PreInfinity = Curve.PreInfinityExtrap;
		Result.PostInfinity = Curve.PostInfinityExtrap;
		if (Curve.GetDefaultValue() != MAX_flt)
		{
			Result.DefaultValue = Curve.GetDefaultValue();
		}
		return Result;
	}

	void ToRichCurve(const FCurve& Curve, FRichCurve& OutCurve)
	{
		OutCurve = FRichCurve();
		// Assigning keeps the old key handles; Reset clears them
		OutCurve.Reset();
		for (const TPair<float, int32>& Entry : AdaptersPrivate::ToFloatTimes(AdaptersPrivate::KeyTimes(Curve)))
		{
			const FCurveKey& Key = Curve.Keys[Entry.Value];
			FRichCurveKey& Out = OutCurve.GetKey(OutCurve.AddKey(Entry.Key, static_cast<float>(Key.Value)));
			Out.InterpMode = Key.InterpMode;
			Out.TangentMode = Key.TangentMode;
			Out.TangentWeightMode = Key.WeightMode;
			Out.ArriveTangent = static_cast<float>(Key.ArriveTangent);
			Out.LeaveTangent = static_cast<float>(Key.LeaveTangent);
			Out.ArriveTangentWeight = static_cast<float>(Key.ArriveWeight);
			Out.LeaveTangentWeight = static_cast<float>(Key.LeaveWeight);
		}
		OutCurve.PreInfinityExtrap = Curve.PreInfinity;
		OutCurve.PostInfinityExtrap = Curve.PostInfinity;
		if (Curve.DefaultValue.IsSet())
		{
			OutCurve.SetDefaultValue(static_cast<float>(Curve.DefaultValue.GetValue()));
		}
		else
		{
			OutCurve.ClearDefaultValue();
		}
	}

	FCurve FromSimpleCurve(const FSimpleCurve& Curve, const FString& Name)
	{
		FCurve Result;
		Result.Name = Name;
		Result.ValueType = ECurveValueType::Float;
		for (const FSimpleCurveKey& Key : Curve.GetConstRefOfKeys())
		{
			FCurveKey& Out = Result.Keys.AddDefaulted_GetRef();
			Out.Time = Key.Time;
			Out.Value = Key.Value;
			// FSimpleCurve evaluates every interpolation but Constant as Linear
			Out.InterpMode = Curve.InterpMode == RCIM_Constant ? RCIM_Constant : RCIM_Linear;
			Out.TangentMode = RCTM_User;
		}
		Result.PreInfinity = Curve.PreInfinityExtrap;
		Result.PostInfinity = Curve.PostInfinityExtrap;
		if (Curve.GetDefaultValue() != MAX_flt)
		{
			Result.DefaultValue = Curve.GetDefaultValue();
		}
		return Result;
	}

	void ToSimpleCurve(const FCurve& Curve, FSimpleCurve& OutCurve)
	{
		OutCurve = FSimpleCurve();
		const ERichCurveInterpMode InterpMode = Curve.Keys.IsEmpty() ? RCIM_Linear : Curve.Keys[0].InterpMode;
		OutCurve.SetKeyInterpMode(InterpMode == RCIM_Cubic ? RCIM_Linear : InterpMode);
		TArray<FSimpleCurveKey> Keys;
		Keys.Reserve(Curve.Keys.Num());
		for (const TPair<float, int32>& Entry : AdaptersPrivate::ToFloatTimes(AdaptersPrivate::KeyTimes(Curve)))
		{
			Keys.Emplace(Entry.Key, static_cast<float>(Curve.Keys[Entry.Value].Value));
		}
		// SetKeys takes the keys in one pass, where AddKey searches from the first key, and clears the key handles the assignment keeps
		OutCurve.SetKeys(Keys);
		OutCurve.PreInfinityExtrap = Curve.PreInfinity;
		OutCurve.PostInfinityExtrap = Curve.PostInfinity;
		if (Curve.DefaultValue.IsSet())
		{
			OutCurve.SetDefaultValue(static_cast<float>(Curve.DefaultValue.GetValue()));
		}
		else
		{
			OutCurve.ClearDefaultValue();
		}
	}

	FDiscreteCurve FromIntegralCurve(const FIntegralCurve& Curve, const FString& Name)
	{
		FDiscreteCurve Result;
		Result.Name = Name;
		Result.ValueType = EDiscreteValueType::Int;
		for (TArray<FIntegralKey>::TConstIterator It = Curve.GetKeyIterator(); It; ++It)
		{
			Result.Times.Add(It->Time);
			Result.IntValues.Add(It->Value);
		}
		Result.bHasDefaultValue = Curve.GetDefaultValue() != MAX_int32;
		Result.IntDefault = Result.bHasDefaultValue ? Curve.GetDefaultValue() : 0;
		Result.bUseDefaultValueBeforeFirstKey = Curve.GetUseDefaultValueBeforeFirstKey();
		return Result;
	}

	void ToIntegralCurve(const FDiscreteCurve& Curve, FIntegralCurve& OutCurve)
	{
		OutCurve = FIntegralCurve();
		const int32 NumKeys = FMath::Min(Curve.Times.Num(), Curve.IntValues.Num());
		for (const TPair<float, int32>& Entry : AdaptersPrivate::ToFloatTimes(MakeArrayView(Curve.Times).Left(NumKeys)))
		{
			OutCurve.AddKey(Entry.Key, Curve.IntValues[Entry.Value]);
		}
		if (Curve.bHasDefaultValue)
		{
			OutCurve.SetDefaultValue(Curve.IntDefault);
		}
		else
		{
			OutCurve.ClearDefaultValue();
		}
		OutCurve.SetUseDefaultValueBeforeFirstKey(Curve.bUseDefaultValueBeforeFirstKey);
	}

	FDiscreteCurve FromNameCurve(const FNameCurve& Curve, const FString& Name)
	{
		FDiscreteCurve Result;
		Result.Name = Name;
		Result.ValueType = EDiscreteValueType::Name;
		for (const FNameCurveKey& Key : Curve.Keys)
		{
			Result.Times.Add(Key.Time);
			Result.NameValues.Add(Key.Value);
		}
		return Result;
	}

	void ToNameCurve(const FDiscreteCurve& Curve, FNameCurve& OutCurve)
	{
		OutCurve = FNameCurve();
		const int32 NumKeys = FMath::Min(Curve.Times.Num(), Curve.NameValues.Num());
		for (const TPair<float, int32>& Entry : AdaptersPrivate::ToFloatTimes(MakeArrayView(Curve.Times).Left(NumKeys)))
		{
			OutCurve.AddKey(Entry.Key, Curve.NameValues[Entry.Value]);
		}
	}

	FDiscreteCurve FromStringCurve(const FStringCurve& Curve, const FString& Name)
	{
		FDiscreteCurve Result;
		Result.Name = Name;
		Result.ValueType = EDiscreteValueType::String;
		for (const FStringCurveKey& Key : Curve.Keys)
		{
			Result.Times.Add(Key.Time);
			Result.StringValues.Add(Key.Value);
		}
		Result.bHasDefaultValue = !Curve.GetDefaultValue().IsEmpty();
		Result.StringDefault = Curve.GetDefaultValue();
		// FStringCurve evaluates to its default before the first key
		Result.bUseDefaultValueBeforeFirstKey = true;
		return Result;
	}

	void ToStringCurve(const FDiscreteCurve& Curve, FStringCurve& OutCurve)
	{
		OutCurve = FStringCurve();
		const int32 NumKeys = FMath::Min(Curve.Times.Num(), Curve.StringValues.Num());
		for (const TPair<float, int32>& Entry : AdaptersPrivate::ToFloatTimes(MakeArrayView(Curve.Times).Left(NumKeys)))
		{
			OutCurve.AddKey(Entry.Key, Curve.StringValues[Entry.Value]);
		}
		// USD holds the first sample before it, which an FStringCurve gives as its default
		if (!Curve.bUseDefaultValueBeforeFirstKey && OutCurve.GetNumKeys() > 0)
		{
			OutCurve.SetDefaultValue(OutCurve.Keys[0].Value);
		}
		else if (Curve.bHasDefaultValue)
		{
			OutCurve.SetDefaultValue(Curve.StringDefault);
		}
		else
		{
			OutCurve.ClearDefaultValue();
		}
	}
}
