// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/MultiBoxExtender.h"
#include "Framework/MultiBox/SPrioritizedWrapBox.h"
#include "Framework/MultiBox/SToolBarButtonBlock.h"
#include "Layout/ArrangedChildren.h"
#include "Widgets/Layout/SBox.h"

#include <new>

// Tests for the menu and toolbar framework (Framework/MultiBox): extenders, menu entry parameters, toolbar buttons and
// the prioritized wrap box, in states that used to crash or misbehave.

namespace UE::Slate::Test::MultiBox
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;
}

// FExtender::Combine dereferenced null extenders.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateMultiBoxExtenderCombineNullTest, "Slate.MultiBox.Extender.CombineSkipsNullExtenders", UE::Slate::Test::MultiBox::TestFlags)
bool FSlateMultiBoxExtenderCombineNullTest::RunTest(const FString& Parameters)
{
	TSharedRef<FExtender> Valid = MakeShared<FExtender>();
	Valid->AddMenuExtension(TEXT("SlateMultiBoxTestHook"), EExtensionHook::After, nullptr, FMenuExtensionDelegate::CreateLambda([](FMenuBuilder&) {}));

	const TArray<TSharedPtr<FExtender>> Extenders = { nullptr, Valid, nullptr };
	const TSharedRef<FExtender> Combined = FExtender::Combine(Extenders);
	TestEqual(TEXT("Null extenders are skipped"), Combined->NumExtensions(), 1);
	return true;
}

// FExtender::Apply iterated the live Extensions array: an extension delegate removing its own extension shifted the next one into its slot,
// and the next extension was skipped.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateMultiBoxExtenderApplyRemovesDuringApplyTest, "Slate.MultiBox.Extender.ApplyWhenADelegateRemovesItsExtension", UE::Slate::Test::MultiBox::TestFlags)
bool FSlateMultiBoxExtenderApplyRemovesDuringApplyTest::RunTest(const FString& Parameters)
{
	const FName Hook(TEXT("SlateMultiBoxTestHook"));
	TSharedRef<FExtender> Extender = MakeShared<FExtender>();

	int32 NumFirstApplied = 0;
	int32 NumSecondApplied = 0;
	TSharedPtr<const FExtensionBase> FirstExtension;
	FirstExtension = Extender->AddMenuExtension(Hook, EExtensionHook::After, nullptr, FMenuExtensionDelegate::CreateLambda([&](FMenuBuilder&)
	{
		++NumFirstApplied;
		Extender->RemoveExtension(FirstExtension.ToSharedRef());
	}));
	Extender->AddMenuExtension(Hook, EExtensionHook::After, nullptr, FMenuExtensionDelegate::CreateLambda([&](FMenuBuilder&) { ++NumSecondApplied; }));

	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection*/ true, nullptr);
	Extender->Apply(Hook, EExtensionHook::After, MenuBuilder);

	TestEqual(TEXT("The first extension is applied"), NumFirstApplied, 1);
	TestEqual(TEXT("The second extension is applied even though the first one removed itself"), NumSecondApplied, 1);
	TestEqual(TEXT("The first extension was removed"), Extender->NumExtensions(), 1);
	return true;
}

// FMenuEntryParams::UserInterfaceActionType had no initializer.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateMultiBoxMenuEntryParamsDefaultActionTypeTest, "Slate.MultiBox.MenuEntryParams.DefaultActionTypeIsButton", UE::Slate::Test::MultiBox::TestFlags)
bool FSlateMultiBoxMenuEntryParamsDefaultActionTypeTest::RunTest(const FString& Parameters)
{
	// Construct into memory filled with a pattern so that a missing initializer is visible deterministically.
	alignas(FMenuEntryParams) uint8 Storage[sizeof(FMenuEntryParams)];
	FMemory::Memset(Storage, 0xAB, sizeof(Storage));
	FMenuEntryParams* Params = new (Storage) FMenuEntryParams();
	TestEqual(TEXT("UserInterfaceActionType defaults to Button"), (int32)Params->UserInterfaceActionType, (int32)EUserInterfaceActionType::Button);
	Params->~FMenuEntryParams();
	return true;
}

// SPrioritizedWrapBox kept stale blocks referring to removed slots, and indexed its child proxies out of bounds.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateMultiBoxPrioritizedWrapBoxRemoveSlotsTest, "Slate.MultiBox.PrioritizedWrapBox.AddAndRemoveSlots", UE::Slate::Test::MultiBox::TestFlags)
bool FSlateMultiBoxPrioritizedWrapBoxRemoveSlotsTest::RunTest(const FString& Parameters)
{
	TSharedRef<SPrioritizedWrapBox> WrapBox = SNew(SPrioritizedWrapBox);
	TArray<TSharedRef<SWidget>> Children;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		TSharedRef<SWidget> Child = SNew(SBox).WidthOverride(20.f).HeightOverride(10.f);
		Children.Add(Child);
		WrapBox->AddSlot()[Child];
	}

	const FGeometry Geometry = FGeometry::MakeRoot(FVector2f(200.f, 100.f), FSlateLayoutTransform());
	auto Layout = [&WrapBox, &Geometry]() -> int32
	{
		WrapBox->SlatePrepass(1.f);
		FArrangedChildren Arranged(EVisibility::Visible);
		WrapBox->ArrangeChildren(Geometry, Arranged);
		return Arranged.Num();
	};

	TestEqual(TEXT("4 children arranged"), Layout(), 4);

	// Remove the last slot: the remaining proxies are unchanged, the slot count is not.
	WrapBox->RemoveSlot(Children.Pop());
	TestEqual(TEXT("3 children arranged after removing the last slot"), Layout(), 3);

	// Add a slot back: the new child must be arranged.
	TSharedRef<SWidget> Added = SNew(SBox).WidthOverride(20.f).HeightOverride(10.f);
	Children.Add(Added);
	WrapBox->AddSlot()[Added];
	TestEqual(TEXT("4 children arranged after adding a slot"), Layout(), 4);

	// Remove all slots, then lay out twice.
	for (const TSharedRef<SWidget>& Child : Children)
	{
		WrapBox->RemoveSlot(Child);
	}
	TestEqual(TEXT("No children arranged after removing all slots"), Layout(), 0);
	TestEqual(TEXT("No children arranged on the next frame"), Layout(), 0);
	return true;
}

// SToolBarButtonBlock::GetBlockVisibility called GetAction().ToSharedRef() whenever an action list was set,
// also for buttons that have a command list but no command.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateMultiBoxToolBarButtonWithoutCommandTest, "Slate.MultiBox.ToolBarButton.ButtonWithoutCommand", UE::Slate::Test::MultiBox::TestFlags)
bool FSlateMultiBoxToolBarButtonWithoutCommandTest::RunTest(const FString& Parameters)
{
	TSharedRef<FUICommandList> CommandList = MakeShared<FUICommandList>();
	FSlimHorizontalUniformToolBarBuilder Builder(CommandList, FMultiBoxCustomization::None);

	FButtonArgs Args;
	Args.CommandList = CommandList;
	Args.Action = FUIAction(FExecuteAction::CreateLambda([]() {}));
	Args.UserInterfaceActionType = EUserInterfaceActionType::Button;
	Args.LabelOverride = FText::FromString(TEXT("Label"));
	Builder.AddToolBarButton(Args);

	TSharedRef<SWidget> Widget = Builder.MakeWidget();
	Widget->SlatePrepass(1.f);
	TestTrue(TEXT("The toolbar was built and laid out"), Widget->GetDesiredSize().X >= 0.f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
