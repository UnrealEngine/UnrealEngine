// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	/**
	 * Set the world transform of the object associated with this Target.
	 * @param InTransform the new world transform
	 */
	virtual void SetWorldTransform(const FTransform& InTransform) = 0;
};

