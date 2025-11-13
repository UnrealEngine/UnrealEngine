// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxEditingModule.h"

#include "SandboxedEditingCommands.h"
#include "SandboxedEditingStyle.h"

namespace UE::SandboxedEditing
{
void FSandboxEditingModule::StartupModule()
{
	FSandboxedEditingStyle::Get();
}

void FSandboxEditingModule::ShutdownModule()
{
	
}
}

IMPLEMENT_MODULE(UE::SandboxedEditing::FSandboxEditingModule, SandboxedEditing);