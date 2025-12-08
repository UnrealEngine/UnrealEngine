// Copyright Epic Games, Inc. All Rights Reserved.

#include "ActiveSandboxDetailsViewModel.h"

#include "Framework/Models/SandboxSystemModel.h"

namespace UE::SandboxedEditing
{
FActiveSandboxDetailsViewModel::FActiveSandboxDetailsViewModel(const TSharedRef<FSandboxSystemModel>& InModel)
	: Model(InModel)
{}

bool FActiveSandboxDetailsViewModel::HasActiveSandbox() const
{
	return Model->HasActiveSandbox();
}

void FActiveSandboxDetailsViewModel::LeaveSandbox()
{
	Model->LeaveSandbox();
}

bool FActiveSandboxDetailsViewModel::CanLeaveSandbox(FText* OutReason) const
{
	return Model->CanLeaveSandbox(OutReason);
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
