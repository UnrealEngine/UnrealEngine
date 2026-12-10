// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/ComboBoxString.h"
#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"
#include "UMGComponentTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::UMG::Private::ComboBoxStringTests
{
	/** Counts the SelectedOption field notifications of ComboBox and records the option read by the listener. */
	struct FSelectedOptionListener
	{
		int32 NumNotifications = 0;
		FString OptionSeenByListener;

		void Listen(UComboBoxString& ComboBox)
		{
			ComboBox.AddFieldValueChangedDelegate(UComboBoxString::FFieldNotificationClassDescriptor::SelectedOption,
				INotifyFieldValueChanged::FFieldValueChangedDelegate::CreateLambda([this](UObject* Object, UE::FieldNotification::FFieldId)
				{
					++NumNotifications;
					OptionSeenByListener = CastChecked<UComboBoxString>(Object)->GetSelectedOption();
				}));
		}
	};
}

// Without a Slate widget, SetSelectedOption notifies SelectedOption once, after the new option is assigned.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FComboBoxStringSelectedOptionNotifiesOnceTest,
		"System.Engine.UMG.Components.ComboBoxString.SelectedOptionNotifiesOnceWithoutSlateWidget",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FComboBoxStringSelectedOptionNotifiesOnceTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UWidgetAnimationTeardownTestWidget> UserWidget;
	UComboBoxString* ComboBox = UE::UMG::Private::ComponentTestHelpers::ConstructInUserWidget<UComboBoxString>(UserWidget);
	ComboBox->AddOption(TEXT("OptionA"));
	ComboBox->AddOption(TEXT("OptionB"));

	UE::UMG::Private::ComboBoxStringTests::FSelectedOptionListener Listener;
	Listener.Listen(*ComboBox);

	ComboBox->SetSelectedOption(TEXT("OptionB"));

	TestEqual(TEXT("The field notification is broadcast once"), Listener.NumNotifications, 1);
	TestEqual(TEXT("The listener sees the new option"), Listener.OptionSeenByListener, FString(TEXT("OptionB")));
	return true;
}

// With a Slate widget, SetSelectedOption notifies SelectedOption once (from HandleSelectionChanged), after the new option is assigned.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FComboBoxStringSelectedOptionNotifiesOnceWithSlateTest,
		"System.Engine.UMG.Components.ComboBoxString.SelectedOptionNotifiesOnceWithSlateWidget",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FComboBoxStringSelectedOptionNotifiesOnceWithSlateTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UWidgetAnimationTeardownTestWidget> UserWidget;
	UComboBoxString* ComboBox = UE::UMG::Private::ComponentTestHelpers::ConstructInUserWidget<UComboBoxString>(UserWidget);
	ComboBox->AddOption(TEXT("OptionA"));
	ComboBox->AddOption(TEXT("OptionB"));
	const TSharedRef<SWidget> SlateWidget = ComboBox->TakeWidget();

	UE::UMG::Private::ComboBoxStringTests::FSelectedOptionListener Listener;
	Listener.Listen(*ComboBox);

	ComboBox->SetSelectedOption(TEXT("OptionB"));

	TestEqual(TEXT("The field notification is broadcast once"), Listener.NumNotifications, 1);
	TestEqual(TEXT("The listener sees the new option"), Listener.OptionSeenByListener, FString(TEXT("OptionB")));

	ComboBox->ReleaseSlateResources(true);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
