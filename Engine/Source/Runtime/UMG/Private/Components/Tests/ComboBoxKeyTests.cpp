// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/ComboBoxKey.h"
#include "Misc/AutomationTest.h"
#include "UObject/NameTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "UMGComponentTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::UMG::Private::ComboBoxKeyTests
{
	/** Counts the SelectedOption field notifications of ComboBox and records the option read by the listener. */
	struct FSelectedOptionListener
	{
		int32 NumNotifications = 0;
		FName OptionSeenByListener;

		void Listen(UComboBoxKey& ComboBox)
		{
			ComboBox.AddFieldValueChangedDelegate(UComboBoxKey::FFieldNotificationClassDescriptor::SelectedOption,
				INotifyFieldValueChanged::FFieldValueChangedDelegate::CreateLambda([this](UObject* Object, UE::FieldNotification::FFieldId)
				{
					++NumNotifications;
					OptionSeenByListener = CastChecked<UComboBoxKey>(Object)->GetSelectedOption();
				}));
		}
	};
}

// Without a Slate widget, SetSelectedOption notifies SelectedOption once, after the new option is assigned.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FComboBoxKeySelectedOptionNotifiesOnceTest,
		"System.Engine.UMG.Components.ComboBoxKey.SelectedOptionNotifiesOnceWithoutSlateWidget",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FComboBoxKeySelectedOptionNotifiesOnceTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UWidgetAnimationTeardownTestWidget> UserWidget;
	UComboBoxKey* ComboBox = UE::UMG::Private::ComponentTestHelpers::ConstructInUserWidget<UComboBoxKey>(UserWidget);

	UE::UMG::Private::ComboBoxKeyTests::FSelectedOptionListener Listener;
	Listener.Listen(*ComboBox);

	ComboBox->SetSelectedOption(TEXT("OptionB"));

	TestEqual(TEXT("The field notification is broadcast once"), Listener.NumNotifications, 1);
	TestEqual(TEXT("The listener sees the new option"), Listener.OptionSeenByListener, FName(TEXT("OptionB")));
	return true;
}

// With a Slate widget, SetSelectedOption notifies SelectedOption once (from HandleSelectionChanged), after the new option is assigned.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FComboBoxKeySelectedOptionNotifiesOnceWithSlateTest,
		"System.Engine.UMG.Components.ComboBoxKey.SelectedOptionNotifiesOnceWithSlateWidget",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FComboBoxKeySelectedOptionNotifiesOnceWithSlateTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UWidgetAnimationTeardownTestWidget> UserWidget;
	UComboBoxKey* ComboBox = UE::UMG::Private::ComponentTestHelpers::ConstructInUserWidget<UComboBoxKey>(UserWidget);
	ComboBox->AddOption(TEXT("OptionA"));
	ComboBox->AddOption(TEXT("OptionB"));
	const TSharedRef<SWidget> SlateWidget = ComboBox->TakeWidget();

	UE::UMG::Private::ComboBoxKeyTests::FSelectedOptionListener Listener;
	Listener.Listen(*ComboBox);

	ComboBox->SetSelectedOption(TEXT("OptionB"));

	TestEqual(TEXT("The field notification is broadcast once"), Listener.NumNotifications, 1);
	TestEqual(TEXT("The listener sees the new option"), Listener.OptionSeenByListener, FName(TEXT("OptionB")));

	ComboBox->ReleaseSlateResources(true);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
