// Copyright Epic Games, Inc. All Rights Reserved.

#include "BrowserFeature.h"

#include "Framework/Docking/TabManager.h"
#include "SandboxedEditingStyle.h"
#include "ViewModels/List/SandboxListViewModel.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SSandboxedEditingRoot.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "Framework/Application/SlateApplication.h"
#include "ViewModels/SandboxControlsViewModel.h"

#define LOCTEXT_NAMESPACE "FBrowserFeature"

namespace UE::SandboxedEditing
{
namespace BrowserDetail
{
const FLazyName SandboxedEditingTabName(TEXT("SandboxedEditingTab"));

static TMap<FName, TSharedRef<ISandboxColumnBehavior>> TransformToBehaviours(const TMap<FName, FSandboxColumnInfo>& InColumns)
{
	TMap<FName, TSharedRef<ISandboxColumnBehavior>> Result;
	Algo::Transform(InColumns, Result, [](const TPair<FName, FSandboxColumnInfo>& Pair)
	{
		return TPair<FName, TSharedRef<ISandboxColumnBehavior>>{ Pair.Key, Pair.Value.Behavior };
	});
	return Result;
}

static TMap<FName, TSharedRef<ISandboxWidgetFactory>> TransformToWidgetFactories(const TMap<FName, FSandboxColumnInfo>& InColumns)
{
	TMap<FName, TSharedRef<ISandboxWidgetFactory>> Result;
	Algo::Transform(InColumns, Result, [](const TPair<FName, FSandboxColumnInfo>& Pair)
	{
		return TPair<FName, TSharedRef<ISandboxWidgetFactory>>{ Pair.Key, Pair.Value.WidgetFactory };
	});
	return Result;
}
}
	
FBrowserFeature::FBrowserFeature(
	const TSharedRef<FSandboxSystemModel>& InSandboxModel, 
	const TSharedRef<FileSandboxUI::IExternalSandboxActiveViewModel>& InExternalSandboxViewModel
	)
	: SandboxModel(InSandboxModel)
	, BrowserColumns(MakeBuiltInColumns())
	, ViewModels(BrowserDetail::TransformToBehaviours(BrowserColumns), SandboxModel, InExternalSandboxViewModel)
	, CommandBindings(MakeShared<FBrowserCommandBindings>(ViewModels))
	, LeaveWithDirtyPackagesView(ViewModels.LeaveViewModel)
{
	RegisterTabSpawner();
}

FBrowserFeature::~FBrowserFeature()
{
	UnregisterTabSpawner();
}

void FBrowserFeature::SummonUI() const
{
	FGlobalTabmanager::Get()->TryInvokeTab(BrowserDetail::SandboxedEditingTabName.Resolve());
}

void FBrowserFeature::RegisterTabSpawner()
{
	FTabSpawnerEntry& BrowserSpawnerEntry = FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		BrowserDetail::SandboxedEditingTabName, FOnSpawnTab::CreateRaw(this, &FBrowserFeature::SpawnBrowserTab)
		);
	
	BrowserSpawnerEntry
	.SetIcon(FSlateIcon(FSandboxedEditingStyle::Get().GetStyleSetName(), TEXT("SandboxedEditing.Browser.Icon")))
	.SetDisplayName(LOCTEXT("BrowserTabTitle", "Sandboxes"))
	.SetTooltipText(LOCTEXT("BrowserTooltipText", "Open the Sandbox browser"))
	.SetMenuType(ETabSpawnerMenuType::Enabled);
	
	BrowserSpawnerEntry.SetGroup(WorkspaceMenu::GetMenuStructure().GetLevelEditorCategory());
}

void FBrowserFeature::UnregisterTabSpawner()
{
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(BrowserDetail::SandboxedEditingTabName);
}

TSharedRef<SDockTab> FBrowserFeature::SpawnBrowserTab(const FSpawnTabArgs& InArgs)
{
	return SNew(SDockTab)
		.TabRole(NomadTab)
		[
			SNew(SSandboxedEditingRoot, ViewModels)
			.CommandList(CommandBindings->GetCommandList())
			.ColumnFactories(BrowserDetail::TransformToWidgetFactories(BrowserColumns))
		];
}
}

#undef LOCTEXT_NAMESPACE