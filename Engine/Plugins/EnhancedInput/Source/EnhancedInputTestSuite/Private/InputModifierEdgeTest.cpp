// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Curves/CurveFloat.h"
#include "EnhancedPlayerInput.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"
#include "InputTestFramework.h"
#include "InputTestTypes.h"
#include "Misc/AutomationTest.h"

// Edge cases of individual modifiers. Most call ModifyRaw directly, which needs no player input.

constexpr auto ModifierEdgeTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;
constexpr auto ModifierEdgeKnownBugTestFlags = ModifierEdgeTestFlags | InputKnownBugTestFlags;

static bool ModifierEdgeTest_IsFinite(const FVector& Value)
{
	return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) && FMath::IsFinite(Value.Z);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputModifierEdgeDegenerateDeadZoneTest, "Input.Modifiers.Edge.DegenerateDeadZoneIsFinite", ModifierEdgeKnownBugTestFlags)

bool FInputModifierEdgeDegenerateDeadZoneTest::RunTest(const FString& Parameters)
{
	// Known bug: the dead zone divides by (UpperThreshold - LowerThreshold). Equal thresholds are only rejected by
	// editor data validation, so a dead zone configured at runtime returns NaN inside the dead zone, even for zero.
	UInputModifierDeadZone* DeadZone = NewObject<UInputModifierDeadZone>();
	DeadZone->LowerThreshold = 0.5f;
	DeadZone->UpperThreshold = 0.5f;
	DeadZone->Type = EDeadZoneType::Axial;

	const FVector Zero = DeadZone->ModifyRaw(nullptr, FInputActionValue(0.f), 0.f).Get<FVector>();
	const FVector Inside = DeadZone->ModifyRaw(nullptr, FInputActionValue(0.2f), 0.f).Get<FVector>();
	const FVector Outside = DeadZone->ModifyRaw(nullptr, FInputActionValue(0.8f), 0.f).Get<FVector>();

	TestTrue(TEXT("Zero input stays finite"), ModifierEdgeTest_IsFinite(Zero));
	TestTrue(TEXT("Input inside the dead zone stays finite"), ModifierEdgeTest_IsFinite(Inside));
	TestTrue(TEXT("Input outside the dead zone stays finite"), ModifierEdgeTest_IsFinite(Outside));
	TestEqual(TEXT("Input inside the dead zone is zero"), Inside.X, 0.0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputModifierEdgeDeadZoneZeroVectorTest, "Input.Modifiers.Edge.DeadZoneZeroVectorAllTypes", ModifierEdgeTestFlags)

bool FInputModifierEdgeDeadZoneZeroVectorTest::RunTest(const FString& Parameters)
{
	const EDeadZoneType DeadZoneTypes[] = { EDeadZoneType::Axial, EDeadZoneType::Radial, EDeadZoneType::UnscaledRadial };
	const EInputActionValueType ValueTypes[] = { EInputActionValueType::Axis1D, EInputActionValueType::Axis2D, EInputActionValueType::Axis3D };

	UInputModifierDeadZone* DeadZone = NewObject<UInputModifierDeadZone>();
	DeadZone->LowerThreshold = 0.2f;
	DeadZone->UpperThreshold = 1.f;

	for (const EDeadZoneType DeadZoneType : DeadZoneTypes)
	{
		DeadZone->Type = DeadZoneType;
		for (const EInputActionValueType ValueType : ValueTypes)
		{
			const FVector Result = DeadZone->ModifyRaw(nullptr, FInputActionValue(ValueType, FVector::ZeroVector), 0.f).Get<FVector>();
			TestEqual(*FString::Printf(TEXT("Zero input stays zero (dead zone type %d, value type %d)"), static_cast<int32>(DeadZoneType), static_cast<int32>(ValueType)), Result, FVector::ZeroVector);
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputModifierEdgeToWorldSpaceTest, "Input.Modifiers.Edge.ToWorldSpaceAxisMapping", ModifierEdgeTestFlags)

bool FInputModifierEdgeToWorldSpaceTest::RunTest(const FString& Parameters)
{
	UInputModifierToWorldSpace* ToWorldSpace = NewObject<UInputModifierToWorldSpace>();

	const FInputActionValue Axis2D = ToWorldSpace->ModifyRaw(nullptr, FInputActionValue(FVector2D(1.0, 2.0)), 0.f);
	TestEqual(TEXT("2D: device Y becomes world forward"), Axis2D.Get<FVector>(), FVector(2.0, 1.0, 0.0));
	TestEqual(TEXT("2D keeps its type"), Axis2D.GetValueType(), EInputActionValueType::Axis2D);

	const FInputActionValue Axis3D = ToWorldSpace->ModifyRaw(nullptr, FInputActionValue(FVector(1.0, 2.0, 3.0)), 0.f);
	TestEqual(TEXT("3D: device Z forward, X right, Y up"), Axis3D.Get<FVector>(), FVector(3.0, 1.0, 2.0));

	const FInputActionValue Axis1D = ToWorldSpace->ModifyRaw(nullptr, FInputActionValue(0.5f), 0.f);
	TestEqual(TEXT("1D is unchanged"), Axis1D.Get<float>(), 0.5f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputModifierEdgeCannotWidenTypeTest, "Input.Modifiers.Edge.ModifierCannotWidenValueType", ModifierEdgeTestFlags)

bool FInputModifierEdgeCannotWidenTypeTest::RunTest(const FString& Parameters)
{
	UWorld* World =
	GIVEN(AnEmptyWorld());
	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Axis1D));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(AModifierIsAppliedToAnActionMapping(Data, NewObject<UTestWidenValueModifier>(), TestContext, TestAction, TestKey));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));

	const FInputActionValue Value = FInputTestHelper::GetActionData(Data, TestAction).GetValue();
	TestEqual(TEXT("The action keeps its value type"), Value.GetValueType(), EInputActionValueType::Axis1D);
	TestEqual(TEXT("The extra components are dropped"), Value.Get<FVector>(), FVector(1.0, 0.0, 0.0));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputModifierEdgeResponseCurveNullAxisTest, "Input.Modifiers.Edge.ResponseCurveUserNullCurveZeroesAxis", ModifierEdgeTestFlags)

bool FInputModifierEdgeResponseCurveNullAxisTest::RunTest(const FString& Parameters)
{
	UCurveFloat* LinearCurve = NewObject<UCurveFloat>();
	const FKeyHandle StartKey = LinearCurve->FloatCurve.AddKey(0.f, 0.f);
	const FKeyHandle EndKey = LinearCurve->FloatCurve.AddKey(1.f, 1.f);
	LinearCurve->FloatCurve.SetKeyInterpMode(StartKey, RCIM_Linear);
	LinearCurve->FloatCurve.SetKeyInterpMode(EndKey, RCIM_Linear);

	UInputModifierResponseCurveUser* ResponseCurve = NewObject<UInputModifierResponseCurveUser>();
	ResponseCurve->ResponseX = LinearCurve;

	// Characterization: an axis without a curve is zeroed rather than passed through.
	const FVector Result = ResponseCurve->ModifyRaw(nullptr, FInputActionValue(FVector2D(0.5, 0.5)), 0.f).Get<FVector>();
	TestEqual(TEXT("X follows its curve"), Result.X, 0.5, 1.e-4);
	TestEqual(TEXT("Y has no curve and is zeroed"), Result.Y, 0.0);

	return true;
}
