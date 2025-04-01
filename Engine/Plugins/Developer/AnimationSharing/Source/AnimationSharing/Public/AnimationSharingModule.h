// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"
#include "Engine/World.h"

class UAnimationSharingManager;
class UAnimationSharingSetup;

DECLARE_MULTICAST_DELEGATE_TwoParams(FOnAnimationSharingManagerCreated, UAnimationSharingManager*, const UWorld*);

class ANIMATIONSHARING_API FAnimSharingModule : public FDefaultModuleImpl, public FGCObject
{
public:
	// Begin IModuleInterface overrides
	virtual void StartupModule() override;
	// End IModuleInterface overrides

	// Begin FGCObject overrides
	virtual void AddReferencedObjects( FReferenceCollector& Collector ) override;
	virtual FString GetReferencerName() const override
	{
		return TEXT("FAnimSharingModule");
	}
	// End FGCObject overrides

	FORCEINLINE static UAnimationSharingManager* Get(const UWorld* World)
	{
		return WorldAnimSharingManagers.FindRef(World);
	}

	FORCEINLINE static FOnAnimationSharingManagerCreated& GetOnAnimationSharingManagerCreated()
	{
		return OnAnimationSharingManagerCreated;
	}

	/** Creates an animation sharing manager for the given UWorld (must be a Game World) */
	static bool CreateAnimationSharingManager(UWorld* InWorld, const UAnimationSharingSetup* Setup);
	
	/** Creates an animation sharing manager for the given UWorld (must be a Game World) - with 
		custom func that is responsible for creation and initialisation */
	using FCreateAnimationSharingManagerFunc = TFunction<UAnimationSharingManager*(UWorld* InWorld)>;
	static bool CreateAnimationSharingManager(UWorld* InWorld, FCreateAnimationSharingManagerFunc CreateAnimationSharingManagerFunc);

private:	
	static void OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);
	static TMap<const UWorld*, TObjectPtr<UAnimationSharingManager>> WorldAnimSharingManagers;
	static FOnAnimationSharingManagerCreated OnAnimationSharingManagerCreated;
};
