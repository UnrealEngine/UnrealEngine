// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Curves/RichCurve.h"
#include "UObject/Class.h"

namespace RichCurveKeyEqualityTest
{
	// Weights that differ from each other, and from the 1/3 that evaluation uses for an unweighted side.
	constexpr float LowWeight = 0.1f;
	constexpr float HighWeight = 0.6f;

	// Each TestKeysUnequal case below changes the value at MidTime by at least 0.25.
	constexpr float MidTime = 0.5f;
	constexpr float EvalTolerance = 1.0e-3f;

	/** The key of a two-key curve that a case changes. The other key is a flat, unweighted cubic key. */
	enum class EChangedKeyPosition
	{
		Start,
		End,
	};

	const TCHAR* GetInterpModeName(ERichCurveInterpMode InterpMode)
	{
		switch (InterpMode)
		{
		case RCIM_Linear:
			return TEXT("Linear");
		case RCIM_Constant:
			return TEXT("Constant");
		case RCIM_Cubic:
			return TEXT("Cubic");
		default:
			return TEXT("None");
		}
	}

	const TCHAR* GetWeightModeName(ERichCurveTangentWeightMode WeightMode)
	{
		switch (WeightMode)
		{
		case RCTWM_WeightedArrive:
			return TEXT("Arrive");
		case RCTWM_WeightedLeave:
			return TEXT("Leave");
		case RCTWM_WeightedBoth:
			return TEXT("Both");
		default:
			return TEXT("None");
		}
	}

	// The comparison that delta serialization, reset to default and Python == use on curves.
	bool CompareAsStruct(const FRichCurve& CurveA, const FRichCurve& CurveB)
	{
		return FRichCurve::StaticStruct()->CompareScriptStruct(&CurveA, &CurveB, PPF_None);
	}

	// A flat cubic key with user tangents, so that SetKeys keeps the tangents of the test.
	FRichCurveKey MakeCubicKey(float Time, float Value, ERichCurveTangentWeightMode WeightMode)
	{
		FRichCurveKey Key(Time, Value, 0.0f, 0.0f, RCIM_Cubic);
		Key.TangentMode = RCTM_User;
		Key.TangentWeightMode = WeightMode;
		return Key;
	}

	// A curve from (0, 0) to (1, 1), with ChangedKey in the position that ChangedKeyPosition names.
	FRichCurve MakeCurve(EChangedKeyPosition ChangedKeyPosition, const FRichCurveKey& ChangedKey)
	{
		FRichCurve Curve;
		if (ChangedKeyPosition == EChangedKeyPosition::Start)
		{
			Curve.SetKeys({ ChangedKey, MakeCubicKey(1.0f, 1.0f, RCTWM_WeightedNone) });
		}
		else
		{
			Curve.SetKeys({ MakeCubicKey(0.0f, 0.0f, RCTWM_WeightedNone), ChangedKey });
		}
		return Curve;
	}

	// The evaluation check proves that the difference between KeyA and KeyB is visible, so every compare must report it.
	void TestKeysUnequal(FAutomationTestBase& Test, const FString& CaseName, EChangedKeyPosition ChangedKeyPosition,
		const FRichCurveKey& KeyA, const FRichCurveKey& KeyB)
	{
		const FRichCurve CurveA = MakeCurve(ChangedKeyPosition, KeyA);
		const FRichCurve CurveB = MakeCurve(ChangedKeyPosition, KeyB);
		Test.TestFalse(FString::Printf(TEXT("%s: the curves evaluate differently"), *CaseName),
			FMath::IsNearlyEqual(CurveA.Eval(MidTime), CurveB.Eval(MidTime), EvalTolerance));
		Test.TestFalse(FString::Printf(TEXT("%s: the keys compare unequal"), *CaseName), KeyA == KeyB);
		Test.TestFalse(FString::Printf(TEXT("%s: the curves compare unequal"), *CaseName), CurveA == CurveB);
		Test.TestFalse(FString::Printf(TEXT("%s: the curves compare unequal as structs"), *CaseName), CompareAsStruct(CurveA, CurveB));
	}

	// The evaluation check proves that the difference between KeyA and KeyB is not visible, so no compare may report it.
	void TestKeysEqual(FAutomationTestBase& Test, const FString& CaseName, EChangedKeyPosition ChangedKeyPosition,
		const FRichCurveKey& KeyA, const FRichCurveKey& KeyB)
	{
		const FRichCurve CurveA = MakeCurve(ChangedKeyPosition, KeyA);
		const FRichCurve CurveB = MakeCurve(ChangedKeyPosition, KeyB);
		Test.TestTrue(FString::Printf(TEXT("%s: the curves evaluate the same"), *CaseName),
			FMath::IsNearlyEqual(CurveA.Eval(MidTime), CurveB.Eval(MidTime), EvalTolerance));
		Test.TestTrue(FString::Printf(TEXT("%s: the keys compare equal"), *CaseName), KeyA == KeyB);
		Test.TestTrue(FString::Printf(TEXT("%s: the curves compare equal"), *CaseName), CurveA == CurveB);
		Test.TestTrue(FString::Printf(TEXT("%s: the curves compare equal as structs"), *CaseName), CompareAsStruct(CurveA, CurveB));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRichCurveKeyEqualityTest,
	"System.Engine.Curves.RichCurveKey.Equality",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRichCurveKeyEqualityTest::RunTest(const FString& Parameters)
{
	using namespace RichCurveKeyEqualityTest;

	// Each always-compared field makes keys unequal on its own.
	// TangentMode does not change evaluation, but it is compared because it controls how tangent edits behave.
	{
		const FRichCurveKey BaseKey = MakeCubicKey(0.0f, 0.0f, RCTWM_WeightedNone);
		const auto TestFieldCompared = [this, &BaseKey](const TCHAR* FieldName, const FRichCurveKey& ChangedKey)
		{
			TestFalse(FString::Printf(TEXT("Keys with a different %s compare unequal"), FieldName), BaseKey == ChangedKey);
		};

		FRichCurveKey ChangedKey = BaseKey;
		ChangedKey.Time = 0.5f;
		TestFieldCompared(TEXT("Time"), ChangedKey);

		ChangedKey = BaseKey;
		ChangedKey.Value = 0.5f;
		TestFieldCompared(TEXT("Value"), ChangedKey);

		ChangedKey = BaseKey;
		ChangedKey.InterpMode = RCIM_Linear;
		TestFieldCompared(TEXT("InterpMode"), ChangedKey);

		ChangedKey = BaseKey;
		ChangedKey.TangentMode = RCTM_Break;
		TestFieldCompared(TEXT("TangentMode"), ChangedKey);

		ChangedKey = BaseKey;
		ChangedKey.TangentWeightMode = RCTWM_WeightedArrive;
		TestFieldCompared(TEXT("TangentWeightMode"), ChangedKey);
	}

	// The leave data shapes the segment after the key. Evaluation interpolates RCIM_None keys as cubic.
	for (const ERichCurveInterpMode InterpMode : { RCIM_Cubic, RCIM_None })
	{
		{
			FRichCurveKey KeyA = MakeCubicKey(0.0f, 0.0f, RCTWM_WeightedNone);
			KeyA.InterpMode = InterpMode;
			FRichCurveKey KeyB = KeyA;
			KeyB.LeaveTangent = 2.0f;
			TestKeysUnequal(*this, FString::Printf(TEXT("Leave tangent, %s key"), GetInterpModeName(InterpMode)),
				EChangedKeyPosition::Start, KeyA, KeyB);
		}

		// Both modes that use the leave weight.
		for (const ERichCurveTangentWeightMode WeightMode : { RCTWM_WeightedLeave, RCTWM_WeightedBoth })
		{
			FRichCurveKey KeyA = MakeCubicKey(0.0f, 0.0f, WeightMode);
			KeyA.InterpMode = InterpMode;
			FRichCurveKey KeyB = KeyA;
			KeyA.LeaveTangentWeight = LowWeight;
			KeyB.LeaveTangentWeight = HighWeight;
			TestKeysUnequal(*this, FString::Printf(TEXT("Leave weight, %s key, %s mode"), GetInterpModeName(InterpMode), GetWeightModeName(WeightMode)),
				EChangedKeyPosition::Start, KeyA, KeyB);
		}
	}

	// The arrive weight is read when the previous key is cubic, whatever the interp mode of this key is.
	for (const ERichCurveInterpMode InterpMode : { RCIM_Linear, RCIM_Cubic })
	{
		for (const ERichCurveTangentWeightMode WeightMode : { RCTWM_WeightedArrive, RCTWM_WeightedBoth })
		{
			FRichCurveKey KeyA = MakeCubicKey(1.0f, 1.0f, WeightMode);
			KeyA.InterpMode = InterpMode;
			FRichCurveKey KeyB = KeyA;
			KeyA.ArriveTangentWeight = LowWeight;
			KeyB.ArriveTangentWeight = HighWeight;
			TestKeysUnequal(*this, FString::Printf(TEXT("Arrive weight, %s key, %s mode"), GetInterpModeName(InterpMode), GetWeightModeName(WeightMode)),
				EChangedKeyPosition::End, KeyA, KeyB);
		}
	}

	// The arrive tangent is read when the previous key is cubic, so it matters on a key that is not cubic.
	{
		FRichCurveKey KeyA = MakeCubicKey(1.0f, 1.0f, RCTWM_WeightedNone);
		KeyA.InterpMode = RCIM_Linear;
		FRichCurveKey KeyB = KeyA;
		KeyB.ArriveTangent = 2.0f;
		TestKeysUnequal(*this, TEXT("Arrive tangent"), EChangedKeyPosition::End, KeyA, KeyB);
	}

	// A copy of a key that uses every tangent field compares equal.
	{
		FRichCurveKey KeyA = MakeCubicKey(0.0f, 0.0f, RCTWM_WeightedBoth);
		KeyA.ArriveTangent = 1.0f;
		KeyA.LeaveTangent = 2.0f;
		KeyA.ArriveTangentWeight = LowWeight;
		KeyA.LeaveTangentWeight = HighWeight;
		const FRichCurveKey KeyB = KeyA;
		TestKeysEqual(*this, TEXT("Identical keys"), EChangedKeyPosition::Start, KeyA, KeyB);
	}

	// Data that evaluation never reads does not make keys unequal.
	{
		FRichCurveKey KeyA = MakeCubicKey(0.0f, 0.0f, RCTWM_WeightedNone);
		FRichCurveKey KeyB = KeyA;
		KeyA.ArriveTangentWeight = LowWeight;
		KeyA.LeaveTangentWeight = LowWeight;
		KeyB.ArriveTangentWeight = HighWeight;
		KeyB.LeaveTangentWeight = HighWeight;
		TestKeysEqual(*this, TEXT("Unweighted keys ignore both weights"), EChangedKeyPosition::Start, KeyA, KeyB);
	}
	{
		FRichCurveKey KeyA = MakeCubicKey(0.0f, 0.0f, RCTWM_WeightedArrive);
		FRichCurveKey KeyB = KeyA;
		KeyA.LeaveTangentWeight = LowWeight;
		KeyB.LeaveTangentWeight = HighWeight;
		TestKeysEqual(*this, TEXT("Arrive-weighted keys ignore the leave weight"), EChangedKeyPosition::Start, KeyA, KeyB);
	}
	{
		FRichCurveKey KeyA = MakeCubicKey(0.0f, 0.0f, RCTWM_WeightedLeave);
		FRichCurveKey KeyB = KeyA;
		KeyA.ArriveTangentWeight = LowWeight;
		KeyB.ArriveTangentWeight = HighWeight;
		TestKeysEqual(*this, TEXT("Leave-weighted keys ignore the arrive weight"), EChangedKeyPosition::Start, KeyA, KeyB);
	}
	for (const ERichCurveInterpMode InterpMode : { RCIM_Linear, RCIM_Constant })
	{
		FRichCurveKey KeyA = MakeCubicKey(0.0f, 0.0f, RCTWM_WeightedBoth);
		KeyA.InterpMode = InterpMode;
		FRichCurveKey KeyB = KeyA;
		KeyA.LeaveTangent = 1.0f;
		KeyA.LeaveTangentWeight = LowWeight;
		KeyB.LeaveTangent = 2.0f;
		KeyB.LeaveTangentWeight = HighWeight;
		TestKeysEqual(*this, FString::Printf(TEXT("%s keys ignore the leave tangent and the leave weight"), GetInterpModeName(InterpMode)),
			EChangedKeyPosition::Start, KeyA, KeyB);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
