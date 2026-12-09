// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/CharacterEditToolRegistry.h"

// Core
#include "Templates/Function.h"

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

void UCharacterEditToolRegistry::ForEachTool(TFunctionRef<void(TNotNull<UCharacterEditToolBase*>)> InCallable) const
{
	for (const TPair<FName, TObjectPtr<UCharacterEditToolBase>>& ToolPair : Tools)
	{
		if (IsValid(ToolPair.Value))
		{
			InCallable(ToolPair.Value.Get());
		}
	}
}

#undef LOCTEXT_NAMESPACE
