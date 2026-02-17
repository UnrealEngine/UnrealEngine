// Copyright Epic Games, Inc. All Rights Reserved.

#include "FileStateMenuUtils.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Features/Browser/Commands/FileStateActions/FileStateCommands.h"
#include "Features/Browser/ViewModels/FileState/FileStateItem.h"
#include "Features/Browser/Widgets/Shared/FileState/SFileStateListView.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"

namespace UE::SandboxedEditing::FileStateMenu
{
TArray<FString> TransformSelectedItems(const TSharedRef<SFileStateListView>& InListView)
{
	const TArray<TSharedPtr<FFileStateItem>> SelectedItems = InListView->GetSelectedFiles();
	TArray<FString> NonSandboxFiles;
	Algo::Transform(SelectedItems, NonSandboxFiles, [](const TSharedPtr<FFileStateItem>& InItem)
	{
		return InItem->NonSandboxFile;
	});
	return NonSandboxFiles;
}

TAttribute<TArray<FString>> FileStateMenu::MakeSelectedFilesAttribute(const TSharedRef<SFileStateListView>& InListView)
{
	return TAttribute<TArray<FString>>::CreateLambda([WeakListView = InListView.ToWeakPtr()]
	{
		const TSharedPtr<SFileStateListView> ListViewPin = WeakListView.Pin();
		return ListViewPin ? TransformSelectedItems(ListViewPin.ToSharedRef()) : TArray<FString>{};
	});
}

void FileStateMenu::AppendMenu(FMenuBuilder& InMenuBuilder)
{
	InMenuBuilder.BeginSection(TEXT("Common"));
	
	FFileStateCommands& Commands = FFileStateCommands::Get();
	InMenuBuilder.AddMenuEntry(Commands.ShowRootInExplorer);
	InMenuBuilder.AddMenuEntry(Commands.ShowFileInExplorer);
	
	InMenuBuilder.EndSection();
}
}
