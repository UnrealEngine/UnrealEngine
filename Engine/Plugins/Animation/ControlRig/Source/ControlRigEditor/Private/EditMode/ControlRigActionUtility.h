// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ActorActionUtility.h"
#include "ControlRigAssetReference.h"
#include "ControlRigActionUtility.generated.h"

struct FTopLevelAssetPath;

/**
 * An actor action utility for Control Rigs that can target individual rig assets. A class in SupportedClasses matches
 * every rig of that class, which cannot single out a Blueprint Independent rig: its instances are all UControlRig or
 * UModularRig. SupportedRigs names the assets instead.
 */
UCLASS(Abstract, Blueprintable)
class UControlRigActionUtility : public UActorActionUtility
{
	GENERATED_BODY()

public:

	/** Control Rig Blueprints or Blueprint Independent Control Rigs this action is offered for, in addition to SupportedClasses. */
	UPROPERTY(EditDefaultsOnly, Category = "Assets")
	TArray<FControlRigAssetSoftReference> SupportedRigs;

	virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;

	/** Reads SupportedRigs from a utility class, or from its asset registry tags if it is not loaded. */
	static TArray<FSoftObjectPath> GetSupportedRigPaths(const FTopLevelAssetPath& InUtilityClass);

private:

	static const FName SupportedRigsTagName;
};
