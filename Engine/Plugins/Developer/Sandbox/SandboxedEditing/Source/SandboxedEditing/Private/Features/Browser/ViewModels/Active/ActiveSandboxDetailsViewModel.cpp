// Copyright Epic Games, Inc. All Rights Reserved.

#include "ActiveSandboxDetailsViewModel.h"

#include "LeaveSandboxViewModel.h"
#include "Framework/Models/SandboxSystemModel.h"
#include "Types/GatheredFileChanges.h"

namespace UE::SandboxedEditing
{
FActiveSandboxDetailsViewModel::FActiveSandboxDetailsViewModel(
	const TSharedRef<FSandboxSystemModel>& InModel, 
	const TSharedRef<FLeaveSandboxViewModel>& InLeaveSandboxViewModel
	)
	: Model(InModel)
	, LeaveSandboxViewModel(InLeaveSandboxViewModel)
{}

void FActiveSandboxDetailsViewModel::LeaveSandbox()
{
	LeaveSandboxViewModel->LeaveSandbox();
}

bool FActiveSandboxDetailsViewModel::CanLeaveSandbox(FText* OutReason) const
{
	return LeaveSandboxViewModel->CanLeaveSandbox(OutReason);
}

FString FActiveSandboxDetailsViewModel::GetSandboxName() const
{
	return Model->GetActiveSandboxName();
}

FString FActiveSandboxDetailsViewModel::GetSandboxPath() const
{
	return Model->GetActiveSandboxPath();
}
}
