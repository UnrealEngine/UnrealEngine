// Copyright Epic Games, Inc. All Rights Reserved.

#include "Curves/RichCurveScriptMethods.h"

#include "CurveScriptingPrivate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RichCurveScriptMethods)

using namespace UE::CurveScripting::Private;

TArray<FRichCurveKey> URichCurveScriptMethods::GetKeys(const FRichCurve& Curve)
{
	return Curve.GetCopyOfKeys();
}

float URichCurveScriptMethods::Evaluate(const FRichCurve& Curve, const float Time)
{
	return CheckFiniteTime(Time) ? Curve.Eval(Time) : 0.f;
}

void URichCurveScriptMethods::SetKeys(FRichCurve& Curve, const TArray<FRichCurveKey>& Keys)
{
	TArray<FRichCurveKey> SortedKeys = Keys;
	if (SortAndValidateKeys(SortedKeys))
	{
		Curve.SetKeys(SortedKeys);
	}
}

void URichCurveScriptMethods::AddKey(FRichCurve& Curve, const float Time, const float Value, const ERichCurveInterpMode InterpMode)
{
	// A key in this mode would be evaluated as cubic, as anything other than constant or linear is
	if (InterpMode == RCIM_None)
	{
		RaiseError(TEXT("A key can't use the None interpolation mode; use linear, constant or cubic"));
		return;
	}

	FRichCurveKey Key(Time, Value);
	Key.InterpMode = InterpMode;

	TArray<FRichCurveKey> NewKeys = Curve.GetCopyOfKeys();
	NewKeys.Add(Key);
	if (SortAndValidateKeys(NewKeys))
	{
		Curve.SetKeys(NewKeys);
	}
}

void URichCurveScriptMethods::RemoveKey(FRichCurve& Curve, const int32 Index)
{
	if (CheckKeyIndex(Index, Curve.GetNumKeys()))
	{
		TArray<FRichCurveKey> RemainingKeys = Curve.GetCopyOfKeys();
		RemainingKeys.RemoveAt(Index);
		Curve.SetKeys(RemainingKeys);
	}
}
