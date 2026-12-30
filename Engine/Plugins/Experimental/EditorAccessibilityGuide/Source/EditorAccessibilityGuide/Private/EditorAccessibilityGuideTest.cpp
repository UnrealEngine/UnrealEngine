// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorAccessibilityGuideSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "AsyncFunctionResult/AsyncFunctionResultString.h"
#include "UObject/StrongObjectPtr.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "SlateInspectorToolset.h"
#include "Styling/AppStyle.h"
#include "WHRefCache.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

namespace
{
	// A name ending in TreeView is deliberately misleading, like SKismetDebugTreeView.
	class SGuideWrapperTreeView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SGuideWrapperTreeView) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&) { ChildSlot[SNew(STextBlock).Text(FText::FromString(TEXT("Wrapper")))]; }
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGuideSearchTest,
	"Editor.AccessibilityGuide.Search", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGuideSearchTest::RunTest(const FString& Parameters)
{
	UEditorAccessibilityGuideSubsystem* Guide = GEditor->GetEditorSubsystem<UEditorAccessibilityGuideSubsystem>();
	if (!TestNotNull(TEXT("Accessibility subsystem"), Guide) || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	TestFalse(TEXT("Reject unknown viewer"), Guide->OpenSettingsSection(TEXT("Missing"), TEXT("General"), TEXT("Performance")).bSuccess);
	TestFalse(TEXT("Reject unknown category"), Guide->OpenSettingsSection(TEXT("Editor"), TEXT("Missing"), TEXT("Performance")).bSuccess);
	TestFalse(TEXT("Reject unknown section"), Guide->OpenSettingsSection(TEXT("Editor"), TEXT("General"), TEXT("Missing")).bSuccess);

	using FItem = TSharedPtr<FString>;
	const TSharedRef<TArray<FItem>> Items = MakeShared<TArray<FItem>>();
	for (int32 Index = 0; Index < 30; ++Index)
	{
		Items->Add(MakeShared<FString>(FString::Printf(TEXT("Fixture %02d"), Index)));
	}
	const TSharedRef<SGuideWrapperTreeView> Wrapper = SNew(SGuideWrapperTreeView);
	const TSharedRef<SListView<FItem>> List = SNew(SListView<FItem>)
		.ListItemsSource(&Items.Get())
		.OnGenerateRow_Lambda([](FItem Item, const TSharedRef<STableViewBase>& Owner)
		{
			return SNew(STableRow<FItem>, Owner)
				[SNew(SBox).HeightOverride(160.0f)[SNew(STextBlock).Text(FText::FromString(*Item))]];
		});
	const TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2D(360, 140))
		[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Wrapper]
			+ SVerticalBox::Slot().FillHeight(1.0f)[List]];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Guide, Window, Items, Wrapper, List, ReadyAt = FPlatformTime::Seconds() + 0.25]()
	{
		if (FPlatformTime::Seconds() < ReadyAt)
		{
			return false;
		}
		auto& Cache = UE::WidgetHelper::FWidgetRefCache::Get();
		const FString WrapperRef = Cache.GetOrAssignRef(Wrapper, TEXT("guide_test")).ToString();
		const FString ListRef = Cache.GetOrAssignRef(List, TEXT("guide_test")).ToString();
		TestFalse(TEXT("A wrapper is not a table"), Guide->ScrollPaneToItem(WrapperRef, TEXT("Wrapper")).bSuccess);
		const FEditorScrollToItemResult Hit = Guide->ScrollPaneToItem(ListRef, TEXT("Fixture 07"));
		TestTrue(TEXT("Find an odd row taller than the viewport"), Hit.bSuccess);
		TestEqual(TEXT("Correct row"), Hit.MatchedText, FString(TEXT("Fixture 07")));
		const float BeforeMiss = List->GetScrollOffset();
		const FEditorScrollToItemResult Miss = Guide->ScrollPaneToItem(ListRef, TEXT("no such row"));
		TestFalse(TEXT("Reject missing row"), Miss.bSuccess);
		TestEqual(TEXT("Restore scroll after miss"), List->GetScrollOffset(), BeforeMiss);
		List->ClearItemsSource();
		Window->RequestDestroyWindow();
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEditorAccessibilityGuideTest,
	"Editor.AccessibilityGuide.LiveSlate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FEditorAccessibilityGuideTest::RunTest(const FString& Parameters)
{
	UEditorAccessibilityGuideSubsystem* Guide = GEditor->GetEditorSubsystem<UEditorAccessibilityGuideSubsystem>();
	if (!TestNotNull(TEXT("Accessibility subsystem"), Guide) || !FSlateApplication::IsInitialized())
	{
		return false;
	}

	const TSharedRef<int32> Activations = MakeShared<int32>(0);
	const TSharedRef<SButton> Icon = SNew(SButton)
		.ToolTipText(FText::FromString(TEXT("Accessibility fixture (*)")))
		[SNew(SImage).Image(FAppStyle::GetBrush("Icons.Settings"))];
	const TSharedRef<SButton> Hidden = SNew(SButton).Visibility(EVisibility::Collapsed);
	const TSharedRef<SButton> Leaf = SNew(SButton)
		.Text(FText::FromString(TEXT("Duplicate entry")))
		.OnClicked_Lambda([Activations]() { ++*Activations; return FReply::Handled(); });
	const TSharedRef<SMenuAnchor> Submenu = SNew(SMenuAnchor)
		.Placement(MenuPlacement_MenuRight)
		.MenuContent(Leaf)
		[SNew(SButton).Text(FText::FromString(TEXT("Submenu")))];
	const TSharedRef<SMenuAnchor> Menu = SNew(SMenuAnchor)
		.MenuContent(Submenu)
		[SNew(SButton).Text(FText::FromString(TEXT("Open test menu")))];
	const TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(FText::FromString(TEXT("Accessibility Guide Test")))
		.ClientSize(FVector2D(420, 180))
		[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Icon]
			+ SVerticalBox::Slot().AutoHeight()[Hidden]
			+ SVerticalBox::Slot().AutoHeight()[SNew(SButton).Text(FText::FromString(TEXT("Duplicate entry")))]
			+ SVerticalBox::Slot().AutoHeight()[Menu]];
	FSlateApplication::Get().AddWindow(Window);

	UE::WidgetHelper::FWidgetRefCache& Cache = UE::WidgetHelper::FWidgetRefCache::Get();
	auto RefFor = [&Cache](const TSharedRef<SWidget>& Widget)
	{
		return Cache.GetOrAssignRef(Widget, TEXT("guide_test")).ToString();
	};
	const FString IconRef = RefFor(Icon);
	const FString HiddenRef = RefFor(Hidden);
	const FString LeafRef = RefFor(Leaf);
	const FString StaleRef = RefFor(SNew(SButton));
	const float InitialScale = FSlateApplication::Get().GetApplicationScale();

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(
		[this, Guide, Window, Icon, Menu, Submenu, Leaf, Activations, IconRef, HiddenRef, LeafRef, StaleRef,
		 Pending = TStrongObjectPtr<UAsyncFunctionResultString>(), InitialScale, InitialPaintScale = 0.0f, MovedTo = FVector2D::ZeroVector,
		 ReadyAt = FPlatformTime::Seconds() + 0.25, Step = 0]() mutable
		{
			const double Now = FPlatformTime::Seconds();
			if (Now < ReadyAt)
			{
				return false;
			}
			ReadyAt = Now + 0.25;
			switch (Step++)
			{
			case 0:
			{
				if (!Pending.IsValid())
				{
					Pending.Reset(Guide->FindAndHighlight(TEXT("Accessibility fixture (*)")));
				}
				if (!Pending->bIsComplete)
				{
					--Step;
					return false;
				}
				TestEqual(TEXT("Literal tooltip query"), Pending->Error, FString());
				TestTrue(TEXT("One call finds the literal tooltip"), Guide->Target.Pin() == Icon);
				TestFalse(TEXT("An empty search is rejected"), Guide->FindAndHighlight(TEXT(" "))->Error.IsEmpty());
				FSlateApplication::Get().SetKeyboardFocus(Icon);
				const TSharedPtr<SWidget> Focus = FSlateApplication::Get().GetKeyboardFocusedWidget();
				TestTrue(TEXT("Highlight icon by ref"), Guide->HighlightEditorWidget(IconRef).bSuccess);
				TestTrue(TEXT("Keyboard focus is preserved"), FSlateApplication::Get().GetKeyboardFocusedWidget() == Focus);
				TestFalse(TEXT("Reject stale ref"), Guide->HighlightEditorWidget(StaleRef).bSuccess);
				TestFalse(TEXT("Reject hidden widget"), Guide->HighlightEditorWidget(HiddenRef).bSuccess);
				TestTrue(TEXT("Failed replacement preserves highlight"), Guide->Target.Pin() == Icon);
				Menu->SetIsOpen(true, false);
				break;
			}
			case 1:
				Submenu->SetIsOpen(true, false);
				break;
			case 2:
				TestTrue(TEXT("Replace highlight with nested menu row"), Guide->HighlightEditorWidget(LeafRef).bSuccess);
				TestTrue(TEXT("Nested menu row is the target"), Guide->Target.Pin() == Leaf);
				TestEqual(TEXT("Highlighting did not activate commands"), *Activations, 0);
				TestTrue(TEXT("Highlighted row still accepts a click"), USlateInspectorToolset::Click(LeafRef));
				TestEqual(TEXT("Click activates exactly once"), *Activations, 1);
				Submenu->SetIsOpen(false);
				Menu->SetIsOpen(false);
				break;
			case 3:
				TestFalse(TEXT("Closing popup cleared outline"), Guide->TickHandle.IsValid());
				InitialPaintScale = Icon->GetPaintSpaceGeometry().GetAccumulatedLayoutTransform().GetScale();
				TestTrue(TEXT("Start outline before scale and window changes"), Guide->HighlightEditorWidget(IconRef).bSuccess);
				FSlateApplication::Get().SetApplicationScale(InitialScale * 1.25f);
				MovedTo = FVector2D(Window->GetPositionInScreen()) + FVector2D(36, 24);
				Window->MoveWindowTo(MovedTo);
				break;
			case 4:
				TestTrue(TEXT("Window moved while highlight was active"), FVector2D(Window->GetPositionInScreen()).Equals(MovedTo, 2));
				TestTrue(TEXT("Target remains active after moving and rescaling"), Guide->Target.Pin() == Icon);
				TestTrue(TEXT("Repaint picked up the larger scale"),
					Icon->GetPaintSpaceGeometry().GetAccumulatedLayoutTransform().GetScale() > InitialPaintScale);
				FSlateApplication::Get().SetApplicationScale(InitialScale);
				TestTrue(TEXT("Show timed outline"), Guide->HighlightEditorWidget(IconRef, 0.05f).bSuccess);
				break;
			case 5:
				TestFalse(TEXT("Outline expires"), Guide->TickHandle.IsValid());
				TestTrue(TEXT("Show outline before explicit clear"), Guide->HighlightEditorWidget(IconRef).bSuccess);
				Guide->ClearEditorWidgetHighlight();
				Guide->ClearEditorWidgetHighlight();
				TestFalse(TEXT("Explicit clear removes paint hook"), Guide->PaintHandle.IsValid());
				Pending.Reset(Guide->FindAndHighlight(TEXT("Open test menu > Submenu > Duplicate entry")));
				break;
			default:
				if (!Pending->bIsComplete)
				{
					return false;
				}
				TestEqual(TEXT("Menu navigation succeeded"), Pending->Error, FString());
				TestTrue(TEXT("One call targets only the popup's duplicate"), Guide->Target.Pin() == Leaf);
				TestEqual(TEXT("One call leaves activation to the user"), *Activations, 1);
				TestFalse(TEXT("An unscoped duplicate is ambiguous"), Guide->FindAndHighlight(TEXT("Duplicate entry"))->Error.IsEmpty());
				Pending.Reset(Guide->FindAndHighlight(TEXT("Open test menu > Missing entry")));
				Guide->ClearEditorWidgetHighlight();
				TestTrue(TEXT("Clear cancels pending navigation"), Pending->bIsComplete && !Pending->Error.IsEmpty());
				Submenu->SetIsOpen(false, false);
				Menu->SetIsOpen(false, false);
				Window->RequestDestroyWindow();
				return true;
			}
			return false;
		}));
	return true;
}

#endif
