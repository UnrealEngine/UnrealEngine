// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Features/IModularFeature.h"
#include "Templates/Casts.h"
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"

class UTakeRecorderSource;
class UTakeRecorderSources;
class UWorld;

/** 
 * Interface for Take Recorder Sources for use with the IGameplayCaptureTakeRecorderSourceProvider. 
 * This allows minimal interaction with Take Recorder Sources.
 */
class IGameplayCaptureTakeRecorderSources
{
public:
	virtual ~IGameplayCaptureTakeRecorderSources() = default;

	/** Templated version of TryAddSource. */
	template <typename TSource>
	TSource* TryAddSource()
	{
		return Cast<TSource>(TryAddSource(TSource::StaticClass()));
	}

	/** Try to add a source of the given class. Can return null if the add fails or is rejected. */
	virtual UTakeRecorderSource* TryAddSource(TSubclassOf<UTakeRecorderSource> SourceClass) = 0;

	/** Remove a source previously added through TryAddSource. Ignores a source this list does not hold. */
	virtual void RemoveSource(UTakeRecorderSource* InSource) = 0;

	/** Get a const view onto the Take Recorder Sources object underlying this object. */
	virtual const UTakeRecorderSources* GetTakeRecorderSources() const = 0;
};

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

	/**
	 * Optional check, asked before each take, for whether the sources this provider keeps between takes still match its
	 * configuration and are still held by InSources. Returning true has RebuildPersistentSources called.
	 */
	virtual bool ArePersistentSourcesStale(const IGameplayCaptureTakeRecorderSources& InSources) const { return false; }

	/**
	 * Optional function to build the sources this provider keeps between takes, called when ArePersistentSourcesStale
	 * returns true or on explicit demand. The provider owns these sources for their whole lifetime. Remove the ones a
	 * previous call added, then add and configure whatever its configuration now calls for.
	 */
	virtual void RebuildPersistentSources(IGameplayCaptureTakeRecorderSources& InSources, UWorld* InWorldContext) {}

	/**
	 * Optional function to add desired sources from this provider for a single take.
	 * This function is called at the beginning of each take and all added sources will be removed at the end of each take.
	 */
	virtual void AddSources(IGameplayCaptureTakeRecorderSources& InSources, UWorld* InWorldContext) const {}
};
