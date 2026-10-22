// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/CharacterEditToolRegistry.h"

// CharacterEditTools
#include "Tools/CharacterEditToolBase.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterEditToolRegistry)

#define LOCTEXT_NAMESPACE "CharacterEditToolRegistry"

bool UCharacterEditToolRegistry::Register(UCharacterEditToolBase* InTool)
{
	if (!InTool)
	{
		return false;
	}

	const TObjectPtr<UCharacterEditToolBase>* Registered = Tools.Find(InTool->ToolName);
	if (Registered && *Registered == InTool)
	{
		return true;
	}

	// A refused tool is shut down here, since callers often ignore the result and ShutdownAll will never reach it.
	if (!ensure(!InTool->ToolName.IsNone())
		|| !ensureMsgf(!Registered, TEXT("A tool named %s is already registered."), *InTool->ToolName.ToString()))
	{
		InTool->Shutdown();
		return false;
	}

	Tools.Add(InTool->ToolName, InTool);
	return true;
}

UCharacterEditToolBase* UCharacterEditToolRegistry::Find(FName InName) const
{
	const TObjectPtr<UCharacterEditToolBase>* Found = Tools.Find(InName);
	return Found ? Found->Get() : nullptr;
}

bool UCharacterEditToolRegistry::Contains(FName InName) const
{
	return Tools.Contains(InName);
}

void UCharacterEditToolRegistry::ShutdownAll()
{
	for (const TPair<FName, TObjectPtr<UCharacterEditToolBase>>& ToolPair : Tools)
	{
		if (IsValid(ToolPair.Value))
		{
			ToolPair.Value->Shutdown();
		}
	}
}

#undef LOCTEXT_NAMESPACE
