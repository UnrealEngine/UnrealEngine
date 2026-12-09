// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Framework/Docking/LayoutExtender.h"
#include "HAL/IConsoleManager.h"
#include "IWorkspaceEditor.h"
#include "IWorkspaceEditorModule.h"
#include "Modules/ModuleManager.h"
#include "StateCentricViewUXTabSummoner.h"
#include "StateTreeEditorWorkspaceTabHost.h"
#include "UAFSandboxStateTreeUXStyle.h"
#include "WorkflowOrientedApp/WorkflowTabManager.h"

namespace UE::UAF::StateTreeUX
{
namespace Private
{
	bool ContainsTab(const TSharedRef<FTabManager::FLayoutNode>& Node, const FTabId& TabId)
	{
		if (const TSharedPtr<FTabManager::FStack> Stack = Node->AsStack())
		{
			return Stack->GetTabs().ContainsByPredicate([&TabId](const FTabManager::FTab& Tab) { return Tab.TabId == TabId; });
		}
		if (const TSharedPtr<FTabManager::FSplitter> Splitter = Node->AsSplitter())
		{
			for (const TSharedRef<FTabManager::FLayoutNode>& Child : Splitter->GetChildNodes())
			{
				if (ContainsTab(Child, TabId))
				{
					return true;
				}
			}
		}
		return false;
	}
}

class FEditorModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FStyle::Register();

		Workspace::IWorkspaceEditorModule& WorkspaceEditorModule = FModuleManager::LoadModuleChecked<Workspace::IWorkspaceEditorModule>("WorkspaceEditor");

		RegisterTabsHandle = WorkspaceEditorModule.OnRegisterTabsForEditor().AddLambda([this](FWorkflowAllowedTabSet& TabFactories, const TSharedRef<FTabManager>& InTabManager, TSharedPtr<Workspace::IWorkspaceEditor> InEditorPtr)
		{
			TabManagers.RemoveAll([](const TWeakPtr<FTabManager>& TabManager) { return !TabManager.IsValid(); });
			TabManagers.AddUnique(InTabManager);

			const TSharedRef<FWorkflowTabFactory> Summoners[] =
			{
				MakeShared<FStateCentricViewUXTabSummoner>(InEditorPtr),
				MakeShared<FStateGraphUXTabSummoner>(InEditorPtr),
				MakeShared<FStateTreeOutlinerUXTabSummoner>(InEditorPtr),
				MakeShared<FAnimOpsUXTabSummoner>(InEditorPtr),
			};
			for (const TSharedRef<FWorkflowTabFactory>& Summoner : Summoners)
			{
				TabFactories.RegisterFactory(Summoner);
				Summoner->RegisterTabSpawner(InTabManager, nullptr);
			}
		});

		OpenTabsCommand = MakeUnique<FAutoConsoleCommand>(TEXT("UAFSandboxStateTreeUX.OpenTabs"),
			TEXT("Opens the State Centric View, State Graph and Outliner (UX) tabs in every open UAF workspace."),
			FConsoleCommandDelegate::CreateRaw(this, &FEditorModule::OpenPrototypeTabs));

		// Opens beside the stock State Centric View so the two can be compared on the same state; the graph shares its stack
		// and the outliner sits with the stock one
		ExtendTabsHandle = WorkspaceEditorModule.OnExtendTabs().AddLambda([](FLayoutExtender& InLayoutExtender, TSharedPtr<Workspace::IWorkspaceEditor> InEditorPtr)
		{
			InLayoutExtender.ExtendLayout(FTabId(FStateCentricViewUXTabSummoner::TabId.Resolve()), ELayoutExtensionPosition::After,
				FTabManager::FTab(FTabId(FStateGraphUXTabSummoner::TabId.Resolve()), ETabState::OpenedTab));
			InLayoutExtender.ExtendLayout(FTabId(Workspace::WorkspaceTabs::TopLeftDocumentArea), ELayoutExtensionPosition::After,
				FTabManager::FTab(FTabId(FStateTreeOutlinerUXTabSummoner::TabId.Resolve()), ETabState::OpenedTab));

			InLayoutExtender.ExtendSplitter(FTabId(UE::StateTreeEditor::FWorkspaceTabHost::StateCentricViewTabId), ESplitterExtensionOrientation::ParentHorizontalSplitter,
				[](TSharedRef<FTabManager::FSplitter> InSplitter, TSharedRef<FTabManager::FLayoutNode> InSplitterChild)
				{
					// Splitter extensions also run on saved layouts, which may already hold the tab
					const FTabId TabId(FStateCentricViewUXTabSummoner::TabId.Resolve());
					if (Private::ContainsTab(InSplitter, TabId))
					{
						return;
					}

					// The tab manager gathers stacks before splitter extensions run, so the graph's ExtendLayout above never
					// sees this new stack; the graph is added here directly
					InSplitter->InsertAfter(InSplitterChild,
						FTabManager::NewStack()
						->SetHideTabWell(false)
						->AddTab(TabId, ETabState::OpenedTab)
						->AddTab(FTabId(FStateGraphUXTabSummoner::TabId.Resolve()), ETabState::OpenedTab)
						->SetForegroundTab(TabId)
						->SetSizeCoefficient(0.8f));
				});
		});
	}

	virtual void ShutdownModule() override
	{
		OpenTabsCommand.Reset();
		if (Workspace::IWorkspaceEditorModule* WorkspaceEditorModule = FModuleManager::GetModulePtr<Workspace::IWorkspaceEditorModule>("WorkspaceEditor"))
		{
			WorkspaceEditorModule->OnRegisterTabsForEditor().Remove(RegisterTabsHandle);
			WorkspaceEditorModule->OnExtendTabs().Remove(ExtendTabsHandle);
		}

		FStyle::Unregister();
	}

private:
	/** Saved layouts from before a tab existed never show it; this opens all three in every open workspace. */
	void OpenPrototypeTabs()
	{
		for (const TWeakPtr<FTabManager>& WeakTabManager : TabManagers)
		{
			if (const TSharedPtr<FTabManager> TabManager = WeakTabManager.Pin())
			{
				TabManager->TryInvokeTab(FTabId(FStateCentricViewUXTabSummoner::TabId.Resolve()));
				TabManager->TryInvokeTab(FTabId(FStateGraphUXTabSummoner::TabId.Resolve()));
				TabManager->TryInvokeTab(FTabId(FStateTreeOutlinerUXTabSummoner::TabId.Resolve()));
			}
		}
	}

	TArray<TWeakPtr<FTabManager>> TabManagers;
	TUniquePtr<FAutoConsoleCommand> OpenTabsCommand;
	FDelegateHandle RegisterTabsHandle;
	FDelegateHandle ExtendTabsHandle;
};
}

IMPLEMENT_MODULE(UE::UAF::StateTreeUX::FEditorModule, UAFSandboxStateTreeUXEditor)
