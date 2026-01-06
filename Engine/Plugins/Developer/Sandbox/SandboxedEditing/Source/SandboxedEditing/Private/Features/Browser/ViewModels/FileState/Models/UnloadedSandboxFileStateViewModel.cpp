// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnloadedSandboxFileStateViewModel.h"

#include "Features/Browser/ViewModels/FileState/FileStateItemUtils.h"
#include "Types/GatheredFileChanges.h"

namespace UE::SandboxedEditing
{
FUnloadedSandboxFileStateViewModel::FUnloadedSandboxFileStateViewModel(
	const TSharedRef<FSandboxSystemModel>& InModel,
	const TMap<FName, TSharedRef<IFileStateColumnBehavior>>& InColumns
	)
	: FStaticFileStateViewModel(InColumns, {})
	, Model(InModel)
{
	Model->OnLeaveSandbox().AddRaw(this, &FUnloadedSandboxFileStateViewModel::OnSandboxLeft);
}

FUnloadedSandboxFileStateViewModel::~FUnloadedSandboxFileStateViewModel()
{
	Model->OnLeaveSandbox().RemoveAll(this);
}

void FUnloadedSandboxFileStateViewModel::SetContent(const FString& InSandboxRoot)
{
	SelectedSandbox = InSandboxRoot;
	
	Items = MakeItemsFromFileChanges(
		Model->GatherFileChanges(InSandboxRoot)
		);
	OnItemsChangedDelegate.Broadcast();
}

void FUnloadedSandboxFileStateViewModel::ClearContent()
{
	SelectedSandbox.Reset();
	Items.Empty();
	OnItemsChangedDelegate.Broadcast();
}

void FUnloadedSandboxFileStateViewModel::OnSandboxLeft()
{
	if (SelectedSandbox)
	{
		SetContent(*SelectedSandbox);
	}
}
}
