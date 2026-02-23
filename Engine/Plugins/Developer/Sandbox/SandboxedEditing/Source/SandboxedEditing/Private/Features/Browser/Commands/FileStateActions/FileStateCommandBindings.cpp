// Copyright Epic Games, Inc. All Rights Reserved.

#include "FileStateCommandBindings.h"

#include "FileStateCommands.h"
#include "Features/Browser/Commands/BrowserCommands.h"
#include "Features/Browser/ViewModels/FileState/FileStateItem.h"
#include "Features/Browser/Views/Menu/FileStateMenuUtils.h"
#include "Features/Browser/Widgets/Shared/FileState/SFileStateListView.h"
#include "Framework/Models/SandboxSystemModel.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"

namespace UE::SandboxedEditing
{
namespace CommonMenuDetail
{
static TArray<FString> TransformSelectedItems(TSharedPtr<SFileStateListView> InListView)
{
	const TArray<TSharedPtr<FFileStateItem>> SelectedItems = InListView->GetSelectedFiles();
	TArray<FString> NonSandboxFiles;
	Algo::Transform(SelectedItems, NonSandboxFiles, [](const TSharedPtr<FFileStateItem>& InItem)
	{
		return InItem->NonSandboxFile;
	});
	return NonSandboxFiles;
}
}

FFileStateCommandBindings::FFileStateCommandBindings(TAttribute<TOptional<FString>> InSelectedSandboxRootAttr, TAttribute<TArray<FString>> InSelectedFilePathsAttr)
	: SelectedSandboxRootAttr(MoveTemp(InSelectedSandboxRootAttr))
	, SelectedFilePathsAttr(MoveTemp(InSelectedFilePathsAttr))
{
	BindCommands();
}

void FFileStateCommandBindings::AppendMenu(FMenuBuilder& InMenuBuilder)
{
	InMenuBuilder.PushCommandList(CommandList);
	FileStateMenu::AppendMenu(InMenuBuilder);
	InMenuBuilder.PopCommandList();
}

void FFileStateCommandBindings::BindCommands()
{
	FFileStateCommands Commands = FFileStateCommands::Get();
	
	CommandList->MapAction(
		Commands.ShowRootInExplorer, FExecuteAction::CreateRaw(this, &FFileStateCommandBindings::HandleShowRootInExplorer)
		);
	CommandList->MapAction(
		Commands.ShowFileInExplorer, 
		FExecuteAction::CreateRaw(this, &FFileStateCommandBindings::HandleShowFileInExplorer),
		FCanExecuteAction::CreateRaw(this, &FFileStateCommandBindings::CanShowFileInExplorer)
		);
}

void FFileStateCommandBindings::HandleShowRootInExplorer() const
{
	if (const TOptional<FString> SandboxRoot = SelectedSandboxRootAttr.Get())
	{
		FPlatformProcess::ExploreFolder(**SandboxRoot);
	}
}

void FFileStateCommandBindings::HandleShowFileInExplorer() const
{
	const TOptional<FString> SandboxRoot = SelectedSandboxRootAttr.Get();
	const TArray<FString> SelectedPaths = SelectedFilePathsAttr.Get();
	if (!SandboxRoot || SelectedPaths.Num() != 1)
	{
		return;
	}
	
	if (const TOptional<FString> NonSandboxPath = SandboxModel::GetSandboxPathFor(*SandboxRoot, SelectedPaths[0]))
	{
		FPlatformProcess::ExploreFolder(**NonSandboxPath);
	}
}

bool FFileStateCommandBindings::CanShowFileInExplorer() const
{
	const TOptional<FString> SandboxRoot = SelectedSandboxRootAttr.Get();
	const TArray<FString> SelectedPaths = SelectedFilePathsAttr.Get();
	if (!SandboxRoot || SelectedPaths.Num() != 1)
	{
		return false;
	}
	
	return SandboxModel::GetSandboxPathFor(*SandboxRoot, SelectedPaths[0]).IsSet();
}
}
