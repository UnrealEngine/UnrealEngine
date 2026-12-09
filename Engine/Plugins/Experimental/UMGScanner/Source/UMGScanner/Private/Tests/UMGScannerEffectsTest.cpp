// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "UMGScannerSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/VerticalBox.h"
#include "Misc/AutomationTest.h"
#include "UMGScannerExtensions.h"
#include "UMGScannerTestWidgets.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "WHRefCache.h"
#include "Widgets/SWidget.h"

BEGIN_DEFINE_SPEC(
	FUMGScannerEffectsTest,
	"Editor.UMG.UMGScanner.Effects",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter | EAutomationTestFlags::CriticalPriority)

/** The screen's Slate widget is kept alive here, because a ref resolves only while it exists. */
TStrongObjectPtr<UUMGScannerTestWidget> Screen;
TSharedPtr<SWidget> ScreenSlate;
TStrongObjectPtr<UUMGScannerTestListener> Listener;
UButton* Button = nullptr;
FString ButtonRef;

/** Extensions a test registers, removed after it even when it fails early. */
TArray<UE::UMGScanner::FScannerExtensionHandle> Handles;

END_DEFINE_SPEC(FUMGScannerEffectsTest)

void FUMGScannerEffectsTest::Define()
{
	BeforeEach([this]()
	{
		// Blueprint bytecode needs a generated class, which a Runtime-module test can't build, so these cover the native paths.
		// Bytecode handlers are checked live.
		Screen.Reset(NewObject<UUMGScannerTestWidget>(GetTransientPackage(), TEXT("EffectsScreen")));
		UWidgetTree* Tree = NewObject<UWidgetTree>(Screen.Get(), TEXT("WidgetTree"));
		Screen->WidgetTree = Tree;
		UVerticalBox* Box = Tree->ConstructWidget<UVerticalBox>();
		Tree->RootWidget = Box;
		Button = Tree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("Button"));
		Box->AddChildToVerticalBox(Button);
		Listener.Reset(NewObject<UUMGScannerTestListener>(GetTransientPackage(), TEXT("Listener")));

		ScreenSlate = Screen->TakeWidget();
		ButtonRef = UE::WidgetHelper::FWidgetRefCache::Get().GetOrAssignRef(Button->GetCachedWidget().ToSharedRef(), "t").ToString();
	});

	AfterEach([this]()
	{
		for (const UE::UMGScanner::FScannerExtensionHandle Handle : Handles)
		{
			UE::UMGScanner::UnregisterScannerExtension(Handle);
		}
		Handles.Reset();
		ScreenSlate.Reset();
		Screen.Reset();
		Listener.Reset();
		Button = nullptr;
	});

	It("Lists a native click listener as one step it doesn't read", [this]()
	{
		Button->OnClicked.AddDynamic(Listener.Get(), &UUMGScannerTestListener::HandleClicked);

		const FUMGScannerEffectList Effects =
			UUMGScannerSubsystem::Get()->GetActionEffects(ButtonRef, GET_MEMBER_NAME_CHECKED(UButton, OnClicked));

		if (TestEqual(TEXT("One step"), Effects.Steps.Num(), 1))
		{
			const FUMGScannerEffectStep& Step = Effects.Steps[0];
			TestEqual(TEXT("It calls the listener's function"), Step.Name, GET_FUNCTION_NAME_CHECKED(UUMGScannerTestListener, HandleClicked));
			TestEqual(TEXT("On the listener"), Step.Target, TOptional<FString>(TEXT("Listener")));
			TestEqual(TEXT("At the top"), Step.Depth, 0);
			TestEqual(TEXT("It is C++"), Step.NotWalked, TOptional<EUMGScannerNotWalkedReason>(EUMGScannerNotWalkedReason::Native));
		}
	});

	It("Reads a binding through the click folded into it", [this]()
	{
		using namespace UE::UMGScanner;
		// A button that registers its own binding, as a CommonUI button with a triggering input does: the binding names no handler,
		// the click it folds in fires the delegate.
		static const uint8 BindingKey = 0;
		FScanExtension Binding;
		Binding.Scan = [](FWidgetScan& Scan)
		{
			if (Scan.GetWidget().GetFName() != TEXT("Button"))
			{
				return;
			}
			FWidgetAction Bound;
			Bound.Name = TEXT("Bound");
			Bound.Key = &BindingKey;
			Scan.AddAction(MoveTemp(Bound));
			FWidgetAction Press;
			Press.Name = TEXT("Press");
			Press.FiredDelegate = GET_MEMBER_NAME_CHECKED(UButton, OnClicked);
			Press.SameAs = &BindingKey;
			Scan.AddAction(MoveTemp(Press));
		};
		Handles.Add(RegisterScanExtension(MoveTemp(Binding)));
		Button->OnClicked.AddDynamic(Listener.Get(), &UUMGScannerTestListener::HandleClicked);

		const FUMGScannerEffectList Effects = UUMGScannerSubsystem::Get()->GetActionEffects(ButtonRef, TEXT("Bound"));

		if (TestEqual(TEXT("One step"), Effects.Steps.Num(), 1))
		{
			TestEqual(TEXT("It calls the click's listener"), Effects.Steps[0].Name,
				GET_FUNCTION_NAME_CHECKED(UUMGScannerTestListener, HandleClicked));
		}
	});

	It("Lists nothing for an action that runs no readable function", [this]()
	{
		const FUMGScannerEffectList Effects =
			UUMGScannerSubsystem::Get()->GetActionEffects(ButtonRef, GET_MEMBER_NAME_CHECKED(UButton, OnClicked));
		TestEqual(TEXT("No steps"), Effects.Steps.Num(), 0);
	});

	It("Reads one of the widget's functions, and nothing for a function it doesn't have", [this]()
	{
		const FUMGScannerEffectList Effects =
			UUMGScannerSubsystem::Get()->GetFunctionEffects(ButtonRef, GET_FUNCTION_NAME_CHECKED(UButton, IsPressed));
		if (TestEqual(TEXT("One step"), Effects.Steps.Num(), 1))
		{
			TestFalse(TEXT("The widget itself is no target"), Effects.Steps[0].Target.IsSet());
			TestEqual(TEXT("It is C++"), Effects.Steps[0].NotWalked, TOptional<EUMGScannerNotWalkedReason>(EUMGScannerNotWalkedReason::Native));
		}

		// RaiseScriptError reaches script and MCP callers only, so a direct C++ call just gets an empty list.
		TestEqual(TEXT("No steps for an unknown function"),
			UUMGScannerSubsystem::Get()->GetFunctionEffects(ButtonRef, TEXT("NoSuchFunction")).Steps.Num(), 0);
	});

	It("Lists nothing for a ref that doesn't resolve", [this]()
	{
		const FUMGScannerEffectList Effects =
			UUMGScannerSubsystem::Get()->GetActionEffects(TEXT("t_does_not_exist"), GET_MEMBER_NAME_CHECKED(UButton, OnClicked));
		TestEqual(TEXT("No steps"), Effects.Steps.Num(), 0);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
