// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ViewportTransformer.h"
#include "ActorTransformer.generated.h"

#define UE_API VIEWPORTINTERACTION_API


UCLASS(MinimalAPI)
class UActorTransformer : public UViewportTransformer
{
	GENERATED_BODY()

public:

	// UViewportTransformer overrides
	UE_API virtual void Init( class UViewportWorldInteraction* InitViewportWorldInteraction ) override;
	UE_API virtual void Shutdown() override;
	virtual bool CanAlignToActors() const override
	{
		return true;
	}
	UE_API virtual void OnStartDragging(class UViewportInteractor* Interactor) override;
	UE_API virtual void OnStopDragging(class UViewportInteractor* Interactor) override;

protected:

	/** Called when selection changes in the level */
	UE_API void OnActorSelectionChanged( UObject* ChangedObject );

};

#undef UE_API
