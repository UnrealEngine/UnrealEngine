// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/Camera/CharacterCameraConfig.h"

// Core
#include "Algo/Find.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterCameraConfig)

const FCharacterCameraFrame* UCharacterCameraConfig::FindFrameByName(FName InName) const
{
	return Algo::FindBy(Frames, InName, &FCharacterCameraFrame::Name);
}

TArray<FName> UCharacterCameraConfig::GetFrameNames() const
{
	TArray<FName> Names;
	Names.Reserve(Frames.Num());
	for (const FCharacterCameraFrame& Frame : Frames)
	{
		Names.Add(Frame.Name);
	}
	return Names;
}
