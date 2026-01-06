// Copyright Epic Games, Inc. All Rights Reserved.

#include "ActiveSandboxFileStateViewModel.h"

#include "Features/Browser/ViewModels/FileState/FileStateItem.h"
#include "Framework/Models/SandboxSystemModel.h"
#include "Misc/Paths.h"
#include "Types/EBreakBehavior.h"

namespace UE::SandboxedEditing
{
FActiveSandboxFileStateViewModel::FActiveSandboxFileStateViewModel(
	const TSharedRef<FSandboxSystemModel>& InModel,
	TMap<FName, TSharedRef<IFileStateColumnBehavior>> InColumns
	)
	: FStaticFileStateViewModel(MoveTemp(InColumns), {})
	, Model(InModel)
{
	Model->OnLoadSandbox().AddRaw(this, &FActiveSandboxFileStateViewModel::OnSandboxLoaded);
	Model->OnLeaveSandbox().AddRaw(this, &FActiveSandboxFileStateViewModel::OnSandboxLeft);
	Model->OnSandboxFilesChanged().AddRaw(this, &FActiveSandboxFileStateViewModel::RefreshItems);
	
	if (Model->HasActiveSandbox())
	{
		OnSandboxLoaded();
	}
}

FActiveSandboxFileStateViewModel::~FActiveSandboxFileStateViewModel()
{
	Model->OnLoadSandbox().RemoveAll(this);
	Model->OnLeaveSandbox().RemoveAll(this);
	Model->OnSandboxFilesChanged().RemoveAll(this);
}

void FActiveSandboxFileStateViewModel::RefreshItems()
{
	if (!Model->HasActiveSandbox() && Items.IsEmpty())
	{
		return;
	}
	
	if (!Model->HasActiveSandbox() && !Items.IsEmpty())
	{
		OnItemsChangedDelegate.Broadcast();
		Items.Empty();
		return;
	}
	
	bool bMadeChanges = false;
	TArray<TSharedPtr<FFileStateItem>> OldItems = MoveTemp(Items);
	const FString ActiveSandbox = Model->GetActiveSandboxPath();
	Model->EnumerateFileChanges(ActiveSandbox, 
		[this, &bMadeChanges, &OldItems](const FString& InNonSandboxPath, FileSandboxCore::ESandboxFileChange InAction)
		{
			const TSharedPtr<FFileStateItem>* ReusedItem = OldItems.FindByPredicate([InNonSandboxPath, InAction](const TSharedPtr<FFileStateItem>& Item)
			{
				return FPaths::IsSamePath(Item->NonSandboxFile, InNonSandboxPath);
			});
			if (ReusedItem)
			{
				ReusedItem->Get()->Action = InAction; // Do this to make sure the item is up to date
				Items.Emplace(*ReusedItem);
			}
			else
			{
				bMadeChanges = true;
				Items.Emplace(MakeShared<FFileStateItem>(InNonSandboxPath, InAction));
			}
				
			return FileSandboxCore::EBreakBehavior::Continue;
		});
	
	bMadeChanges |= OldItems.Num() != Items.Num();
	if (bMadeChanges)
	{
		OnItemsChangedDelegate.Broadcast();
	}
}

void FActiveSandboxFileStateViewModel::OnSandboxLoaded()
{
	RefreshItems();
}

void FActiveSandboxFileStateViewModel::OnSandboxLeft()
{
	RefreshItems();
}
}
