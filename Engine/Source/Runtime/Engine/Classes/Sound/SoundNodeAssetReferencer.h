// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Sound/SoundNode.h"
#include "SoundNodeAssetReferencer.generated.h"

/** Broadcasts when this node's referenced asset finishes loading. */
DECLARE_MULTICAST_DELEGATE(FOnSoundNodeAssetLoaded);

/**
 * Sound node that contains a reference to the raw wave file to be played
 */
UCLASS(abstract, MinimalAPI)
class USoundNodeAssetReferencer : public USoundNode
{
	GENERATED_BODY()

public:
	virtual void LoadAsset(bool bAddToRoot = false) PURE_VIRTUAL(USoundNodeAssetReferencer::LoadAsset,);
	virtual void ClearAssetReferences() PURE_VIRTUAL(USoundNodeAssetReferencer::ClearAssetReferences, );
	virtual bool ContainsProceduralSoundReference() const { return false; }

	ENGINE_API bool ShouldHardReferenceAsset(const class ITargetPlatform*) const;

	FOnSoundNodeAssetLoaded OnAssetLoaded;

#if WITH_EDITOR
	ENGINE_API virtual void PostEditImport() override;
#endif
};

