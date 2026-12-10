// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataflowRendering/DataflowRenderableTypeSettings.h"
#include "DataflowRendering/DataflowRenderableTypeUtils.h"

#include "PhysicsAssetStateRenderableType.generated.h"

UCLASS(MinimalAPI)
class UDataflowPhysicsAssetStateRenderSettings : public UDataflowRenderableTypeSettings
{
	GENERATED_BODY()

	UDataflowPhysicsAssetStateRenderSettings(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

public:
	UPROPERTY(EditAnywhere, Category = "Surface", meta = (ShowOnlyInnerProperties))
	FDataflowSimpleColorCommonRenderSettings ColorSettings;

	/**
	 * Draw the skeletal mesh the bodies belong to, in its reference pose, so colliders can be judged
	 * against it. It renders with its own materials, so switch it off to reach a collider that sits
	 * entirely inside the surface.
	 */
	UPROPERTY(EditAnywhere, Category = "Mesh")
	bool bShowSkeletalMesh = true;

	/**
	 * Draw the constraints : child frame axes (twist X red, Y green, Z blue), the swing cone and twist arc in the parent frame,
	 * and a line between the child and parent frame origins that should collapse to nothing when both frames line up
	 */
	UPROPERTY(EditAnywhere, Category = "Constraints")
	bool bShowConstraints = true;

	/** Size of the constraint frames and limits in cm */
	UPROPERTY(EditAnywhere, Category = "Constraints", meta = (ClampMin = 0.1, EditCondition = "bShowConstraints"))
	float ConstraintDrawSize = 10.0f;
};

namespace UE::Chaos::RigidAsset
{
	void RegisterPhysicsAssetStateRenderableTypes();
}
