// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Framework/Application/IMenu.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/ScopeExit.h"

#include "AIAssistantSlateQuerierTestHarness.h"
#include "AIAssistantSlateQuerierUtilsTypeSearch.h"

#if WITH_DEV_AUTOMATION_TESTS

// NOTE: Currently does not fully cover all the SlateQuerier functionality, as that will be refactored heavily
// in the near future to be more granular.

using namespace UE::AIAssistant::SlateQuerier;

class SlateQuerierTestWidget : public STestWidget
{
  public:
	void Construct(const FArguments& InArgs)
	{
		// TODO: add more complex constructions for more complex testing.
		ChildSlot
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SAssignNew(OuterHBox, SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SAssignNew(InnerHBox, SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
							.AutoWidth()
							[
								SAssignNew(TextBlock, STextBlock)
								.Text(FText::FromString(TEXT("Hello, Slate!")))
							 ]
						 ]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SAssignNew(CheckBoxButton, SCheckBox)
							.Type(ESlateCheckBoxType::ToggleButton)
							[
								SNew(STextBlock)
								.Text(FText::FromString(TEXT("CheckBox Name")))
							 ]
						 ]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SAssignNew(SimpleButton, SButton)
							.Text(FText::FromString(TEXT("Button Name")))
						 ]
					 ]
				 ]
			 ];
	}
};


BEGIN_DEFINE_SPEC(
	FAIAssistantSlateQuerierSpec,
	"AIAssistant.Assistant.SlateQuerier",
	SlateQuerierTestFlags)
END_DEFINE_SPEC(FAIAssistantSlateQuerierSpec)

void FAIAssistantSlateQuerierSpec::Define()
{
	It(TEXT("generates a valid widget path to the test widget"), [this]
	{
		FSlateTestHarness TestHarness(SNew(SlateQuerierTestWidget));

		TestHarness.GenerateWidgetPathTo(TestHarness.TestWidget);
		TestTrue(TEXT("WidgetPath is valid"), TestHarness.WidgetPath.IsValid());
	});

	It(TEXT("identifies buttons and check boxes as buttons but not text blocks"), [this]
	{
		FSlateTestHarness TestHarness(SNew(SlateQuerierTestWidget));

		TestHarness.GenerateWidgetPathTo(TestHarness.TestWidget->SimpleButton);
		TestTrue(TEXT("Identify SimpleButton"), TestHarness.SlateQuerier->TestItemIsButton());
		TestHarness.GenerateWidgetPathTo(TestHarness.TestWidget->CheckBoxButton);
		TestTrue(TEXT("Identify CheckBox"), TestHarness.SlateQuerier->TestItemIsButton());
		TestHarness.GenerateWidgetPathTo(TestHarness.TestWidget->TextBlock);
		TestFalse(TEXT("Text is not Button"), TestHarness.SlateQuerier->TestItemIsButton());
	});

	It(TEXT("asks about the hovered menu entry rather than the widget that opened the menu"), [this]
	{
		FSlateTestHarness TestHarness(SNew(SlateQuerierTestWidget));

		FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection*/ true, nullptr);
		MenuBuilder.AddMenuEntry(
			FText::FromString(TEXT("Menu Entry Name")), FText(), FSlateIcon(), FUIAction());
		const TSharedRef<SWidget> MenuContent = MenuBuilder.MakeWidget();

		const TSharedRef<SWidget> MenuHost = TestHarness.TestWidget->SimpleButton.ToSharedRef();
		FWidgetPath MenuHostPath;
		FSlateApplication::Get().GeneratePathToWidgetChecked(MenuHost, MenuHostPath);
		const TSharedPtr<IMenu> Menu = FSlateApplication::Get().PushMenu(
			MenuHost, MenuHostPath, MenuContent, FVector2f::ZeroVector,
			FPopupTransitionEffect(FPopupTransitionEffect::None));
		ON_SCOPE_EXIT
		{
			FSlateApplication::Get().DismissAllMenus();
		};
		if (!TestTrue(TEXT("Menu was pushed"), Menu.IsValid()))
		{
			return;
		}
		TestTrue(TEXT("Menu host is the button"),
			FSlateApplication::Get().GetMenuHostWidget() == MenuHost.ToSharedPtr());

		const TSharedPtr<SWidget> MenuEntry =
			Utility::FindChildWidgetOfType(MenuContent, "SMenuEntryBlock");
		if (!TestTrue(TEXT("Menu entry block exists"), MenuEntry.IsValid()))
		{
			return;
		}
		TestHarness.GenerateWidgetPathTo(MenuEntry);
		if (!TestTrue(TEXT("Path to menu entry is valid"), TestHarness.WidgetPath.IsValid()))
		{
			return;
		}

		const FString Query = TestHarness.SlateQuerier->TestGenerateQuery().ToString();
		TestTrue(TEXT("Query names the menu entry"), Query.Contains(TEXT("Menu Entry Name")));
		TestFalse(TEXT("Query names the menu host"), Query.Contains(TEXT("Button Name")));
		TestEqual(TEXT("Window context comes from the menu host's window"),
			TestHarness.SlateQuerier->GetStructuredContext().WindowName.Get(FString()),
			FString(TEXT("Test Slate Window")));
	});

	It(TEXT("asks about a hovered button that is outside any menu"), [this]
	{
		FSlateTestHarness TestHarness(SNew(SlateQuerierTestWidget));

		TestHarness.GenerateWidgetPathTo(TestHarness.TestWidget->SimpleButton);
		if (!TestTrue(TEXT("Path to button is valid"), TestHarness.WidgetPath.IsValid()))
		{
			return;
		}

		const FString Query = TestHarness.SlateQuerier->TestGenerateQuery().ToString();
		TestTrue(TEXT("Query names the button"), Query.Contains(TEXT("Button Name")));
		TestEqual(TEXT("Window context comes from the button's window"),
			TestHarness.SlateQuerier->GetStructuredContext().WindowName.Get(FString()),
			FString(TEXT("Test Slate Window")));
	});
}

#endif	// WITH_DEV_AUTOMATION_TESTS
