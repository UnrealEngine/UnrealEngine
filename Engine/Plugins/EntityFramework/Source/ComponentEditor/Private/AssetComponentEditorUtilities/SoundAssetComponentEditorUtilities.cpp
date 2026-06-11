// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetComponentEditorUtilities/SoundAssetComponentEditorUtilities.h"

#include "SoundComponent.h"

FTopLevelAssetPath FSoundAssetComponentEditorUtilities::GetAssetPathFromComponent(TNotNull<const verse::component*> InComponent) const
{
	const verse::sound_component* SoundComponent = Cast<verse::sound_component>(InComponent);
	return SoundComponent != nullptr
		? SoundComponent->GetSoundAssetPath()
		: FTopLevelAssetPath();
}