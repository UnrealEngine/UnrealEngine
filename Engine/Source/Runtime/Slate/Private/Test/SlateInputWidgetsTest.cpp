// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER

#include "Math/UnitConversion.h"
#include "SlateWidgetTestHelpers.h"
#include "Widgets/Input/NumericTypeInterface.h"
#include "Widgets/Input/NumericUnitTypeInterface.inl"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchableComboBox.h"
#include "Widgets/Input/STextComboPopup.h"
#include "Widgets/Input/SVolumeControl.h"
#include "Widgets/Text/STextBlock.h"

// Tests for the widgets and helpers of Widgets/Input: each one drives a widget into an edge case (out of range value, null style or source, ...)
// that used to crash or misbehave, and checks that it now behaves sensibly.

/**
 * TDefaultNumericTypeInterface::FromString used to cast the parsed double to the integral type before clamping,
 * which is undefined behaviour for out-of-range values (3e9 into int32 gave INT_MIN on x64).
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateInputNumericTypeInterfaceOutOfRangeTest, "Slate.Input.NumericTypeInterface.OutOfRangeIntegralValuesClamp", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateInputNumericTypeInterfaceOutOfRangeTest::RunTest(const FString& Parameters)
{
	TDefaultNumericTypeInterface<int32> Int32Interface;
	TestEqual(TEXT("int32: in-range value is parsed"), Int32Interface.FromString(TEXT("42"), 0).Get(0), 42);
	TestEqual(TEXT("int32: fractional value is truncated"), Int32Interface.FromString(TEXT("-7.9"), 0).Get(0), -7);
	// Plain numbers are parsed by FastDecimalFormat (which clamps); expressions go through the expression evaluator and the double -> integral cast.
	TestEqual(TEXT("int32: in-range expression is evaluated"), Int32Interface.FromString(TEXT("40+2"), 0).Get(0), 42);
	TestEqual(TEXT("int32: expression above the range clamps to max"), Int32Interface.FromString(TEXT("1500000000*2"), 0).Get(0), TNumericLimits<int32>::Max());
	TestEqual(TEXT("int32: expression below the range clamps to lowest"), Int32Interface.FromString(TEXT("-1500000000*2"), 0).Get(0), TNumericLimits<int32>::Lowest());

	TDefaultNumericTypeInterface<uint8> UInt8Interface;
	TestEqual(TEXT("uint8: negative expression clamps to 0"), (int32)UInt8Interface.FromString(TEXT("0-5"), 0).Get(1), 0);
	TestEqual(TEXT("uint8: expression above the range clamps to 255"), (int32)UInt8Interface.FromString(TEXT("150*2"), 0).Get(0), 255);

	TDefaultNumericTypeInterface<float> FloatInterface;
	TestEqual(TEXT("float: value is parsed"), FloatInterface.FromString(TEXT("1.5"), 0.0f).Get(0.0f), 1.5f);
	return true;
}

/** Same as above for TNumericUnitTypeInterface, which converts units in double space before the cast. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateInputNumericUnitTypeInterfaceOutOfRangeTest, "Slate.Input.NumericUnitTypeInterface.OutOfRangeIntegralValuesClamp", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateInputNumericUnitTypeInterfaceOutOfRangeTest::RunTest(const FString& Parameters)
{
	TNumericUnitTypeInterface<int32> MetersInterface(EUnit::Meters);
	TestEqual(TEXT("5 km is 5000 m"), MetersInterface.FromString(TEXT("5 km"), 0).Get(0), 5000);
	TestEqual(TEXT("3000000 km does not fit in int32 meters and clamps to max"), MetersInterface.FromString(TEXT("3000000 km"), 0).Get(0), TNumericLimits<int32>::Max());
	TestEqual(TEXT("-3000000 km clamps to lowest"), MetersInterface.FromString(TEXT("-3000000 km"), 0).Get(0), TNumericLimits<int32>::Lowest());
	return true;
}

/** SButton::Construct dereferenced a null ButtonStyle to read its sounds. It now reports the misuse and falls back to the default style. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateInputButtonNullStyleTest, "Slate.Input.Button.NullButtonStyleFallsBackToDefault", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateInputButtonNullStyleTest::RunTest(const FString& Parameters)
{
	// The fallback reports the misuse with an ensure, which logs several error lines (none when ensures are compiled out, e.g. Test builds).
	AddExpectedError(TEXT("null ButtonStyle"), EAutomationExpectedErrorFlags::Contains, DO_ENSURE ? 0 : -1);
	AddExpectedError(TEXT("Ensure condition failed"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Handled ensure"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Stack:"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("\\[Callstack\\]"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("^$"), EAutomationExpectedErrorFlags::Contains, -1);
	ResetEnsureState();

	TSharedRef<SButton> Button = SNew(SButton).ButtonStyle(static_cast<const FButtonStyle*>(nullptr)).Text(FText::FromString(TEXT("Button")));
	UE::Slate::Test::WidgetHelpers::PrepassAndPaint(Button);
	TestTrue(TEXT("Button with a null style has a valid desired size"), UE::Slate::Test::WidgetHelpers::IsFiniteVector(Button->GetDesiredSize()));
	return true;
}

/** SSearchableComboBox dereferenced its optional OptionsSource (default nullptr). */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateInputSearchableComboBoxNullSourceTest, "Slate.Input.SearchableComboBox.NullOptionsSource", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateInputSearchableComboBoxNullSourceTest::RunTest(const FString& Parameters)
{
	TSharedRef<SSearchableComboBox> ComboBox = SNew(SSearchableComboBox)
		.OnGenerateWidget_Lambda([](TSharedPtr<FString> InItem) { return SNew(STextBlock).Text(FText::FromString(InItem.IsValid() ? *InItem : FString())); })
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("Combo")))
		];
	// Construct and RefreshOptions both read OptionsSource (SetOptionsSource is protected and has the same guard).
	ComboBox->RefreshOptions();
	UE::Slate::Test::WidgetHelpers::PrepassAndPaint(ComboBox);
	TestTrue(TEXT("Combo box survived a null options source"), true);
	return true;
}

/**
 * STextComboPopup's text binding read SelectedItem before Construct assigned it.
 * That only happens when bindings are evaluated on bind (UE_SLATE_WITH_ATTRIBUTE_INITIALIZATION_ON_BIND); otherwise this is a smoke test.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateInputTextComboPopupConstructTest, "Slate.Input.TextComboPopup.ConstructAndPaint", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateInputTextComboPopupConstructTest::RunTest(const FString& Parameters)
{
	TArray<FString> Options;
	Options.Add(TEXT("First"));
	Options.Add(TEXT("Second"));
	TSharedRef<STextComboPopup> Popup = SNew(STextComboPopup)
		.Label(FText::FromString(TEXT("Pick")))
		.TextOptions(Options)
		.AutoFocus(false);
	UE::Slate::Test::WidgetHelpers::PrepassAndPaint(Popup);

	TSharedRef<STextComboPopup> EmptyPopup = SNew(STextComboPopup)
		.Label(FText::FromString(TEXT("Pick")))
		.TextOptions(TArray<FString>())
		.AutoFocus(false);
	UE::Slate::Test::WidgetHelpers::PrepassAndPaint(EmptyPopup);
	TestTrue(TEXT("Popups constructed and painted"), true);
	return true;
}

/**
 * SVolumeControl's speaker image binding read Slider before Construct assigned it.
 * That only happens when bindings are evaluated on bind (UE_SLATE_WITH_ATTRIBUTE_INITIALIZATION_ON_BIND); otherwise this is a smoke test.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateInputVolumeControlConstructTest, "Slate.Input.VolumeControl.ConstructAndPaint", UE::Slate::Test::WidgetHelpers::WidgetTestFlags)
bool FSlateInputVolumeControlConstructTest::RunTest(const FString& Parameters)
{
	TSharedRef<SVolumeControl> VolumeControl = SNew(SVolumeControl).Volume(0.5f);
	UE::Slate::Test::WidgetHelpers::PrepassAndPaint(VolumeControl);
	TestTrue(TEXT("Volume control painted"), true);
	return true;
}

#endif // WITH_AUTOMATION_WORKER
