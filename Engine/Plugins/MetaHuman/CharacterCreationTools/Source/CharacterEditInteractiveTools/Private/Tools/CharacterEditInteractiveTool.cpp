// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/CharacterEditInteractiveTool.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterEditInteractiveTool)

bool UCharacterEditInteractiveTool::HasCancel() const
{
	return false;
}

bool UCharacterEditInteractiveTool::HasAccept() const
{
	return false;
}

bool UCharacterEditInteractiveTool::CanAccept() const
{
	return false;
}
