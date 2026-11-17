// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassCharacterVisualizationHandler.h"

#include "MassCharacterDeferredVisualizationTest.generated.h"

/** A manually completed request lets the tests advance the real binding processor without timing dependencies. */
UCLASS()
class UMassCharacterDeferredTestVisualizationHandler : public UMassCharacterVisualizationHandler
{
	GENERATED_BODY()

public:
	virtual FSkinnedMeshInstanceVisualizationDescHandle ResolveVisualizationDesc(TNotNull<UWorld*> World, const UObject* KeyData, EMassCharacterVisualizationStatus& OutStatus) const override
	{
		++ResolveCount;
		OutStatus = bPending ? EMassCharacterVisualizationStatus::Pending : (Handle.IsValid() ? EMassCharacterVisualizationStatus::Resolved : EMassCharacterVisualizationStatus::Failed);
		return (OutStatus == EMassCharacterVisualizationStatus::Resolved ? Handle : FSkinnedMeshInstanceVisualizationDescHandle());
	}

	FSkinnedMeshInstanceVisualizationDescHandle Handle;
	bool bPending = true;
	mutable int32 ResolveCount = 0;
};
