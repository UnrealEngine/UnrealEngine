// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxEditingModule.h"

#include "CoreGlobals.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/CoreDelegates.h"
#include "SandboxedEditingStyle.h"

namespace UE::SandboxedEditing
{
void FSandboxEditingModule::StartupModule()
{
	FSandboxedEditingStyle::Get();
	
	FCoreDelegates::OnPostEngineInit.AddLambda([this]
	{
		if (FSlateApplication::IsInitialized() && GIsEditor)
		{
			EditingApp = MakeUnique<FSandboxedEditingApp>();
		}
	});
}

void FSandboxEditingModule::ShutdownModule()
{
	EditingApp.Reset();
}
}

IMPLEMENT_MODULE(UE::SandboxedEditing::FSandboxEditingModule, SandboxedEditing);