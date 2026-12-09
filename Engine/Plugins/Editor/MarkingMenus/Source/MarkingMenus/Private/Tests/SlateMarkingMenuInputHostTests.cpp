// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/IConsoleManager.h"
#include "Input/MarkingMenuInputHost.h"
#include "Input/SlateMarkingMenuInputHost.h"
#include "MarkingMenuSettings.h"
#include "Templates/SharedPointer.h"
#include "Tests/MarkingMenuTestUtils.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMarkingMenuHostEditableTextDetectionTest, "Editor.MarkingMenus.Host.EditableTextDetection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMarkingMenuHostEditableTextDetectionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MarkingMenus;

	// Named locals rather than *SNew(...): SNew ends in operator<<=, which binds looser than unary *.
	const TSharedRef<SEditableText> EditableText = SNew(SEditableText);
	const TSharedRef<SMultiLineEditableText> MultiLineEditableText = SNew(SMultiLineEditableText);
	const TSharedRef<STextBlock> TextBlock = SNew(STextBlock);
	const TSharedRef<SButton> Button = SNew(SButton);

	TestTrue(TEXT("SEditableText is editable text"), IsEditableTextWidget(*EditableText));
	TestTrue(TEXT("SMultiLineEditableText is editable text"), IsEditableTextWidget(*MultiLineEditableText));
	TestFalse(TEXT("STextBlock is not editable text"), IsEditableTextWidget(*TextBlock));
	TestFalse(TEXT("SButton is not editable text"), IsEditableTextWidget(*Button));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMarkingMenuHostDeadZoneClampedToSelectionRadiusTest, "Editor.MarkingMenus.Host.DeadZoneClampedToSelectionRadius", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMarkingMenuHostDeadZoneClampedToSelectionRadiusTest::RunTest(const FString& Parameters)
{
	using namespace UE::MarkingMenus::Tests;

	FScopedMarkingMenuSettingsSandbox Sandbox;
	if (!Sandbox.IsValid())
	{
		AddWarning(TEXT("GEditor is not available; skipping the settings test."));
		return true;
	}

	UMarkingMenuUserSettings* Settings = GetMutableDefault<UMarkingMenuUserSettings>();
	if (Settings == nullptr)
	{
		AddError(TEXT("The settings CDO is not available."));
		return false;
	}
	FSlateMarkingMenuInputHost Host;

	Settings->DeadZone = 30.0f;
	Settings->SelectionRadius = 24.0f;
	const FMarkingMenuInputSettings Clamped = Host.GetInputSettings();
	TestEqual(TEXT("A dead zone wider than the selection radius is clamped to it"), Clamped.DeadZone, 24.0f);
	TestEqual(TEXT("The selection radius is kept"), Clamped.SelectionRadius, 24.0f);

	Settings->DeadZone = UMarkingMenuUserSettings::DefaultDeadZone;
	Settings->SelectionRadius = UMarkingMenuUserSettings::DefaultSelectionRadius;
	const FMarkingMenuInputSettings Defaults = Host.GetInputSettings();
	TestEqual(TEXT("The default dead zone is kept"), Defaults.DeadZone, 8.0f);
	TestEqual(TEXT("The default selection radius is kept"), Defaults.SelectionRadius, 24.0f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMarkingMenuHostUserSettingTurnsMenusOffTest, "Editor.MarkingMenus.Host.UserSettingTurnsMenusOff", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMarkingMenuHostUserSettingTurnsMenusOffTest::RunTest(const FString& Parameters)
{
	using namespace UE::MarkingMenus::Tests;

	FScopedMarkingMenuSettingsSandbox Sandbox;
	if (!Sandbox.IsValid())
	{
		AddWarning(TEXT("GEditor is not available; skipping the settings test."));
		return true;
	}

	UMarkingMenuUserSettings* Settings = GetMutableDefault<UMarkingMenuUserSettings>();
	const IConsoleVariable* EnabledVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("MarkingMenus.Enabled"));
	if (Settings == nullptr || EnabledVariable == nullptr)
	{
		AddError(TEXT("The settings CDO and the MarkingMenus.Enabled console variable must exist."));
		return false;
	}
	if (!EnabledVariable->GetBool())
	{
		AddWarning(TEXT("MarkingMenus.Enabled is off in this editor; skipping the user setting test."));
		return true;
	}
	FSlateMarkingMenuInputHost Host;

	Settings->bEnableMarkingMenus = false;
	TestFalse(TEXT("Turning Enable Marking Menus off turns marking menus off"), Host.IsMarkingMenuEnabled());

	Settings->bEnableMarkingMenus = true;
	TestTrue(TEXT("Turning Enable Marking Menus back on turns marking menus on"), Host.IsMarkingMenuEnabled());

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
