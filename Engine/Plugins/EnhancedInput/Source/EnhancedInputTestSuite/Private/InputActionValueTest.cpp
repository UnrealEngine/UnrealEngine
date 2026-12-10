// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EnhancedInputLibrary.h"
#include "EnhancedPlayerInput.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "InputCoreTypes.h"
#include "InputTestFramework.h"
#include "InputTriggers.h"
#include "Misc/AutomationTest.h"

// Tests for FInputActionValue and the Enhanced Input library conversions. All but the last test are pure value tests.

constexpr auto ValueTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputValueTypedConstructorTest, "Input.Value.TypedConstructorTruncates", ValueTestFlags)

bool FInputValueTypedConstructorTest::RunTest(const FString& Parameters)
{
	const FVector Source(1.0, 2.0, 3.0);

	TestEqual(TEXT("Boolean keeps X only"), FInputActionValue(EInputActionValueType::Boolean, Source).Get<FVector>(), FVector(1.0, 0.0, 0.0));
	TestEqual(TEXT("Axis1D keeps X only"), FInputActionValue(EInputActionValueType::Axis1D, Source).Get<FVector>(), FVector(1.0, 0.0, 0.0));
	TestEqual(TEXT("Axis2D keeps X and Y"), FInputActionValue(EInputActionValueType::Axis2D, Source).Get<FVector>(), FVector(1.0, 2.0, 0.0));
	TestEqual(TEXT("Axis3D keeps everything"), FInputActionValue(EInputActionValueType::Axis3D, Source).Get<FVector>(), Source);

	TestEqual(TEXT("bool constructor type"), FInputActionValue(true).GetValueType(), EInputActionValueType::Boolean);
	TestEqual(TEXT("bool constructor value"), FInputActionValue(true).Get<float>(), 1.f);
	TestEqual(TEXT("float constructor type"), FInputActionValue(0.5f).GetValueType(), EInputActionValueType::Axis1D);
	TestEqual(TEXT("FVector2D constructor type"), FInputActionValue(FVector2D(1.0, 2.0)).GetValueType(), EInputActionValueType::Axis2D);
	TestEqual(TEXT("FVector constructor type"), FInputActionValue(Source).GetValueType(), EInputActionValueType::Axis3D);

	TestEqual(TEXT("Digital key"), FInputActionValue::GetValueTypeFromKey(EKeys::A), EInputActionValueType::Boolean);
	TestEqual(TEXT("1D axis key"), FInputActionValue::GetValueTypeFromKey(EKeys::Gamepad_LeftX), EInputActionValueType::Axis1D);
	TestEqual(TEXT("2D axis key"), FInputActionValue::GetValueTypeFromKey(EKeys::Gamepad_Left2D), EInputActionValueType::Axis2D);
	TestEqual(TEXT("3D axis key"), FInputActionValue::GetValueTypeFromKey(EKeys::Tilt), EInputActionValueType::Axis3D);
	TestEqual(TEXT("A value made from a key takes the key's type"), FInputActionValue(EKeys::Gamepad_Left2D).GetValueType(), EInputActionValueType::Axis2D);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputValueConvertToTypeTest, "Input.Value.ConvertToTypeDropsComponents", ValueTestFlags)

bool FInputValueConvertToTypeTest::RunTest(const FString& Parameters)
{
	FInputActionValue Value(FVector(1.0, 2.0, 3.0));

	Value.ConvertToType(EInputActionValueType::Axis1D);
	TestEqual(TEXT("Converted type"), Value.GetValueType(), EInputActionValueType::Axis1D);
	TestEqual(TEXT("Converting down drops Y and Z"), Value.Get<FVector>(), FVector(1.0, 0.0, 0.0));

	Value.ConvertToType(EInputActionValueType::Axis3D);
	TestEqual(TEXT("Converting back up does not restore the dropped components"), Value.Get<FVector>(), FVector(1.0, 0.0, 0.0));

	FInputActionValue SameType(FVector2D(4.0, 5.0));
	SameType.ConvertToType(FInputActionValue(FVector2D::ZeroVector));
	TestEqual(TEXT("Converting to the same type keeps the value"), SameType.Get<FVector>(), FVector(4.0, 5.0, 0.0));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputValueMagnitudeTest, "Input.Value.MagnitudePerType", ValueTestFlags)

bool FInputValueMagnitudeTest::RunTest(const FString& Parameters)
{
	// Axis2D ignores Z. The constructor zeroes it already, so read through a converted 3D value.
	FInputActionValue Axis2D(FVector(3.0, 4.0, 12.0));
	Axis2D.ConvertToType(EInputActionValueType::Axis2D);
	TestEqual(TEXT("Axis2D magnitude"), Axis2D.GetMagnitude(), 5.f, KINDA_SMALL_NUMBER);
	TestEqual(TEXT("Axis2D squared magnitude"), Axis2D.GetMagnitudeSq(), 25.f, KINDA_SMALL_NUMBER);

	TestEqual(TEXT("Axis3D magnitude"), FInputActionValue(FVector(3.0, 4.0, 12.0)).GetMagnitude(), 13.f, KINDA_SMALL_NUMBER);
	TestEqual(TEXT("Axis1D squared magnitude"), FInputActionValue(-0.5f).GetMagnitudeSq(), 0.25f, KINDA_SMALL_NUMBER);

	// Characterization: for Boolean and Axis1D values GetMagnitude returns the signed X value, not its absolute value.
	TestEqual(TEXT("Axis1D magnitude keeps the sign"), FInputActionValue(-0.5f).GetMagnitude(), -0.5f, KINDA_SMALL_NUMBER);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputValueNonZeroToleranceTest, "Input.Value.NonZeroTolerance", ValueTestFlags)

bool FInputValueNonZeroToleranceTest::RunTest(const FString& Parameters)
{
	TestFalse(TEXT("Zero is zero"), FInputActionValue(0.f).IsNonZero());
	TestFalse(TEXT("Half the default tolerance is zero"), FInputActionValue(KINDA_SMALL_NUMBER * 0.5f).IsNonZero());
	TestTrue(TEXT("Twice the default tolerance is non-zero"), FInputActionValue(KINDA_SMALL_NUMBER * 2.f).IsNonZero());
	TestTrue(TEXT("A custom tolerance is honored"), FInputActionValue(0.5f).IsNonZero(0.25f));
	TestFalse(TEXT("A larger custom tolerance is honored"), FInputActionValue(0.5f).IsNonZero(0.75f));

	TestTrue(TEXT("A negative value reads as true"), FInputActionValue(-1.f).Get<bool>());
	TestTrue(TEXT("A 2D value with only Y reads as true"), FInputActionValue(FVector2D(0.0, 1.0)).Get<bool>());
	TestFalse(TEXT("A tiny value reads as false"), FInputActionValue(KINDA_SMALL_NUMBER * 0.5f).Get<bool>());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputValueArithmeticTest, "Input.Value.ArithmeticPromotesType", ValueTestFlags)

bool FInputValueArithmeticTest::RunTest(const FString& Parameters)
{
	const FInputActionValue Sum = FInputActionValue(1.f) + FInputActionValue(FVector2D(1.0, 2.0));
	TestEqual(TEXT("Addition takes the wider type"), Sum.GetValueType(), EInputActionValueType::Axis2D);
	TestEqual(TEXT("Addition adds components"), Sum.Get<FVector>(), FVector(2.0, 2.0, 0.0));

	const FInputActionValue Scaled = FInputActionValue(FVector2D(1.0, -2.0)) * 0.5f;
	TestEqual(TEXT("Scaling keeps the type"), Scaled.GetValueType(), EInputActionValueType::Axis2D);
	TestEqual(TEXT("Scaling scales every component"), Scaled.Get<FVector>(), FVector(0.5, -1.0, 0.0));

	FInputActionValue Accumulated(EInputActionValueType::Boolean, FVector::ZeroVector);
	Accumulated += FInputActionValue(0.25f);
	TestEqual(TEXT("+= takes the wider type"), Accumulated.GetValueType(), EInputActionValueType::Axis1D);
	TestEqual(TEXT("+= adds the value"), Accumulated.Get<float>(), 0.25f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputValueLibraryRoundTripTest, "Input.Value.LibraryRoundTrip", ValueTestFlags)

bool FInputValueLibraryRoundTripTest::RunTest(const FString& Parameters)
{
	const FInputActionValue Made = UEnhancedInputLibrary::MakeInputActionValueOfType(1.0, 2.0, 3.0, EInputActionValueType::Axis2D);

	double X = 0.0;
	double Y = 0.0;
	double Z = 0.0;
	EInputActionValueType Type = EInputActionValueType::Boolean;
	UEnhancedInputLibrary::BreakInputActionValue(Made, X, Y, Z, Type);
	TestEqual(TEXT("Break X"), X, 1.0);
	TestEqual(TEXT("Break Y"), Y, 2.0);
	TestEqual(TEXT("Break Z is dropped for Axis2D"), Z, 0.0);
	TestEqual(TEXT("Break type"), Type, EInputActionValueType::Axis2D);

	TestTrue(TEXT("Conv to bool"), UEnhancedInputLibrary::Conv_InputActionValueToBool(Made));
	TestEqual(TEXT("Conv to Axis1D"), UEnhancedInputLibrary::Conv_InputActionValueToAxis1D(Made), 1.0);
	TestTrue(TEXT("Conv to Axis2D"), UEnhancedInputLibrary::Conv_InputActionValueToAxis2D(Made) == FVector2D(1.0, 2.0));
	TestEqual(TEXT("Conv to Axis3D"), UEnhancedInputLibrary::Conv_InputActionValueToAxis3D(Made), FVector(1.0, 2.0, 0.0));

	TestEqual(TEXT("Boolean string"), UEnhancedInputLibrary::Conv_InputActionValueToString(FInputActionValue(true)), FString(TEXT("true")));
	TestEqual(TEXT("Axis1D string"), UEnhancedInputLibrary::Conv_InputActionValueToString(FInputActionValue(0.5f)), FString(TEXT("0.500")));
	TestEqual(TEXT("Axis2D string"), UEnhancedInputLibrary::Conv_InputActionValueToString(Made), FString(TEXT("X=1.000 Y=2.000")));

	TestEqual(TEXT("No trigger event"), UEnhancedInputLibrary::Conv_TriggerEventValueToString(ETriggerEvent::None), FString(TEXT("None")));
	TestEqual(TEXT("Combined trigger events"), UEnhancedInputLibrary::Conv_TriggerEventValueToString(ETriggerEvent::Triggered | ETriggerEvent::Started), FString(TEXT("Triggered|Started")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputValueKeyToActionTypeCoercionTest, "Input.Value.KeyToActionTypeCoercion", ValueTestFlags)

bool FInputValueKeyToActionTypeCoercionTest::RunTest(const FString& Parameters)
{
	UWorld* World =
	GIVEN(AnEmptyWorld());
	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));

	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, EKeys::Gamepad_Left2D));
	AND(AnInputAction(Data, TestAction2, EInputActionValueType::Axis2D));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction2, EKeys::Gamepad_LeftTriggerAxis));
	AND(AnInputAction(Data, TestAction3, EInputActionValueType::Axis1D));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction3, EKeys::Gamepad_Right2D));

	WHEN(AKeyIsActuated(Data, EKeys::Gamepad_LeftY, 1.f));
	AND(AKeyIsActuated(Data, EKeys::Gamepad_LeftTriggerAxis, 0.5f));
	AND(AKeyIsActuated(Data, EKeys::Gamepad_RightX, 0.25f));
	AND(AKeyIsActuated(Data, EKeys::Gamepad_RightY, 0.75f));
	AND(InputIsTicked(Data));

	// Characterization: a Boolean action only reads X, so a stick pushed straight up does not actuate it.
	THEN(FInputTestHelper::TestNoTrigger(Data, TestAction));
	TestEqual(TEXT("A 1D key fills X of an Axis2D action"), FInputTestHelper::GetActionData(Data, TestAction2).GetValue().Get<FVector>(), FVector(0.5, 0.0, 0.0));
	TestEqual(TEXT("An Axis1D action drops Y of a 2D key"), FInputTestHelper::GetActionData(Data, TestAction3).GetValue().Get<FVector>(), FVector(0.25, 0.0, 0.0));

	return true;
}
