// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/CharacterEditToolRegistry.h"

// CharacterEditTools
#include "Tools/CharacterEditToolBase.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterEditToolRegistry)

#define LOCTEXT_NAMESPACE "CharacterEditToolRegistry"

bool UCharacterEditToolRegistry::Register(UCharacterEditToolBase* InTool)
{
	if (!InTool || !ensure(!InTool->ToolName.IsNone()))
	{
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

TArray<FName> UCharacterEditToolRegistry::GetRegisteredToolNames() const
{
	TArray<FName> Names;
	Tools.GetKeys(Names);
	Names.Sort(FNameLexicalLess());
	return Names;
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
