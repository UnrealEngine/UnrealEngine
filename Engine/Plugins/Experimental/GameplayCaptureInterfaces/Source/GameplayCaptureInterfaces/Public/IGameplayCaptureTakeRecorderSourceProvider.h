// Copyright Epic Games, Inc. All Rights Reserved.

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

	/** Add all desired sources from this provider. */
	virtual void AddSources(IGameplayCaptureTakeRecorderSources& InSources, UWorld* InWorldContext) const = 0;
};
