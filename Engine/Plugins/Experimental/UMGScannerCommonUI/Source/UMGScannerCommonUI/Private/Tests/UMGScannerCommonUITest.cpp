// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/WidgetTree.h"
#include "CommonButtonBase.h"
#include "CommonUserWidget.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Misc/AutomationTest.h"
#include "UMGScannerCommonUIContributors.h"
#include "UMGScannerCommonUITestWidgets.h"
#include "UMGScannerSubsystem.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "WHRefCache.h"
#include "Widgets/SWidget.h"

BEGIN_DEFINE_SPEC(
	FUMGScannerCommonUITest,
	"Editor.UMG.UMGScanner.CommonUI",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter | EAutomationTestFlags::CriticalPriority)

/** The screen's Slate widget is kept alive here, because a ref resolves only while it exists. */
TStrongObjectPtr<UCommonUserWidget> Screen;
TSharedPtr<SWidget> ScreenSlate;
FString ScreenRef;
UUMGScannerCommonUITestButton* PlayButton = nullptr;
UUMGScannerCommonUITestButton* Listener = nullptr;

END_DEFINE_SPEC(FUMGScannerCommonUITest)

void FUMGScannerCommonUITest::Define()
{
	BeforeEach([this]()
	{
		// A screen with a labelled common button and a second one that listens to it.
		// Input bindings need a local player's action router, so the live check covers them.
		// Named apart from the core spec's screen, which may not be collected yet when that spec runs next.
		Screen.Reset(NewObject<UCommonUserWidget>(GetTransientPackage(), TEXT("CommonUIScreen")));
		UWidgetTree* Tree = NewObject<UWidgetTree>(Screen.Get(), TEXT("WidgetTree"));
		Screen->WidgetTree = Tree;
		UVerticalBox* Box = Tree->ConstructWidget<UVerticalBox>();
		Tree->RootWidget = Box;
		PlayButton = Tree->ConstructWidget<UUMGScannerCommonUITestButton>(UUMGScannerCommonUITestButton::StaticClass(), TEXT("PlayButton"));
		PlayButton->WidgetTree = NewObject<UWidgetTree>(PlayButton, TEXT("WidgetTree"));
		UTextBlock* PlayText = PlayButton->WidgetTree->ConstructWidget<UTextBlock>();
		PlayText->SetText(INVTEXT("Play"));
		PlayButton->WidgetTree->RootWidget = PlayText;
		Box->AddChildToVerticalBox(PlayButton);
		Listener = Tree->ConstructWidget<UUMGScannerCommonUITestButton>(UUMGScannerCommonUITestButton::StaticClass(), TEXT("Listener"));
		Box->AddChildToVerticalBox(Listener);
		PlayButton->AddListener(Listener);

		ScreenSlate = Screen->TakeWidget();
		ScreenRef = UE::WidgetHelper::FWidgetRefCache::Get().GetOrAssignRef(ScreenSlate.ToSharedRef(), "t").ToString();
	});

	AfterEach([this]()
	{
		ScreenSlate.Reset();
		Screen.Reset();
		PlayButton = nullptr;
		Listener = nullptr;
	});

	It("Lists a common button's click once, labelled by its texts, with its click listener and states", [this]()
	{
		const FUMGScannerActionList List = UUMGScannerSubsystem::Get()->GetActions(ScreenRef);

		const FUMGScannerAction* Click = List.Actions.FindByPredicate([&List](const FUMGScannerAction& Action)
		{
			return List.Widgets[Action.OwnerIndex].Name == TOptional<FName>(TEXT("PlayButton"));
		});
		if (!TestNotNull(TEXT("The button's click"), Click))
		{
			return;
		}
		// The button wraps itself in an inner UButton, whose own click the common button's covers.
		TestEqual(TEXT("One action per button"), List.Actions.Num(), 2);
		TestEqual(TEXT("It is OnClicked"), Click->Name.Name, FName(TEXT("OnClicked")));
		const FUMGScannerWidgetInfo& Owner = List.Widgets[Click->OwnerIndex];
		TestEqual(TEXT("Labelled by its text"), Owner.Label.Get(FText::GetEmpty()).ToString(), FString(TEXT("Play")));
		TestTrue(TEXT("Navigation reaches it through its inner button"), Owner.bSupportsKeyboardFocus);
		if (TestTrue(TEXT("The click has a handler"), Click->ExpectedOutcome.Handler.IsSet()))
		{
			TestEqual(TEXT("It is the click listener"), Click->ExpectedOutcome.Handler->FunctionName,
				TOptional<FName>(GET_FUNCTION_NAME_CHECKED(UUMGScannerCommonUITestButton, HandleClicked)));
		}
		TestTrue(TEXT("Available"), Click->Availability.bAvailable);
		TestTrue(TEXT("Interaction enabled is reported"), Click->Availability.States.ContainsByPredicate([](const FUMGScannerWidgetState& State)
		{
			return State.Name == GET_FUNCTION_NAME_CHECKED(UCommonButtonBase, IsInteractionEnabled) && State.bValue && !State.bBlocksActions;
		}));
		TestTrue(TEXT("The widget lists its hover listener"), Owner.Connections.ContainsByPredicate([](const FUMGScannerConnection& Connection)
		{
			return Connection.Name == TEXT("OnButtonBaseHovered")
				&& Connection.Handler
				&& Connection.Handler->FunctionName == TOptional<FName>(GET_FUNCTION_NAME_CHECKED(UUMGScannerCommonUITestButton, HandleHovered));
		}));
	});

	It("Reports a locked button's lock-click listener, and the lock as a blocking state", [this]()
	{
		PlayButton->SetIsLocked(true);

		const FUMGScannerActionList List = UUMGScannerSubsystem::Get()->GetActions(ScreenRef);

		const FUMGScannerAction* Click = List.Actions.FindByPredicate([&List](const FUMGScannerAction& Action)
		{
			return List.Widgets[Action.OwnerIndex].Name == TOptional<FName>(TEXT("PlayButton"));
		});
		if (!TestNotNull(TEXT("The button's click"), Click))
		{
			return;
		}
		if (TestTrue(TEXT("The click has a handler"), Click->ExpectedOutcome.Handler.IsSet()))
		{
			TestEqual(TEXT("It is the lock-click listener"), Click->ExpectedOutcome.Handler->FunctionName,
				TOptional<FName>(GET_FUNCTION_NAME_CHECKED(UUMGScannerCommonUITestButton, HandleLockClicked)));
		}
		TestFalse(TEXT("Unavailable"), Click->Availability.bAvailable);
		TestTrue(TEXT("The lock is reported"), Click->Availability.States.ContainsByPredicate([](const FUMGScannerWidgetState& State)
		{
			return State.Name == GET_FUNCTION_NAME_CHECKED(UCommonButtonBase, GetLocked) && State.bValue && State.bBlocksActions;
		}));
	});

	It("Names only delegates and events that UCommonButtonBase declares", [this]()
	{
		using namespace UE::UMGScanner::CommonUI;
		const UClass* Class = UCommonButtonBase::StaticClass();
		for (const FName Delegate : { OnButtonBaseClickedName, OnButtonBaseLockClickedName })
		{
			TestNotNull(*FString::Printf(TEXT("%s is a delegate"), *Delegate.ToString()),
				CastField<FMulticastDelegateProperty>(Class->FindPropertyByName(Delegate)));
		}
		for (const FName Event : { BPOnClickedName, BPOnLockClickedName })
		{
			TestNotNull(*FString::Printf(TEXT("%s is a function"), *Event.ToString()), Class->FindFunctionByName(Event));
		}
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
