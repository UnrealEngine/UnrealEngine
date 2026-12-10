// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Picking/ICharacterTattooBuilderPicker.h"

#include "CharacterEditToolsLog.h"
#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderCPUPicker.h"
#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderGPUPicker.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderSkinSurface.h"

TSharedRef<ICharacterTattooBuilderPicker> MakeTattooBuilderPicker(ECharacterTattooBuilderBackend InBackend)
{
	if (InBackend == ECharacterTattooBuilderBackend::GPU)
	{
		if (FCharacterTattooBuilderGPUPicker::IsAvailable())
		{
			return MakeShared<FCharacterTattooBuilderGPUPicker>();
		}
		UE_LOGF(LogCharacterEditTools, Warning, "Tattoo builder: the GPU skin picker is not available here (no renderer or pick shaders); using the CPU picker");
	}
	return MakeShared<FCharacterTattooBuilderCPUPicker>();
}
