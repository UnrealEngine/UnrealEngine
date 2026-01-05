// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnloadedSandboxFileStateViewModel.h"

#include "FileStateItemUtils.h"
#include "Types/GatheredFileChanges.h"

namespace UE::SandboxedEditing
{
void FUnloadedSandboxFileStateViewModel::SetContent(const FString& InSandboxRoot)
{
	Items = MakeItemsFromFileChanges(
		Model->GatherFileChanges(InSandboxRoot)
		);
	OnItemsChangedDelegate.Broadcast();
}

void FUnloadedSandboxFileStateViewModel::ClearContent()
{
	Items.Empty();
	OnItemsChangedDelegate.Broadcast();
}
}
