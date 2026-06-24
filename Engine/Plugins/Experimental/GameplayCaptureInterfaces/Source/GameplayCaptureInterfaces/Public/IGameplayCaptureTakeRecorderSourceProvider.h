// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "Features/IModularFeature.h"
#include "UObject/NameTypes.h"
#include "Templates/SubclassOf.h"

class UTakeRecorderSource;

/**
 * Modular feature: lets a game plugin contribute Take Recorder sources that the Gameplay Capture Tools
 * recorder should add for a recording, without GameplayCaptureTools taking any game-specific dependency.
 *
 * GameplayCaptureTools collects sources from every registered provider.
 */
class IGameplayCaptureTakeRecorderSourceProvider : public IModularFeature
{
public:
	virtual ~IGameplayCaptureTakeRecorderSourceProvider() = default;

	/** Stable name used to register and look up this modular feature. */
	static FName GetFeatureName()
	{
		static const FName Name("GameplayCaptureTakeRecorderSourceProvider");
		return Name;
	}

	/** Alias for Take Recorder Source subclass. */
	using FTakeRecorderSourceClass = TSubclassOf<UTakeRecorderSource>;
	/** Alias for the set of take recorder source subclasses. */
	using FTakeRecorderSourceClassSet = TSet<FTakeRecorderSourceClass>;

	/** Append the take recorder classes to the provided set that this provider wants to be included in gameplay capture recordings. */
	virtual void GetTakeRecorderSourceClasses(FTakeRecorderSourceClassSet& OutClasses) const = 0;
};
