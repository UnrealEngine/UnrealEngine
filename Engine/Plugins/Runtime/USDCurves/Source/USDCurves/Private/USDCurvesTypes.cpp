// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "USDCurvesTypes.h"

#include "Algo/Compare.h"

namespace UE::USDCurves
{
	namespace TypesPrivate
	{
		/** Case-sensitive, as names keep their case in the editor and programs, where this UncookedOnly module loads. */
		bool AreNamesEqual(const FName& A, const FName& B)
		{
			return A.IsEqual(B, ENameCase::CaseSensitive);
		}

		bool AreStringsEqual(const FString& A, const FString& B)
		{
			return A.Equals(B, ESearchCase::CaseSensitive);
		}
	}

	bool FCurveKey::operator==(const FCurveKey& Other) const
	{
		return Time == Other.Time && Value == Other.Value && InterpMode == Other.InterpMode && TangentMode == Other.TangentMode && WeightMode == Other.WeightMode
			&& ArriveTangent == Other.ArriveTangent && LeaveTangent == Other.LeaveTangent && ArriveWeight == Other.ArriveWeight && LeaveWeight == Other.LeaveWeight;
	}

	bool FCurveTimecode::operator==(const FCurveTimecode& Other) const
	{
		return Timecode == Other.Timecode && Timecode.bDropFrameFormat == Other.Timecode.bDropFrameFormat && Rate == Other.Rate && Seconds == Other.Seconds
			&& TypesPrivate::AreStringsEqual(Slate, Other.Slate);
	}

	bool FCurve::operator==(const FCurve& Other) const
	{
		return TypesPrivate::AreStringsEqual(Name, Other.Name) && ValueType == Other.ValueType && Keys == Other.Keys && PreInfinity == Other.PreInfinity
			&& PostInfinity == Other.PostInfinity
			&& DefaultValue == Other.DefaultValue && Timecode == Other.Timecode;
	}

	bool FDiscreteCurve::operator==(const FDiscreteCurve& Other) const
	{
		const bool bDefaultsEqual = bHasDefaultValue == Other.bHasDefaultValue && (!bHasDefaultValue || (BoolDefault == Other.BoolDefault && IntDefault == Other.IntDefault && Int64Default == Other.Int64Default
			&& TypesPrivate::AreNamesEqual(NameDefault, Other.NameDefault) && TypesPrivate::AreStringsEqual(StringDefault, Other.StringDefault)));
		return TypesPrivate::AreStringsEqual(Name, Other.Name) && ValueType == Other.ValueType && Times == Other.Times && BoolValues == Other.BoolValues
			&& IntValues == Other.IntValues && Int64Values == Other.Int64Values && Algo::Compare(NameValues, Other.NameValues, &TypesPrivate::AreNamesEqual)
			&& Algo::Compare(StringValues, Other.StringValues, &TypesPrivate::AreStringsEqual) && bDefaultsEqual && PreInfinity == Other.PreInfinity
			&& PostInfinity == Other.PostInfinity && TypesPrivate::AreStringsEqual(EnumPath, Other.EnumPath)
			&& bUseDefaultValueBeforeFirstKey == Other.bUseDefaultValueBeforeFirstKey && Timecode == Other.Timecode;
	}

	FShapeRules FShapeRules::RichCurve()
	{
		return FShapeRules();
	}
}
