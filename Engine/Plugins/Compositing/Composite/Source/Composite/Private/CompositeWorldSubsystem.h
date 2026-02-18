// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositeCoreSubsystem.h"

#include "CompositeWorldSubsystem.generated.h"

class ACompositeActor;

/**
 * Subsystem for composite actors, deriving from the CompositeCore subsystem.
 */
UCLASS(MinimalAPI)
class UCompositeWorldSubsystem : public UCompositeCoreSubsystem
{
	GENERATED_BODY()

public:
	/** Called once all UWorldSubsystems have been initialized */
	virtual void PostInitialize() override;

	/** Called once all UWorldSubsystems are about to be deinitialized */
	virtual void PreDeinitialize() override;

	/** Register composite actor. */
	void RegisterActor(TWeakObjectPtr<ACompositeActor> InActor);

	/** Unregister composite actor. */
	void UnregisterActor(TWeakObjectPtr<ACompositeActor> InActor);

	/** Get all registered composite actors. */
	const TSet<TWeakObjectPtr<ACompositeActor>>& GetActors() const;

private:
	/** List of registered actors. */
	TSet<TWeakObjectPtr<ACompositeActor>> CompositeActors;

	/** Event delegate for a device VP role change. */
	FDelegateHandle RolesChangedDelegateHandle;
};
