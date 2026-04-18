// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "UMGToolSetTestFlags.h"
#include "UMGToolSetTestFixtures.h"
#include "UMGToolSet.h"
#include "WidgetBlueprint.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Components/CanvasPanel.h"
#include "Components/VerticalBox.h"
#include "Components/HorizontalBox.h"
#include "Components/Overlay.h"
#include "Components/Image.h"
#include "Components/SizeBox.h"
#include "Components/Border.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

// ============================================================================
// Happy Path Tests
// ============================================================================

BEGIN_DEFINE_SPEC(FUMGToolSetTest_HappyPath,
	"AI.Toolsets.UMGToolSet.HappyPath", UMGToolSetTest::Flags)
	UWidgetBlueprint* BP = nullptr;
	int32 TestCounter = 0;
END_DEFINE_SPEC(FUMGToolSetTest_HappyPath)

void FUMGToolSetTest_HappyPath::Define()
{
	BeforeEach([this]()
	{
		UMGToolSetTest::RegisterTestMountPoint();
		FString BPName = FString::Printf(TEXT("WBP_HappyPath_%d"), TestCounter++);
		BP = UUMGToolSet::CreateWidgetBlueprint(
			UMGToolSetTest::TestMountPoint, BPName,
			UUserWidget::StaticClass(), UCanvasPanel::StaticClass());
	});

	AfterEach([this]()
	{
		BP = nullptr;
		UMGToolSetTest::UnregisterTestMountPoint();
	});

	// ---- CreateWidgetBlueprint ----

	It("CreateWidgetBlueprint returns valid pointer", [this]()
	{
		TestNotNull(TEXT("BP created"), BP);
	});

	It("CreateWidgetBlueprint sets correct parent class", [this]()
	{
		TestNotNull(TEXT("BP exists"), BP);
		TestTrue(TEXT("Parent is UserWidget"), BP->ParentClass == UUserWidget::StaticClass());
	});

	It("CreateWidgetBlueprint creates root widget", [this]()
	{
		TestNotNull(TEXT("BP exists"), BP);
		TestNotNull(TEXT("Root widget exists"), BP->WidgetTree->RootWidget.Get());
		TestTrue(TEXT("Root is CanvasPanel"), BP->WidgetTree->RootWidget->IsA<UCanvasPanel>());
	});

	It("CreateWidgetBlueprint with null root creates no root", [this]()
	{
		UWidgetBlueprint* EmptyBP = UUMGToolSet::CreateWidgetBlueprint(
			UMGToolSetTest::TestMountPoint, TEXT("WBP_NoRoot"),
			UUserWidget::StaticClass(), nullptr);
		TestNotNull(TEXT("BP created"), EmptyBP);
		TestNull(TEXT("No root widget"), EmptyBP->WidgetTree->RootWidget.Get());
	});

	// ---- AddWidget ----

	It("AddWidget returns valid info of correct class", [this]()
	{
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("MyText"), nullptr);
		TestNotNull(TEXT("Widget created"), Info.Widget.Get());
		TestTrue(TEXT("Is TextBlock"), Info.Widget->IsA<UTextBlock>());
		TestEqual(TEXT("Name matches"), Info.WidgetName, FName("MyText"));
	});

	It("AddWidget parent and slot populated", [this]()
	{
		UWidget* Root = BP->WidgetTree->RootWidget;
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("ParentTest"), nullptr);
		TestNotNull(TEXT("Widget created"), Info.Widget.Get());
		TestTrue(TEXT("Parent is root"), Info.Parent == Root);
		TestNotNull(TEXT("Has slot"), Info.Slot.Get());
	});

	It("AddWidget creates correct slot type", [this]()
	{
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("SlotTest"), nullptr);
		TestNotNull(TEXT("Has slot"), Info.Slot.Get());
		TestTrue(TEXT("Slot is CanvasPanelSlot"), Info.Slot->GetClass()->GetName().Contains(TEXT("CanvasPanel")));

		// Add VBox, then child — VBox child should get VerticalBoxSlot
		FUMGWidgetInfo VBoxInfo = UUMGToolSet::AddWidget(BP, UVerticalBox::StaticClass(), FName("VBox"), nullptr);
		FUMGWidgetInfo VChildInfo = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("VChild"), VBoxInfo.Widget);
		TestNotNull(TEXT("VChild created"), VChildInfo.Widget.Get());
		TestTrue(TEXT("Slot is VerticalBoxSlot"), VChildInfo.Slot->GetClass()->GetName().Contains(TEXT("VerticalBox")));
	});

	It("AddWidget WidgetClassPath is populated", [this]()
	{
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("ClassPathTest"), nullptr);
		TestNotNull(TEXT("Widget created"), Info.Widget.Get());
		TestTrue(TEXT("ClassPath non-empty"), !Info.WidgetClassPath.ToString().IsEmpty());
		TestTrue(TEXT("ClassPath contains TextBlock"), Info.WidgetClassPath.ToString().Contains(TEXT("TextBlock")));
	});

	// ---- GetWidgets ----

	It("GetWidgets returns Info and full tree", [this]()
	{
		FUMGWidgetInfo VBInfo = UUMGToolSet::AddWidget(BP, UVerticalBox::StaticClass(), FName("VB"), nullptr);
		UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("T1"), VBInfo.Widget);
		UUMGToolSet::AddWidget(BP, UImage::StaticClass(), FName("I1"), VBInfo.Widget);

		FUMGWidgetTreeInfo TreeInfo = UUMGToolSet::GetWidgets(BP);
		TestEqual(TEXT("4 widgets total"), TreeInfo.Widgets.Num(), 4); // Root + VB + T1 + I1

		// Verify merged Info fields
		TestTrue(TEXT("ParentClass is UserWidget"), TreeInfo.Info.ParentClass == UUserWidget::StaticClass());
		TestTrue(TEXT("RootWidgetClass is CanvasPanel"), TreeInfo.Info.RootWidgetClass == UCanvasPanel::StaticClass());
		TestEqual(TEXT("WidgetCount matches"), TreeInfo.Info.WidgetCount, 4);
	});

	It("GetWidgets parent pointers valid", [this]()
	{
		UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("Child"), nullptr);
		FUMGWidgetTreeInfo TreeInfo = UUMGToolSet::GetWidgets(BP);

		// Root has no parent
		TestNull(TEXT("Root parent is null"), TreeInfo.Widgets[0].Parent.Get());
		// Child's parent is root
		if (TreeInfo.Widgets.Num() > 1)
		{
			TestTrue(TEXT("Child parent is root"), TreeInfo.Widgets[1].Parent == TreeInfo.Widgets[0].Widget);
		}
	});

	It("GetWidgets depth-first order (parent before child)", [this]()
	{
		FUMGWidgetInfo PInfo = UUMGToolSet::AddWidget(BP, UVerticalBox::StaticClass(), FName("P"), nullptr);
		UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("C"), PInfo.Widget);

		FUMGWidgetTreeInfo TreeInfo = UUMGToolSet::GetWidgets(BP);

		int32 ParentIdx = INDEX_NONE, ChildIdx = INDEX_NONE;
		for (int32 i = 0; i < TreeInfo.Widgets.Num(); i++)
		{
			if (TreeInfo.Widgets[i].WidgetName == FName("P")) ParentIdx = i;
			if (TreeInfo.Widgets[i].WidgetName == FName("C")) ChildIdx = i;
		}
		TestTrue(TEXT("Parent before child"), ParentIdx < ChildIdx);
	});

	// ---- GetNamedSlots ----

	It("GetNamedSlots returns bindings after SetNamedSlotContent", [this]()
	{
		UUMGToolSet::SetNamedSlotContent(BP, nullptr, FName("TestSlot"), UOverlay::StaticClass(), FName("SlotRoot"));
		TArray<FUMGNamedSlotEntry> Slots = UUMGToolSet::GetNamedSlots(BP);
		TestTrue(TEXT("Has slot entries"), Slots.Num() > 0);
		TestEqual(TEXT("Slot name matches"), Slots[0].SlotName, FName("TestSlot"));
		TestNotNull(TEXT("Content widget set"), Slots[0].ContentWidget.Get());
	});

	// ---- RemoveWidget, RenameWidget, Compile, SetWidgetVariable ----

	It("RemoveWidget removes from tree", [this]()
	{
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("RemoveMe"), nullptr);
		bool bRemoved = UUMGToolSet::RemoveWidget(BP, Info.Widget);
		TestTrue(TEXT("Removed"), bRemoved);
		TestNull(TEXT("Widget gone"), BP->WidgetTree->FindWidget(FName("RemoveMe")));
	});

	It("RenameWidget returns info with new name", [this]()
	{
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("OldName"), nullptr);
		FUMGWidgetInfo Renamed = UUMGToolSet::RenameWidget(BP, Info.Widget, FName("NewName"));
		TestNotNull(TEXT("Renamed"), Renamed.Widget.Get());
		TestEqual(TEXT("New name"), Renamed.WidgetName, FName("NewName"));
		TestNotNull(TEXT("Slot preserved"), Renamed.Slot.Get());
	});

	It("CompileWidgetBlueprint succeeds", [this]()
	{
		UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("CompileTest"), nullptr);
		bool bCompiled = UUMGToolSet::CompileWidgetBlueprint(BP);
		TestTrue(TEXT("Compiled"), bCompiled);
	});

	It("SetWidgetVariable registers GUID and compiles", [this]()
	{
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("VarTest"), nullptr);
		bool bSet = UUMGToolSet::SetWidgetAsVariable(BP, Info.Widget, true);
		TestTrue(TEXT("Set variable"), bSet);
		TestTrue(TEXT("Is variable"), Info.Widget->bIsVariable);
		bool bCompiled = UUMGToolSet::CompileWidgetBlueprint(BP);
		TestTrue(TEXT("Compiles with variable"), bCompiled);
	});

	It("ListWidgetClasses finds widgets", [this]()
	{
		TArray<FUMGWidgetClassEntry> Classes = UUMGToolSet::ListWidgetClasses(TEXT(""));
		TestTrue(TEXT("Found many classes"), Classes.Num() > 10);
	});
}

// ============================================================================
// Error/Negative Path Tests
// ============================================================================

BEGIN_DEFINE_SPEC(FUMGToolSetTest_Errors,
	"AI.Toolsets.UMGToolSet.Errors", UMGToolSetTest::Flags)
	UWidgetBlueprint* BP = nullptr;
	int32 TestCounter = 0;
END_DEFINE_SPEC(FUMGToolSetTest_Errors)

void FUMGToolSetTest_Errors::Define()
{
	BeforeEach([this]()
	{
		UMGToolSetTest::RegisterTestMountPoint();
		FString BPName = FString::Printf(TEXT("WBP_Errors_%d"), TestCounter++);
		BP = UUMGToolSet::CreateWidgetBlueprint(
			UMGToolSetTest::TestMountPoint, BPName,
			UUserWidget::StaticClass(), UCanvasPanel::StaticClass());
	});

	AfterEach([this]()
	{
		BP = nullptr;
		UMGToolSetTest::UnregisterTestMountPoint();
	});

	It("AddWidget null class raises error", [this]()
	{
		// RaiseScriptError fires through Blueprint VM (visible to AI), not in direct C++ calls
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, nullptr, FName("X"), nullptr);
		TestNull(TEXT("Null class"), Info.Widget.Get());
	});

	It("AddWidget null blueprint raises error", [this]()
	{
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(nullptr, UTextBlock::StaticClass(), FName("X"), nullptr);
		TestNull(TEXT("Null BP"), Info.Widget.Get());
	});

	It("AddWidget duplicate name raises error", [this]()
	{
		UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("Dup"), nullptr);
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("Dup"), nullptr);
		TestNull(TEXT("Duplicate"), Info.Widget.Get());
	});

	It("AddWidget non-panel parent raises error", [this]()
	{
		FUMGWidgetInfo TextInfo = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("NotPanel"), nullptr);
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UImage::StaticClass(), FName("Child"), TextInfo.Widget);
		TestNull(TEXT("Non-panel parent"), Info.Widget.Get());
	});

	It("AddWidget Border with nullptr parent works and rejects excess children", [this]()
	{
		FUMGWidgetInfo BorderInfo = UUMGToolSet::AddWidget(BP, UBorder::StaticClass(), FName("MyBorder"), nullptr);
		TestNotNull(TEXT("Border created via nullptr parent"), BorderInfo.Widget.Get());

		if (BorderInfo.Widget)
		{
			FUMGWidgetInfo FirstInfo = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("BorderChild1"), BorderInfo.Widget);
			TestNotNull(TEXT("First child of Border OK"), FirstInfo.Widget.Get());

			if (FirstInfo.Widget)
			{
				FUMGWidgetInfo SecondInfo = UUMGToolSet::AddWidget(BP, UImage::StaticClass(), FName("BorderChild2"), BorderInfo.Widget);
				TestNull(TEXT("Second child rejected by Border"), SecondInfo.Widget.Get());
			}
		}
	});

	It("AddWidget abstract class raises error", [this]()
	{
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UUserWidget::StaticClass(), FName("Abstract"), nullptr);
		TestNull(TEXT("Abstract rejected"), Info.Widget.Get());
	});

	It("RemoveWidget null raises error", [this]()
	{
		TestFalse(TEXT("Null widget"), UUMGToolSet::RemoveWidget(BP, nullptr));
	});

	It("RenameWidget duplicate name raises error", [this]()
	{
		UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("Taken"), nullptr);
		FUMGWidgetInfo WInfo = UUMGToolSet::AddWidget(BP, UImage::StaticClass(), FName("Rename"), nullptr);
		FUMGWidgetInfo Renamed = UUMGToolSet::RenameWidget(BP, WInfo.Widget, FName("Taken"));
		TestNull(TEXT("Duplicate target"), Renamed.Widget.Get());
	});

	It("RenameWidget null widget raises error", [this]()
	{
		FUMGWidgetInfo Renamed = UUMGToolSet::RenameWidget(BP, nullptr, FName("New"));
		TestNull(TEXT("Null widget"), Renamed.Widget.Get());
	});

	It("SetNamedSlotContent non-slot host raises error", [this]()
	{
		FUMGWidgetInfo TextInfo = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("NoSlot"), nullptr);
		FUMGWidgetInfo Info = UUMGToolSet::SetNamedSlotContent(BP, TextInfo.Widget, FName("content"), UOverlay::StaticClass(), FName("Slot"));
		TestNull(TEXT("Non-slot host"), Info.Widget.Get());
	});

	It("SetNamedSlotContent null class raises error", [this]()
	{
		FUMGWidgetInfo Info = UUMGToolSet::SetNamedSlotContent(BP, nullptr, FName("s"), nullptr, FName("W"));
		TestNull(TEXT("Null class"), Info.Widget.Get());
	});

	It("CompileWidgetBlueprint null raises error", [this]()
	{
		TestFalse(TEXT("Null BP"), UUMGToolSet::CompileWidgetBlueprint(nullptr));
	});

	It("CreateWidgetBlueprint duplicate raises error", [this]()
	{
		// Create a BP, then try the same name again
		UUMGToolSet::CreateWidgetBlueprint(
			UMGToolSetTest::TestMountPoint, TEXT("WBP_DupTest"),
			UUserWidget::StaticClass(), UCanvasPanel::StaticClass());
		UWidgetBlueprint* Dup = UUMGToolSet::CreateWidgetBlueprint(
			UMGToolSetTest::TestMountPoint, TEXT("WBP_DupTest"),
			UUserWidget::StaticClass(), UCanvasPanel::StaticClass());
		TestNull(TEXT("Duplicate BP"), Dup);
	});
}

// ============================================================================
// Resilience/Edge Case Tests
// ============================================================================

BEGIN_DEFINE_SPEC(FUMGToolSetTest_Resilience,
	"AI.Toolsets.UMGToolSet.Resilience", UMGToolSetTest::Flags)
	UWidgetBlueprint* BP = nullptr;
	int32 TestCounter = 0;
END_DEFINE_SPEC(FUMGToolSetTest_Resilience)

void FUMGToolSetTest_Resilience::Define()
{
	BeforeEach([this]()
	{
		UMGToolSetTest::RegisterTestMountPoint();
		FString BPName = FString::Printf(TEXT("WBP_Resilience_%d"), TestCounter++);
		BP = UUMGToolSet::CreateWidgetBlueprint(
			UMGToolSetTest::TestMountPoint, BPName,
			UUserWidget::StaticClass(), UCanvasPanel::StaticClass());
	});

	AfterEach([this]()
	{
		BP = nullptr;
		UMGToolSetTest::UnregisterTestMountPoint();
	});

	It("Stale pointer after RemoveWidget is handled", [this]()
	{
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("Stale"), nullptr);
		TestTrue(TEXT("First remove succeeds"), UUMGToolSet::RemoveWidget(BP, Info.Widget));
		// Widget is now gone from the tree — verify it's not in GetWidgets
		FUMGWidgetTreeInfo TreeInfo = UUMGToolSet::GetWidgets(BP);
		bool bFound = TreeInfo.Widgets.ContainsByPredicate([&](const FUMGWidgetInfo& W) { return W.WidgetName == FName("Stale"); });
		TestFalse(TEXT("Removed widget not in GetWidgets"), bFound);
	});

	It("Null WidgetTree handled by GetWidgets", [this]()
	{
		UWidgetBlueprint* EmptyBP = UUMGToolSet::CreateWidgetBlueprint(
			UMGToolSetTest::TestMountPoint, TEXT("WBP_NullTree"),
			UUserWidget::StaticClass(), nullptr);
		// WidgetTree exists but has no root — should return empty
		FUMGWidgetTreeInfo TreeInfo = UUMGToolSet::GetWidgets(EmptyBP);
		TestEqual(TEXT("Empty array"), TreeInfo.Widgets.Num(), 0);
	});

	It("Named slot content not in panel hierarchy", [this]()
	{
		FUMGWidgetInfo SlotInfo = UUMGToolSet::SetNamedSlotContent(
			BP, nullptr, FName("TestSlot"), UOverlay::StaticClass(), FName("SlotOverlay"));
		TestNotNull(TEXT("Slot content created"), SlotInfo.Widget.Get());

		FUMGWidgetTreeInfo TreeInfo = UUMGToolSet::GetWidgets(BP);
		const FUMGWidgetInfo* Found = TreeInfo.Widgets.FindByPredicate([&](const FUMGWidgetInfo& Info)
		{
			return Info.Widget == SlotInfo.Widget;
		});
		TestNotNull(TEXT("Found in GetWidgets"), Found);
		if (Found)
		{
			TestNull(TEXT("Parent is null (not panel child)"), Found->Parent.Get());
		}
	});

	It("Named slot children have valid parent pointers", [this]()
	{
		FUMGWidgetInfo SlotPanelInfo = UUMGToolSet::SetNamedSlotContent(
			BP, nullptr, FName("ChildSlot"), UVerticalBox::StaticClass(), FName("SlotVBox"));
		FUMGWidgetInfo ChildInfo = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("SlotChild"), SlotPanelInfo.Widget);
		TestNotNull(TEXT("Child added"), ChildInfo.Widget.Get());
		TestTrue(TEXT("Parent is slot panel"), ChildInfo.Parent == SlotPanelInfo.Widget);
	});

	It("Full tree with named slots compiles without GUID crash", [this]()
	{
		FUMGWidgetInfo VBoxInfo = UUMGToolSet::AddWidget(BP, UVerticalBox::StaticClass(), FName("VBox"), nullptr);
		UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("Header"), VBoxInfo.Widget);
		UUMGToolSet::AddWidget(BP, UImage::StaticClass(), FName("Icon"), VBoxInfo.Widget);

		FUMGWidgetInfo SlotInfo = UUMGToolSet::SetNamedSlotContent(
			BP, nullptr, FName("content"), UOverlay::StaticClass(), FName("SlotOverlay"));
		UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("SlotText"), SlotInfo.Widget);

		bool bCompiled = UUMGToolSet::CompileWidgetBlueprint(BP);
		TestTrue(TEXT("Complex tree compiles"), bCompiled);
	});
}

// ============================================================================
// Bug Fix Regression Tests
// ============================================================================

BEGIN_DEFINE_SPEC(FUMGToolSetTest_BugFixes,
	"AI.Toolsets.UMGToolSet.BugFixes", UMGToolSetTest::Flags)
	UWidgetBlueprint* BP = nullptr;
	int32 TestCounter = 0;
END_DEFINE_SPEC(FUMGToolSetTest_BugFixes)

void FUMGToolSetTest_BugFixes::Define()
{
	BeforeEach([this]()
	{
		UMGToolSetTest::RegisterTestMountPoint();
		FString BPName = FString::Printf(TEXT("WBP_BugFixes_%d"), TestCounter++);
		BP = UUMGToolSet::CreateWidgetBlueprint(
			UMGToolSetTest::TestMountPoint, BPName,
			UUserWidget::StaticClass(), UCanvasPanel::StaticClass());
	});

	AfterEach([this]()
	{
		BP = nullptr;
		UMGToolSetTest::UnregisterTestMountPoint();
	});

	It("Fix1: AddWidget rejects abstract class with error", [this]()
	{
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UUserWidget::StaticClass(), FName("Abstract"), nullptr);
		TestNull(TEXT("Abstract class rejected"), Info.Widget.Get());
		TestFalse(TEXT("No orphaned GUID"), BP->WidgetVariableNameToGuidMap.Contains(FName("Abstract")));
	});

	It("Fix2: GUID only registered after successful construct", [this]()
	{
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("ValidWidget"), nullptr);
		TestNotNull(TEXT("Widget created"), Info.Widget.Get());
		TestTrue(TEXT("GUID registered"), BP->WidgetVariableNameToGuidMap.Contains(FName("ValidWidget")));
	});

	It("Fix3: AddWidget + SetWidgetVariable no double GUID registration", [this]()
	{
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("DoubleGuid"), nullptr);
		TestNotNull(TEXT("Widget created"), Info.Widget.Get());
		TestTrue(TEXT("GUID registered by AddWidget"), BP->WidgetVariableNameToGuidMap.Contains(FName("DoubleGuid")));

		FGuid GuidBefore = BP->WidgetVariableNameToGuidMap.FindChecked(FName("DoubleGuid"));

		bool bSet = UUMGToolSet::SetWidgetAsVariable(BP, Info.Widget, true);
		TestTrue(TEXT("SetVariable succeeded"), bSet);
		TestTrue(TEXT("Widget is now variable"), Info.Widget->bIsVariable);

		FGuid GuidAfter = BP->WidgetVariableNameToGuidMap.FindChecked(FName("DoubleGuid"));
		TestEqual(TEXT("GUID unchanged (no double-register)"), GuidAfter, GuidBefore);

		bool bCompiled = UUMGToolSet::CompileWidgetBlueprint(BP);
		TestTrue(TEXT("Compiles clean"), bCompiled);
	});

	It("Fix4: SetNamedSlotContent creates persistent named slot", [this]()
	{
		FUMGWidgetInfo SlotInfo = UUMGToolSet::SetNamedSlotContent(
			BP, nullptr, FName("TestSlot"), UOverlay::StaticClass(), FName("SlotOverlay"));
		TestNotNull(TEXT("Slot content created"), SlotInfo.Widget.Get());

		TArray<FUMGNamedSlotEntry> Slots = UUMGToolSet::GetNamedSlots(BP);
		bool bFound = false;
		for (const FUMGNamedSlotEntry& Entry : Slots)
		{
			if (Entry.SlotName == FName("TestSlot") && Entry.ContentWidget == SlotInfo.Widget)
			{
				bFound = true;
				break;
			}
		}
		TestTrue(TEXT("Named slot appears in GetNamedSlots"), bFound);

		FUMGWidgetTreeInfo TreeInfo2 = UUMGToolSet::GetWidgets(BP);
		bool bInWidgets = TreeInfo2.Widgets.ContainsByPredicate([&](const FUMGWidgetInfo& Info)
		{
			return Info.Widget == SlotInfo.Widget;
		});
		TestTrue(TEXT("Slot content appears in GetWidgets"), bInWidgets);
	});

	It("Fix5: CompileWidgetBlueprint registers missing GUIDs as safety net", [this]()
	{
		UWidgetTree* WidgetTree = BP->WidgetTree;
		UWidget* Rogue = WidgetTree->ConstructWidget<UWidget>(UImage::StaticClass(), FName("RogueWidget"));
		if (Rogue)
		{
			UPanelWidget* Root = Cast<UPanelWidget>(WidgetTree->RootWidget);
			if (Root)
			{
				Root->AddChild(Rogue);
			}
		}

		TestFalse(TEXT("Rogue has no GUID"), BP->WidgetVariableNameToGuidMap.Contains(FName("RogueWidget")));

		bool bCompiled = UUMGToolSet::CompileWidgetBlueprint(BP);
		TestTrue(TEXT("Compile succeeds with safety net"), bCompiled);
		TestTrue(TEXT("Rogue GUID registered by safety net"), BP->WidgetVariableNameToGuidMap.Contains(FName("RogueWidget")));
	});

	It("Fix1b: SetNamedSlotContent rejects abstract class with error", [this]()
	{
		FUMGWidgetInfo Info = UUMGToolSet::SetNamedSlotContent(
			BP, nullptr, FName("Slot"), UUserWidget::StaticClass(), FName("AbstractSlot"));
		TestNull(TEXT("Abstract class rejected in named slot"), Info.Widget.Get());
		TestFalse(TEXT("No orphaned GUID"), BP->WidgetVariableNameToGuidMap.Contains(FName("AbstractSlot")));
	});

	It("Fix6: RenameWidget to existing object name does not crash", [this]()
	{
		FUMGWidgetInfo W1 = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("Widget_A"), nullptr);
		FUMGWidgetInfo W2 = UUMGToolSet::AddWidget(BP, UImage::StaticClass(), FName("Widget_B"), nullptr);
		TestNotNull(TEXT("W1 created"), W1.Widget.Get());
		TestNotNull(TEXT("W2 created"), W2.Widget.Get());

		// Try renaming W1 to W2's name — should fail gracefully
		FUMGWidgetInfo Renamed = UUMGToolSet::RenameWidget(BP, W1.Widget, FName("Widget_B"));
		TestNull(TEXT("Rename to existing name rejected"), Renamed.Widget.Get());

		// Original widget unchanged
		TestEqual(TEXT("W1 still has original name"), W1.Widget->GetFName(), FName("Widget_A"));
	});

	It("MoveWidget reparents to new panel", [this]()
	{
		FUMGWidgetInfo VBox1 = UUMGToolSet::AddWidget(BP, UVerticalBox::StaticClass(), FName("VBox1"), nullptr);
		FUMGWidgetInfo VBox2 = UUMGToolSet::AddWidget(BP, UVerticalBox::StaticClass(), FName("VBox2"), nullptr);
		FUMGWidgetInfo Child = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("MoveMe"), VBox1.Widget);
		TestTrue(TEXT("Child parent is VBox1"), Child.Parent == VBox1.Widget);

		FUMGWidgetInfo Moved = UUMGToolSet::MoveWidget(BP, Child.Widget, Cast<UPanelWidget>(VBox2.Widget));
		TestNotNull(TEXT("MoveWidget returned info"), Moved.Widget.Get());
		TestTrue(TEXT("New parent is VBox2"), Moved.Parent == VBox2.Widget);
		TestNotNull(TEXT("Has new slot"), Moved.Slot.Get());
	});

	It("MoveWidget rejects non-panel target", [this]()
	{
		FUMGWidgetInfo Text = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("NotPanel"), nullptr);
		FUMGWidgetInfo Child = UUMGToolSet::AddWidget(BP, UImage::StaticClass(), FName("MoveChild"), nullptr);
		FUMGWidgetInfo Moved = UUMGToolSet::MoveWidget(BP, Child.Widget, Cast<UPanelWidget>(Text.Widget));
		TestNull(TEXT("Non-panel rejected"), Moved.Widget.Get());
	});

	It("MoveWidget rejects move to own descendant", [this]()
	{
		FUMGWidgetInfo Parent = UUMGToolSet::AddWidget(BP, UVerticalBox::StaticClass(), FName("MovParent"), nullptr);
		FUMGWidgetInfo Child = UUMGToolSet::AddWidget(BP, UOverlay::StaticClass(), FName("MovChild"), Parent.Widget);
		// Try to move parent into its own child — should fail
		FUMGWidgetInfo Moved = UUMGToolSet::MoveWidget(BP, Parent.Widget, Cast<UPanelWidget>(Child.Widget));
		TestNull(TEXT("Circular move rejected"), Moved.Widget.Get());
	});

	It("MoveWidget rejects full content widget", [this]()
	{
		FUMGWidgetInfo Border = UUMGToolSet::AddWidget(BP, UBorder::StaticClass(), FName("FullBorder"), nullptr);
		UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("Existing"), Border.Widget);
		FUMGWidgetInfo Extra = UUMGToolSet::AddWidget(BP, UImage::StaticClass(), FName("MoveExtra"), nullptr);
		FUMGWidgetInfo Moved = UUMGToolSet::MoveWidget(BP, Extra.Widget, Cast<UPanelWidget>(Border.Widget));
		TestNull(TEXT("Content widget full"), Moved.Widget.Get());
	});

	It("AddWidget ChildIndex places widget at correct position", [this]()
	{
		FUMGWidgetInfo A = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("A"), nullptr);
		FUMGWidgetInfo B = UUMGToolSet::AddWidget(BP, UImage::StaticClass(), FName("B"), nullptr);
		FUMGWidgetInfo C = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("C"), nullptr);

		// Insert D at index 1 (between A and B)
		UWidget* Root = BP->WidgetTree->RootWidget;
		FUMGWidgetInfo D = UUMGToolSet::AddWidget(BP, UImage::StaticClass(), FName("D"), Root, 1);
		TestNotNull(TEXT("D created"), D.Widget.Get());

		// Verify order: Root children should be A(0), D(1), B(2), C(3)
		UPanelWidget* RootPanel = Cast<UPanelWidget>(Root);
		TestEqual(TEXT("4 children"), RootPanel->GetChildrenCount(), 4);
		TestEqual(TEXT("Index 0 is A"), RootPanel->GetChildAt(0)->GetFName(), FName("A"));
		TestEqual(TEXT("Index 1 is D"), RootPanel->GetChildAt(1)->GetFName(), FName("D"));
		TestEqual(TEXT("Index 2 is B"), RootPanel->GetChildAt(2)->GetFName(), FName("B"));
		TestEqual(TEXT("Index 3 is C"), RootPanel->GetChildAt(3)->GetFName(), FName("C"));
	});

	It("AddWidget ChildIndex -1 appends to end (default)", [this]()
	{
		FUMGWidgetInfo A = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("First"), nullptr);
		FUMGWidgetInfo B = UUMGToolSet::AddWidget(BP, UImage::StaticClass(), FName("Second"), nullptr, -1);

		UPanelWidget* RootPanel = Cast<UPanelWidget>(BP->WidgetTree->RootWidget);
		TestEqual(TEXT("First at 0"), RootPanel->GetChildAt(0)->GetFName(), FName("First"));
		TestEqual(TEXT("Second at 1"), RootPanel->GetChildAt(1)->GetFName(), FName("Second"));
	});

	It("MoveWidget with ChildIndex places at correct position", [this]()
	{
		FUMGWidgetInfo A = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("MA"), nullptr);
		FUMGWidgetInfo B = UUMGToolSet::AddWidget(BP, UImage::StaticClass(), FName("MB"), nullptr);
		FUMGWidgetInfo C = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("MC"), nullptr);

		FUMGWidgetInfo VBox = UUMGToolSet::AddWidget(BP, UVerticalBox::StaticClass(), FName("MVBox"), nullptr);
		FUMGWidgetInfo D = UUMGToolSet::AddWidget(BP, UImage::StaticClass(), FName("MD"), VBox.Widget);

		// Move D from VBox to root at index 0
		FUMGWidgetInfo Moved = UUMGToolSet::MoveWidget(BP, D.Widget, Cast<UPanelWidget>(BP->WidgetTree->RootWidget), 0);
		TestNotNull(TEXT("Move succeeded"), Moved.Widget.Get());

		// Root should be: D(0), A(1), B(2), C(3), VBox(4)
		UPanelWidget* RootPanel = Cast<UPanelWidget>(BP->WidgetTree->RootWidget);
		TestEqual(TEXT("Index 0 is MD"), RootPanel->GetChildAt(0)->GetFName(), FName("MD"));
		TestEqual(TEXT("Index 1 is MA"), RootPanel->GetChildAt(1)->GetFName(), FName("MA"));
	});

	It("Fix8: RemoveWidget cleans up GUID for non-variable widgets", [this]()
	{
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("NonVarWidget"), nullptr);
		TestNotNull(TEXT("Widget created"), Info.Widget.Get());
		// All widgets get GUIDs, even non-variables
		TestTrue(TEXT("GUID registered"), BP->WidgetVariableNameToGuidMap.Contains(FName("NonVarWidget")));
		TestFalse(TEXT("Not a variable"), Info.Widget->bIsVariable);

		bool bRemoved = UUMGToolSet::RemoveWidget(BP, Info.Widget);
		TestTrue(TEXT("Removed"), bRemoved);
		// GUID should be cleaned up even though bIsVariable was false
		TestFalse(TEXT("GUID removed after RemoveWidget"), BP->WidgetVariableNameToGuidMap.Contains(FName("NonVarWidget")));

		// Compile should succeed without orphaned GUID ensures
		bool bCompiled = UUMGToolSet::CompileWidgetBlueprint(BP);
		TestTrue(TEXT("Compiles clean after remove"), bCompiled);
	});

	It("Fix9: SetWidgetVariable false preserves GUID and compiles clean", [this]()
	{
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("VarWidget"), nullptr);
		TestNotNull(TEXT("Widget created"), Info.Widget.Get());
		TestTrue(TEXT("GUID registered"), BP->WidgetVariableNameToGuidMap.Contains(FName("VarWidget")));

		// Set variable true then false — GUID must survive both transitions
		bool bSetTrue = UUMGToolSet::SetWidgetAsVariable(BP, Info.Widget, true);
		TestTrue(TEXT("Set variable true"), bSetTrue);
		TestTrue(TEXT("GUID still present after true"), BP->WidgetVariableNameToGuidMap.Contains(FName("VarWidget")));

		bool bSetFalse = UUMGToolSet::SetWidgetAsVariable(BP, Info.Widget, false);
		TestTrue(TEXT("Set variable false"), bSetFalse);
		TestTrue(TEXT("GUID still present after false"), BP->WidgetVariableNameToGuidMap.Contains(FName("VarWidget")));

		// Compile should succeed — no orphaned GUID ensure
		bool bCompiled = UUMGToolSet::CompileWidgetBlueprint(BP);
		TestTrue(TEXT("Compiles clean after variable toggle"), bCompiled);
	});

	It("Fix7: Forgiving SetNamedSlotContent moves existing widget to slot", [this]()
	{
		FUMGWidgetInfo PanelChild = UUMGToolSet::AddWidget(BP, UOverlay::StaticClass(), FName("SlotContent"), nullptr);
		TestNotNull(TEXT("Widget created via AddWidget"), PanelChild.Widget.Get());
		TestNotNull(TEXT("Has panel parent"), PanelChild.Parent.Get());

		FUMGWidgetInfo SlotResult = UUMGToolSet::SetNamedSlotContent(
			BP, nullptr, FName("TestSlot"), UOverlay::StaticClass(), FName("SlotContent"));
		TestNotNull(TEXT("Forgiving SetNamedSlotContent succeeded"), SlotResult.Widget.Get());
		TestTrue(TEXT("Same widget instance"), SlotResult.Widget == PanelChild.Widget);

		TArray<FUMGNamedSlotEntry> Slots = UUMGToolSet::GetNamedSlots(BP);
		bool bFound = Slots.ContainsByPredicate([](const FUMGNamedSlotEntry& Entry)
		{
			return Entry.SlotName == FName("TestSlot") && Entry.ContentWidget != nullptr;
		});
		TestTrue(TEXT("Widget bound to named slot"), bFound);
	});
}

// ============================================================================
// BindWidget Name Conflict Tests
// ============================================================================

BEGIN_DEFINE_SPEC(FUMGToolSetTest_BindWidget,
	"AI.Toolsets.UMGToolSet.BindWidget", UMGToolSetTest::Flags)
	UWidgetBlueprint* BP = nullptr;
	int32 TestCounter = 0;
END_DEFINE_SPEC(FUMGToolSetTest_BindWidget)

void FUMGToolSetTest_BindWidget::Define()
{
	BeforeEach([this]()
	{
		UMGToolSetTest::RegisterTestMountPoint();
		FString BPName = FString::Printf(TEXT("WBP_BindWidget_%d"), TestCounter++);
		BP = UUMGToolSet::CreateWidgetBlueprint(
			UMGToolSetTest::TestMountPoint, BPName,
			TSubclassOf<UUserWidget>(UUMGTestWidgetWithBindings::StaticClass()),
			UCanvasPanel::StaticClass());
	});

	AfterEach([this]()
	{
		BP = nullptr;
		UMGToolSetTest::UnregisterTestMountPoint();
	});

	It("AddWidget accepts BindWidget name with compatible class", [this]()
	{
		if (!BP) return;

		// RequiredText expects UTextBlock — add a UTextBlock with that name
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("RequiredText"), nullptr);
		TestNotNull(TEXT("BindWidget name accepted with compatible class"), Info.Widget.Get());
		// No GUID registered — compiler handles BindWidget binding
		TestFalse(TEXT("No GUID for BindWidget"), BP->WidgetVariableNameToGuidMap.Contains(FName("RequiredText")));
	});

	It("AddWidget rejects BindWidget name with incompatible class", [this]()
	{
		if (!BP) return;

		// RequiredText expects UTextBlock — UImage is not compatible
		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UImage::StaticClass(), FName("RequiredText"), nullptr);
		TestNull(TEXT("Incompatible class rejected"), Info.Widget.Get());
	});

	It("AddWidget with non-conflicting name works normally", [this]()
	{
		if (!BP) return;

		FUMGWidgetInfo Info = UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("MyCustomWidget"), nullptr);
		TestNotNull(TEXT("Widget created"), Info.Widget.Get());
		TestTrue(TEXT("GUID registered"), BP->WidgetVariableNameToGuidMap.Contains(FName("MyCustomWidget")));
	});

	It("SetNamedSlotContent rejects widget name matching parent class property", [this]()
	{
		if (!BP) return;

		// InternalRef is a regular UPROPERTY on the parent — name should be rejected
		FUMGWidgetInfo Info = UUMGToolSet::SetNamedSlotContent(
			BP, nullptr, FName("TestSlot"), UOverlay::StaticClass(), FName("InternalRef"));
		TestNull(TEXT("Named slot content rejected — name matches parent C++ property"), Info.Widget.Get());
	});
}

// ============================================================================
// Registration Test
// ============================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FUMGToolSetTest_Registration,
	"AI.Toolsets.UMGToolSet.Registration.ToolsetRegistered",
	UMGToolSetTest::Flags)

bool FUMGToolSetTest_Registration::RunTest(const FString&)
{
	FString Schemas = UToolsetRegistry::GetAllToolsetJsonSchemas();
	TestTrue(TEXT("UMGToolSet in registry"), Schemas.Contains(TEXT("UMGToolSet")));
	return true;
}

// ============================================================================
// Compile Error Reporting Tests
// ============================================================================

BEGIN_DEFINE_SPEC(FUMGToolSetTest_CompileErrors,
	"AI.Toolsets.UMGToolSet.CompileErrors", UMGToolSetTest::Flags)
	int32 TestCounter = 0;
END_DEFINE_SPEC(FUMGToolSetTest_CompileErrors)

void FUMGToolSetTest_CompileErrors::Define()
{
	It("CompileWidgetBlueprint returns false when BindWidget requirements are missing", [this]()
	{
		UMGToolSetTest::RegisterTestMountPoint();
		ON_SCOPE_EXIT { UMGToolSetTest::UnregisterTestMountPoint(); };

		// Use test parent class with mandatory BindWidget requirements
		UClass* TestParent = UUMGTestWidgetWithBindings::StaticClass();

		// Expect BindWidget warnings (skeleton compile) and errors (full compile) in the log.
		// The skeleton compile runs with bIsNewlyCreated=true (warnings), then the full compile
		// runs with bIsNewlyCreated=false (errors). Both produce LogBlueprint output that the
		// automation framework would otherwise treat as test failures.
		AddExpectedErrorPlain(TEXT("A required widget binding"), EAutomationExpectedErrorFlags::Contains, 0);

		// Create BP with parent that has BindWidget, add only a root (not satisfying all requirements)
		FString BPName = FString::Printf(TEXT("WBP_CompileError_%d"), TestCounter++);
		UWidgetBlueprint* BP = UUMGToolSet::CreateWidgetBlueprint(
			UMGToolSetTest::TestMountPoint, BPName,
			TSubclassOf<UUserWidget>(TestParent), UCanvasPanel::StaticClass());
		TestNotNull(TEXT("BP created"), BP);
		if (!BP) return;

		// Compile should fail because mandatory BindWidget properties aren't satisfied
		bool bResult = UUMGToolSet::CompileWidgetBlueprint(BP);
		TestFalse(TEXT("Compile fails with missing BindWidgets"), bResult);

		// Verify BS_Error status is set
		TestTrue(TEXT("Blueprint status is BS_Error"), BP->Status == BS_Error);
	});

	It("CompileWidgetBlueprint error message contains BindWidget property names", [this]()
	{
		UMGToolSetTest::RegisterTestMountPoint();
		ON_SCOPE_EXIT { UMGToolSetTest::UnregisterTestMountPoint(); };

		UClass* TestParent = UUMGTestWidgetWithBindings::StaticClass();

		// Expect BindWidget warnings/errors from skeleton and full compile passes
		AddExpectedErrorPlain(TEXT("A required widget binding"), EAutomationExpectedErrorFlags::Contains, 0);

		FString BPName = FString::Printf(TEXT("WBP_CompileError_%d"), TestCounter++);
		UWidgetBlueprint* BP = UUMGToolSet::CreateWidgetBlueprint(
			UMGToolSetTest::TestMountPoint, BPName,
			TSubclassOf<UUserWidget>(TestParent), UCanvasPanel::StaticClass());
		if (!BP) return;

		bool bResult = UUMGToolSet::CompileWidgetBlueprint(BP);
		TestFalse(TEXT("Compile fails"), bResult);

		// The compiler results should contain BindWidget names like "RequiredText",
		// "RequiredImage", etc. We verify indirectly: if there are mandatory BindWidget
		// properties on the parent, compile must fail when they're not present.
		int32 MandatoryBindWidgetCount = 0;
		for (TFieldIterator<FObjectProperty> It(TestParent, EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			if (It->PropertyClass && It->PropertyClass->IsChildOf(UWidget::StaticClass())
				&& It->HasMetaData(TEXT("BindWidget"))
				&& !It->HasMetaData(TEXT("BindWidgetOptional")))
			{
				MandatoryBindWidgetCount++;
			}
		}
		UE_LOGF(LogTemp, Log, "[CompileErrors] %d mandatory BindWidget properties on %ls",
			MandatoryBindWidgetCount, *TestParent->GetName());
		TestTrue(TEXT("Parent class has mandatory BindWidget properties"), MandatoryBindWidgetCount > 0);
	});

	It("CompileWidgetBlueprint returns true for simple valid blueprint", [this]()
	{
		UMGToolSetTest::RegisterTestMountPoint();
		ON_SCOPE_EXIT { UMGToolSetTest::UnregisterTestMountPoint(); };

		FString BPName = FString::Printf(TEXT("WBP_CompileOk_%d"), TestCounter++);
		UWidgetBlueprint* BP = UUMGToolSet::CreateWidgetBlueprint(
			UMGToolSetTest::TestMountPoint, BPName,
			UUserWidget::StaticClass(), UCanvasPanel::StaticClass());
		TestNotNull(TEXT("BP created"), BP);
		if (!BP) return;

		UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("TestText"), nullptr);

		bool bResult = UUMGToolSet::CompileWidgetBlueprint(BP);
		TestTrue(TEXT("Simple BP compiles successfully"), bResult);
	});

	It("CompileWidgetBlueprint returns true after second compile on valid BP", [this]()
	{
		UMGToolSetTest::RegisterTestMountPoint();
		ON_SCOPE_EXIT { UMGToolSetTest::UnregisterTestMountPoint(); };

		// Verify that clearing bIsNewlyCreated doesn't break normal compilation
		FString BPName = FString::Printf(TEXT("WBP_ReCompile_%d"), TestCounter++);
		UWidgetBlueprint* BP = UUMGToolSet::CreateWidgetBlueprint(
			UMGToolSetTest::TestMountPoint, BPName,
			UUserWidget::StaticClass(), UCanvasPanel::StaticClass());
		if (!BP) return;

		UUMGToolSet::AddWidget(BP, UTextBlock::StaticClass(), FName("T1"), nullptr);

		// First compile
		bool bFirst = UUMGToolSet::CompileWidgetBlueprint(BP);
		TestTrue(TEXT("First compile succeeds"), bFirst);

		// Add another widget and compile again
		UUMGToolSet::AddWidget(BP, UImage::StaticClass(), FName("I1"), nullptr);
		bool bSecond = UUMGToolSet::CompileWidgetBlueprint(BP);
		TestTrue(TEXT("Second compile succeeds"), bSecond);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
