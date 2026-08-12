// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"

#include "SceneObjectTarget.generated.h"


UINTERFACE(MinimalAPI)
class USceneObjectTarget : public UInterface
{
	GENERATED_BODY()
};

class ISceneObjectTarget
{
	GENERATED_BODY()

public:
	/**
	 * Set the visibility of the object associated with this Source (ie to hide during Tool usage)
	 * @param bVisible desired visibility
	 */
	virtual void SetOwnerVisibility(bool bVisible) const = 0;

	/**
	 * @return the transform on this object
	 * @todo Do we need to return a list of transforms here?
	 */
	virtual FTransform GetWorldTransform() const = 0;
};

