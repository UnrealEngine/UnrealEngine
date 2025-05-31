// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ViewportTransformable.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "UObject/WeakObjectPtr.h"

#define UE_API VIEWPORTINTERACTION_API

/**
 * A transformable actor
 */
class FActorViewportTransformable : public FViewportTransformable
{

public:

	/** Sets up safe defaults */
	FActorViewportTransformable()
		: ActorWeakPtr(),
		  bShouldBeCarried( false )
	{
	}

	// FViewportTransformable overrides
	UE_API virtual const FTransform GetTransform() const override;
	UE_API virtual void ApplyTransform( const FTransform& NewTransform, const bool bSweep ) override;
	UE_API virtual FBox BuildBoundingBox( const FTransform& BoundingBoxToWorld ) const override;
	UE_API virtual bool IsPhysicallySimulated() const override;
	UE_API virtual bool ShouldBeCarried() const override;
	UE_API virtual void SetLinearVelocity( const FVector& NewVelocity ) override;
	UE_API virtual FVector GetLinearVelocity() const override;
	UE_API virtual void UpdateIgnoredActorList( TArray<class AActor*>& IgnoredActors ) override;

	/** The actual actor object */
	TWeakObjectPtr<class AActor> ActorWeakPtr;
	/** whether this actor should be 'carried' (moved and rotated) when dragged, if possible, instead of only translated  */
	bool bShouldBeCarried;
};


#undef UE_API
