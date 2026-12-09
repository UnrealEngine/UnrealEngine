// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEditing/CharacterMaterialEditState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterMaterialEditState)

bool FCharacterMaterialEditState::Set(FName InToolName, const FInstancedStruct& InState)
{
	const UPropertyBag* BagStruct = Cast<UPropertyBag>(InState.GetScriptStruct());
	if (!BagStruct)
	{
		return false;
	}

	FInstancedPropertyBag& PersistedBag = ToolStates.FindOrAdd(InToolName);
	PersistedBag.InitializeFromBagStruct(BagStruct);
	BagStruct->CopyScriptStruct(PersistedBag.GetMutableValue().GetMemory(), InState.GetMemory());
	return true;
}

FInstancedPropertyBag* FCharacterMaterialEditState::Find(FName InToolName)
{
	return ToolStates.Find(InToolName);
}

const FInstancedPropertyBag* FCharacterMaterialEditState::Find(FName InToolName) const
{
	return ToolStates.Find(InToolName);
}
