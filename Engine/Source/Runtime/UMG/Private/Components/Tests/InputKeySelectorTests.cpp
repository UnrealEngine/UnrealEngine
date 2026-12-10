// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/InputKeySelector.h"
#include "Framework/Commands/InputChord.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Styling/SlateTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UMGComponentTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::UMG::Private::InputKeySelectorTests
{
	/** Counts the SelectedKey field notifications of KeySelector and records the key read by the listener. */
	struct FSelectedKeyListener
	{
		int32 NumNotifications = 0;
		FInputChord KeySeenByListener;

		void Listen(UInputKeySelector& KeySelector)
		{
			KeySelector.AddFieldValueChangedDelegate(UInputKeySelector::FFieldNotificationClassDescriptor::SelectedKey,
				INotifyFieldValueChanged::FFieldValueChangedDelegate::CreateLambda([this](UObject* Object, UE::FieldNotification::FFieldId)
				{
					++NumNotifications;
					KeySeenByListener = CastChecked<UInputKeySelector>(Object)->GetSelectedKey();
				}));
		}
	};
}

// SetButtonStyle gives Slate a pointer to the widget's own style, not to the caller's argument.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputKeySelectorSetButtonStyleKeepsOwnCopyTest,
		"System.Engine.UMG.Components.InputKeySelector.SetButtonStyleKeepsOwnCopy",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FInputKeySelectorSetButtonStyleKeepsOwnCopyTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UInputKeySelector> KeySelector(NewObject<UInputKeySelector>(GetTransientPackage()));
	const TSharedRef<SWidget> SlateWidget = KeySelector->TakeWidget();

	FButtonStyle CallerStyle = KeySelector->GetButtonStyle();
	CallerStyle.Normal.TintColor = FSlateColor(FLinearColor(0.1f, 0.2f, 0.3f, 1.0f));
	KeySelector->SetButtonStyle(CallerStyle);

	const TArray<const FSlateBrush*> BorderImages = UE::UMG::Private::ComponentTestHelpers::CollectBorderImages(SlateWidget);
	TestFalse(TEXT("The Slate button does not point at the caller's (possibly temporary) style"), BorderImages.Contains(&CallerStyle.Normal));
	TestTrue(TEXT("The Slate button points at the widget's own style"), BorderImages.Contains(&KeySelector->GetButtonStyle().Normal));

	UWidget& Widget = *KeySelector.Get();
	Widget.ReleaseSlateResources(true);
	return true;
}

// Without a Slate widget, SetSelectedKey notifies SelectedKey once, after the new key is assigned.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputKeySelectorSelectedKeyNotifiesOnceTest,
		"System.Engine.UMG.Components.InputKeySelector.SelectedKeyNotifiesOnceWithoutSlateWidget",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FInputKeySelectorSelectedKeyNotifiesOnceTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UWidgetAnimationTeardownTestWidget> UserWidget;
	UInputKeySelector* KeySelector = UE::UMG::Private::ComponentTestHelpers::ConstructInUserWidget<UInputKeySelector>(UserWidget);

	UE::UMG::Private::InputKeySelectorTests::FSelectedKeyListener Listener;
	Listener.Listen(*KeySelector);

	const FInputChord NewKey(EKeys::K);
	KeySelector->SetSelectedKey(NewKey);

	TestEqual(TEXT("The field notification is broadcast once"), Listener.NumNotifications, 1);
	TestTrue(TEXT("The listener sees the new key"), Listener.KeySeenByListener == NewKey);
	return true;
}

// With a Slate widget, SetSelectedKey notifies SelectedKey once (from the Slate selection callback), after the new key is assigned.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputKeySelectorSelectedKeyNotifiesOnceWithSlateTest,
		"System.Engine.UMG.Components.InputKeySelector.SelectedKeyNotifiesOnceWithSlateWidget",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FInputKeySelectorSelectedKeyNotifiesOnceWithSlateTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UWidgetAnimationTeardownTestWidget> UserWidget;
	UInputKeySelector* KeySelector = UE::UMG::Private::ComponentTestHelpers::ConstructInUserWidget<UInputKeySelector>(UserWidget);
	const TSharedRef<SWidget> SlateWidget = KeySelector->TakeWidget();

	UE::UMG::Private::InputKeySelectorTests::FSelectedKeyListener Listener;
	Listener.Listen(*KeySelector);

	const FInputChord NewKey(EKeys::K);
	KeySelector->SetSelectedKey(NewKey);

	TestEqual(TEXT("The field notification is broadcast once"), Listener.NumNotifications, 1);
	TestTrue(TEXT("The listener sees the new key"), Listener.KeySeenByListener == NewKey);
	TestTrue(TEXT("The selected key is stored"), KeySelector->GetSelectedKey() == NewKey);

	UWidget& Widget = *KeySelector;
	Widget.ReleaseSlateResources(true);
	return true;
}

// SetSelectedKey updates the UMG key even when the Slate selector already has it (Slate then does not call back).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputKeySelectorSelectedKeyMatchesSlateKeyTest,
		"System.Engine.UMG.Components.InputKeySelector.SelectedKeyUpdatedWhenSlateAlreadyHasIt",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FInputKeySelectorSelectedKeyMatchesSlateKeyTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UWidgetAnimationTeardownTestWidget> UserWidget;
	UInputKeySelector* KeySelector = UE::UMG::Private::ComponentTestHelpers::ConstructInUserWidget<UInputKeySelector>(UserWidget);
	const TSharedRef<SWidget> SlateWidget = KeySelector->TakeWidget();

	const FInputChord SlateKey(EKeys::K);
	KeySelector->SetSelectedKey(SlateKey);

	// The deprecated property is still public, so code can make it differ from the Slate selector's key.
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	KeySelector->SelectedKey = FInputChord(EKeys::J);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	UE::UMG::Private::InputKeySelectorTests::FSelectedKeyListener Listener;
	Listener.Listen(*KeySelector);

	KeySelector->SetSelectedKey(SlateKey);

	TestTrue(TEXT("The selected key is the requested one"), KeySelector->GetSelectedKey() == SlateKey);
	TestEqual(TEXT("The field notification is broadcast once"), Listener.NumNotifications, 1);

	UWidget& Widget = *KeySelector;
	Widget.ReleaseSlateResources(true);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
