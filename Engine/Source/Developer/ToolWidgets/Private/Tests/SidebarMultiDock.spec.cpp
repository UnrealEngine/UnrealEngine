// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Misc/AutomationTest.h"
#include "Sidebar/SidebarButtonMenuContext.h"
#include "Sidebar/SidebarDrawerConfig.h"
#include "Sidebar/SSidebar.h"
#include "Sidebar/SSidebarContainer.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "ToolMenus.h"

namespace UE::ToolWidgets::Sidebar::Private
{
	// Widgets of the sidebar, found by type, breadth first
	TArray<TSharedRef<SWidget>> FindWidgetsOfType(const TSharedRef<SWidget>& Root, FName Type)
	{
		TArray<TSharedRef<SWidget>> Found;
		TArray<TSharedRef<SWidget>> Queue = { Root };
		for (int32 Index = 0; Index < Queue.Num(); ++Index)
		{
			const TSharedRef<SWidget> Widget = Queue[Index];
			if (Widget->GetType() == Type)
			{
				Found.Add(Widget);
			}
			FChildren* Children = Widget->GetChildren();
			for (int32 ChildIndex = 0; Children && ChildIndex < Children->Num(); ++ChildIndex)
			{
				Queue.Add(Children->GetChildAt(ChildIndex));
			}
		}
		return Found;
	}

	TArray<TSharedRef<SWidget>> GetSplitterChildren(const TSharedRef<SWidget>& Splitter)
	{
		TArray<TSharedRef<SWidget>> Result;
		FChildren* Children = Splitter->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			Result.Add(Children->GetChildAt(Index));
		}
		return Result;
	}
}

BEGIN_DEFINE_SPEC(FSidebarMultiDockSpec, "Editor.ToolWidgets.Sidebar.MultiDock", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TSharedPtr<SSidebarContainer> Container;
	TSharedPtr<SSidebar> Sidebar;
	TSharedPtr<SWidget> MainContent;
	TMap<FName, TSharedRef<SWidget>> DrawerContents;

	void MakeSidebar(ESidebarTabLocation TabLocation, bool bAllowMultipleDocked);
	void RegisterDrawer(FName DrawerId, float SortOrder, bool bDocked = false, float DockedFill = 0.f);
	// The splitter of the docked drawers and the main content, or null when no drawer is docked
	TSharedPtr<SWidget> FindMainSplitter() const;
	// The contents of the slot of a docked side: the drawer itself, or the drawers of its splitter
	TArray<TSharedRef<SWidget>> GetDockedContents(const TSharedRef<SWidget>& Slot) const;
END_DEFINE_SPEC(FSidebarMultiDockSpec)

void FSidebarMultiDockSpec::MakeSidebar(ESidebarTabLocation TabLocation, bool bAllowMultipleDocked)
{
	Container = SNew(SSidebarContainer);
	MainContent = SNew(SBox);
	Sidebar = SNew(SSidebar, Container.ToSharedRef())
		.TabLocation(TabLocation)
		.InitialDrawerSize(0.2f)
		.DisablePin(true)
		.AllowMultipleDocked(bAllowMultipleDocked)
		.OnGetContent(FOnGetContent::CreateLambda([this]()
		{
			return MainContent.ToSharedRef();
		}));
	Container->RebuildSidebar(Sidebar.ToSharedRef(), FSidebarState());
}

void FSidebarMultiDockSpec::RegisterDrawer(FName DrawerId, float SortOrder, bool bDocked, float DockedFill)
{
	const TSharedRef<SWidget> Content = SNew(SBox);
	DrawerContents.Add(DrawerId, Content);

	FSidebarDrawerConfig Config;
	Config.UniqueId = DrawerId;
	Config.SortOrder = SortOrder;
	Config.ButtonText = FText::FromName(DrawerId);
	Config.OverrideContentWidget = Content;
	Config.InitialState = FSidebarDrawerState(DrawerId);
	Config.InitialState.bIsDocked = bDocked;
	Config.InitialState.DockedFill = DockedFill;
	Sidebar->RegisterDrawer(MoveTemp(Config));
}

TSharedPtr<SWidget> FSidebarMultiDockSpec::FindMainSplitter() const
{
	const TArray<TSharedRef<SWidget>> Splitters = UE::ToolWidgets::Sidebar::Private::FindWidgetsOfType(Container.ToSharedRef(), TEXT("SSplitter"));
	return Splitters.IsEmpty() ? TSharedPtr<SWidget>() : Splitters[0].ToSharedPtr();
}

TArray<TSharedRef<SWidget>> FSidebarMultiDockSpec::GetDockedContents(const TSharedRef<SWidget>& Slot) const
{
	if (Slot->GetType() == TEXT("SSplitter"))
	{
		return UE::ToolWidgets::Sidebar::Private::GetSplitterChildren(Slot);
	}
	return { Slot };
}

void FSidebarMultiDockSpec::Define()
{
	using namespace UE::ToolWidgets::Sidebar::Private;

	AfterEach([this]()
	{
		Sidebar.Reset();
		Container.Reset();
		MainContent.Reset();
		DrawerContents.Reset();
	});

	Describe("AllowMultipleDocked", [this]()
	{
		It("docks two drawers side by side, in tab order", [this]()
		{
			MakeSidebar(ESidebarTabLocation::Left, /*bAllowMultipleDocked*/ true);
			RegisterDrawer("A", 0.f);
			RegisterDrawer("B", 1.f);
			Sidebar->SetDrawerDocked("B", true);
			Sidebar->SetDrawerDocked("A", true);

			TestTrue("A is docked", Sidebar->IsDrawerDocked("A"));
			TestTrue("B is docked", Sidebar->IsDrawerDocked("B"));

			const TSharedPtr<SWidget> MainSplitter = FindMainSplitter();
			if (!TestTrue("A splitter holds the docked drawers", MainSplitter.IsValid()))
			{
				return;
			}
			const TArray<TSharedRef<SWidget>> Slots = GetSplitterChildren(MainSplitter.ToSharedRef());
			if (!TestEqual("Slots of the docked side and the content", Slots.Num(), 2))
			{
				return;
			}
			TestTrue("The content is after the docked side", Slots[1] == MainContent.ToSharedRef());
			const TArray<TSharedRef<SWidget>> Docked = GetDockedContents(Slots[0]);
			if (TestEqual("Docked drawers", Docked.Num(), 2))
			{
				TestTrue("A is first", Docked[0] == DrawerContents["A"]);
				TestTrue("B is second", Docked[1] == DrawerContents["B"]);
			}
		});

		It("undocks one drawer and keeps the other", [this]()
		{
			MakeSidebar(ESidebarTabLocation::Left, /*bAllowMultipleDocked*/ true);
			RegisterDrawer("A", 0.f, /*bDocked*/ true);
			RegisterDrawer("B", 1.f, /*bDocked*/ true);
			Sidebar->SetDrawerDocked("A", false);

			TestFalse("A is undocked", Sidebar->IsDrawerDocked("A"));
			TestTrue("B stays docked", Sidebar->IsDrawerDocked("B"));
			const TSharedPtr<SWidget> MainSplitter = FindMainSplitter();
			if (TestTrue("The splitter remains", MainSplitter.IsValid()))
			{
				const TArray<TSharedRef<SWidget>> Slots = GetSplitterChildren(MainSplitter.ToSharedRef());
				TestTrue("B is the only docked drawer", Slots.Num() == 2 && Slots[0] == DrawerContents["B"]);
			}
		});

		It("docks the drawers of a tab well on the right from the edge inward", [this]()
		{
			MakeSidebar(ESidebarTabLocation::Right, /*bAllowMultipleDocked*/ true);
			RegisterDrawer("A", 0.f, /*bDocked*/ true);
			RegisterDrawer("B", 1.f, /*bDocked*/ true);

			const TSharedPtr<SWidget> MainSplitter = FindMainSplitter();
			if (!TestTrue("A splitter holds the docked drawers", MainSplitter.IsValid()))
			{
				return;
			}
			const TArray<TSharedRef<SWidget>> Slots = GetSplitterChildren(MainSplitter.ToSharedRef());
			if (!TestEqual("Slots of the content and the docked side", Slots.Num(), 2))
			{
				return;
			}
			TestTrue("The content is before the docked side", Slots[0] == MainContent.ToSharedRef());
			const TArray<TSharedRef<SWidget>> Docked = GetDockedContents(Slots[1]);
			TestTrue("B, then A at the edge", Docked.Num() == 2 && Docked[0] == DrawerContents["B"] && Docked[1] == DrawerContents["A"]);
		});

		It("stacks the docked drawers of a tab well on the top", [this]()
		{
			MakeSidebar(ESidebarTabLocation::Top, /*bAllowMultipleDocked*/ true);
			RegisterDrawer("A", 0.f, /*bDocked*/ true);
			RegisterDrawer("B", 1.f, /*bDocked*/ true);

			const TSharedPtr<SWidget> MainSplitter = FindMainSplitter();
			if (!TestTrue("A splitter holds the docked drawers", MainSplitter.IsValid()))
			{
				return;
			}
			const TArray<TSharedRef<SWidget>> Slots = GetSplitterChildren(MainSplitter.ToSharedRef());
			if (!TestEqual("Slots of the docked side and the content", Slots.Num(), 2))
			{
				return;
			}
			TestTrue("The content is below the docked side", Slots[1] == MainContent.ToSharedRef());
			TestTrue("The docked side is a splitter", Slots[0]->GetType() == TEXT("SSplitter"));
			if (Slots[0]->GetType() == TEXT("SSplitter"))
			{
				TestEqual("The docked drawers stack", StaticCastSharedRef<SSplitter>(Slots[0])->GetOrientation(), Orient_Vertical);
				const TArray<TSharedRef<SWidget>> Docked = GetDockedContents(Slots[0]);
				TestTrue("A at the edge, then B", Docked.Num() == 2 && Docked[0] == DrawerContents["A"] && Docked[1] == DrawerContents["B"]);
			}
		});

		It("restores and saves the share of each docked drawer", [this]()
		{
			MakeSidebar(ESidebarTabLocation::Left, /*bAllowMultipleDocked*/ true);
			RegisterDrawer("A", 0.f, /*bDocked*/ true, /*DockedFill*/ 3.f);
			RegisterDrawer("B", 1.f, /*bDocked*/ true);

			const TSharedPtr<SWidget> MainSplitter = FindMainSplitter();
			if (!TestTrue("A splitter holds the docked drawers", MainSplitter.IsValid()))
			{
				return;
			}
			const TArray<TSharedRef<SWidget>> Slots = GetSplitterChildren(MainSplitter.ToSharedRef());
			if (!TestTrue("The docked side is a splitter", Slots.Num() == 2 && Slots[0]->GetType() == TEXT("SSplitter")))
			{
				return;
			}
			SSplitter& Docked = StaticCastSharedRef<SSplitter>(Slots[0]).Get();
			// The shares are bound attributes, which Slate updates on its prepass
			Container->SlatePrepass(1.f);
			TestEqual("The saved share of A", Docked.SlotAt(0).GetSizeValue(), 3.f);
			TestEqual("An equal share for B, which has none", Docked.SlotAt(1).GetSizeValue(), 1.f);

			Docked.SlotAt(1).OnSlotResized().ExecuteIfBound(0.5f);
			FSidebarState State = Sidebar->GetState();
			const FSidebarDrawerState* BState = State.FindDrawerState(FSidebarDrawerState("B"));
			TestTrue("The new share of B is in the sidebar state", BState && BState->DockedFill == 0.5f);
		});

		It("undocks only the drawer next to the content when the docked side is dragged closed", [this]()
		{
			MakeSidebar(ESidebarTabLocation::Left, /*bAllowMultipleDocked*/ true);
			RegisterDrawer("A", 0.f, /*bDocked*/ true);
			RegisterDrawer("B", 1.f, /*bDocked*/ true);

			const TSharedPtr<SWidget> MainSplitter = FindMainSplitter();
			if (!TestTrue("A splitter holds the docked drawers", MainSplitter.IsValid()))
			{
				return;
			}
			// A drag below the threshold of the auto dock, as the splitter reports it on each move
			SSplitter::FSlot& DockedSlot = StaticCastSharedPtr<SSplitter>(MainSplitter)->SlotAt(0);
			DockedSlot.OnSlotResized().ExecuteIfBound(0.01f);
			DockedSlot.OnSlotResized().ExecuteIfBound(0.01f);
			TestTrue("A, at the edge, stays docked", Sidebar->IsDrawerDocked("A"));
			TestFalse("B, next to the content, undocks", Sidebar->IsDrawerDocked("B"));
		});
	});

	Describe("MinDrawerSize", [this]()
	{
		It("keeps the docked side at the minimum size of the sidebar", [this]()
		{
			Container = SNew(SSidebarContainer);
			MainContent = SNew(SBox);
			Sidebar = SNew(SSidebar, Container.ToSharedRef())
				.TabLocation(ESidebarTabLocation::Right)
				.InitialDrawerSize(0.2f)
				.MinDrawerSize(250.f)
				.OnGetContent(FOnGetContent::CreateLambda([this]()
				{
					return MainContent.ToSharedRef();
				}));
			Container->RebuildSidebar(Sidebar.ToSharedRef(), FSidebarState());
			RegisterDrawer("A", 0.f, /*bDocked*/ true);

			const TSharedPtr<SWidget> MainSplitter = FindMainSplitter();
			if (!TestTrue("A splitter holds the docked drawer", MainSplitter.IsValid()))
			{
				return;
			}
			// The minimum is a bound attribute, which Slate updates on its prepass. The content is first, the docked drawer second
			Container->SlatePrepass(1.f);
			TestEqual("The docked side has the minimum of the sidebar", StaticCastSharedPtr<SSplitter>(MainSplitter)->SlotAt(1).GetMinSize(), 250.f);
		});
	});

	Describe("Lifetime and menu", [this]()
	{
		It("destroys the content of its drawers with the sidebar", [this]()
		{
			MakeSidebar(ESidebarTabLocation::Left, /*bAllowMultipleDocked*/ true);
			RegisterDrawer("A", 0.f, /*bDocked*/ true);
			RegisterDrawer("B", 1.f);
			const TWeakPtr<SWidget> WeakDockedContent = DrawerContents.FindChecked("A");
			const TWeakPtr<SWidget> WeakContent = DrawerContents.FindChecked("B");
			const TWeakPtr<SSidebar> WeakSidebar = Sidebar;
			Sidebar.Reset();
			Container.Reset();
			DrawerContents.Reset();
			TestFalse("The sidebar is destroyed", WeakSidebar.IsValid());
			TestFalse("The content of the docked drawer is destroyed", WeakDockedContent.IsValid());
			TestFalse("The content of the other drawer is destroyed", WeakContent.IsValid());
		});

		It("builds the entries of the tab menu for the sidebar of the clicked tab", [this]()
		{
			// The first sidebar opens the shared menu first, then goes away
			MakeSidebar(ESidebarTabLocation::Left, /*bAllowMultipleDocked*/ true);
			RegisterDrawer("A", 0.f);
			Sidebar->OnGetTabDrawerContextMenuWidget(Sidebar->FindDrawer("A"));
			Sidebar.Reset();
			Container.Reset();
			DrawerContents.Reset();

			const TSharedRef<SSidebarContainer> OtherContainer = SNew(SSidebarContainer);
			const TSharedRef<SSidebar> OtherSidebar = SNew(SSidebar, OtherContainer)
				.TabLocation(ESidebarTabLocation::Right)
				.InitialDrawerSize(0.2f)
				.DisablePin(true)
				.OnGetContent(FOnGetContent::CreateLambda([]()
				{
					return SNew(SBox);
				}));
			OtherContainer->RebuildSidebar(OtherSidebar, FSidebarState());
			FSidebarDrawerConfig Config;
			Config.UniqueId = "B";
			Config.ButtonText = INVTEXT("B");
			Config.OverrideContentWidget = SNew(SBox);
			OtherSidebar->RegisterDrawer(MoveTemp(Config));

			// The menu which the tab of B opens
			USidebarButtonMenuContext* const Context = NewObject<USidebarButtonMenuContext>();
			Context->Init(OtherSidebar, OtherSidebar->FindDrawer("B"));
			UToolMenu* const Menu = UToolMenus::Get()->GenerateMenu(TEXT("SidebarTabMenu"), FToolMenuContext(nullptr, nullptr, Context));
			FToolMenuSection* const Section = Menu ? Menu->FindSection(TEXT("Options")) : nullptr;
			TestTrue("The menu of the second sidebar has its Dock entry", Section && Section->FindEntry(TEXT("Dock")) != nullptr);
		});
	});

	Describe("Default sidebar", [this]()
	{
		It("keeps one docked drawer at a time", [this]()
		{
			MakeSidebar(ESidebarTabLocation::Left, /*bAllowMultipleDocked*/ false);
			RegisterDrawer("A", 0.f, /*bDocked*/ true);
			RegisterDrawer("B", 1.f);
			Sidebar->SetDrawerDocked("B", true);

			TestFalse("A is undocked", Sidebar->IsDrawerDocked("A"));
			TestTrue("B is docked", Sidebar->IsDrawerDocked("B"));
		});

		It("shows the tab well for drawers with only an OverrideContentWidget", [this]()
		{
			MakeSidebar(ESidebarTabLocation::Left, /*bAllowMultipleDocked*/ false);
			FChildren* Children = Sidebar->GetChildren();
			if (!TestTrue("The sidebar has its tab well", Children && Children->Num() == 1))
			{
				return;
			}
			// The visibility is a bound attribute, which Slate updates on its next frame
			const TSharedRef<SWidget> TabWell = Children->GetChildAt(0);
			TabWell->UpdateAllAttributes();
			TestEqual("Hidden with no drawer", TabWell->GetVisibility(), EVisibility::Collapsed);
			RegisterDrawer("A", 0.f);
			TabWell->UpdateAllAttributes();
			TestEqual("Shown with a drawer which has no sections", TabWell->GetVisibility(), EVisibility::Visible);
		});
	});
}

#endif // WITH_TESTS
