// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowFunctionProperty.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "ReferenceBoneNode.generated.h"

/**
 * The managed array collection group used in the selection.
 * This separate structure is required to allow for customization of the UI.
 */
USTRUCT()
struct FChaosClothAssetReferenceBoneSelection
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, Category = "Bone Name")
	FName Name = "";
};

/**
 * Explicitly set the cloth Reference Bone (used when calculating SimulationVelocityScale).
 * This will be automatically computed as the bone closest to the root with weights if no valid Reference Bone is explicitly set.
 * An optional Rotation Reference Bone can provide the orientation of Reference Bone Space, while the Reference Bone keeps defining the simulation space.
 * Reference bones are shared by all LODs.
 * Only the bones set for LOD0 will be used.
 */
USTRUCT(Meta = (DataflowCloth))
struct FChaosClothAssetReferenceBoneNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosClothAssetReferenceBoneNode, "ReferenceBone", "Cloth", "Cloth Reference Bone")

public:

	FChaosClothAssetReferenceBoneNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	void OnCalculateDefaultReferenceBone(UE::Dataflow::FContext& Context);

	UPROPERTY(Meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Collection"))
	FManagedArrayCollection Collection;

	/**
	 * Select the cloth reference bone. This will be automatically computed as the bone closest to the root with weights if no valid Reference Bone is explicitly set.
	 * Defines the simulation space of the cloth, and the orientation of Reference Bone Space unless a separate Rotation Reference Bone is enabled.
	 */
	UPROPERTY(EditAnywhere, Category = "Simulation Reference Bone")
	FChaosClothAssetReferenceBoneSelection ReferenceBone;

	/**
	 * Use a separate bone for the orientation of Reference Bone Space, used by the velocity scale, wind and local damping.
	 * The velocity scale then follows the translation of the Reference Bone and the rotation of the Rotation Reference Bone.
	 * Use a stable bone such as root for the rotation and the bone closest to the cloth such as pelvis for the translation,
	 * so that the cloth follows the body's translation (e.g. crouching) without following the sway of the pelvis while running.
	 * Leave off to use the Reference Bone for both translation and rotation.
	 */
	UPROPERTY(EditAnywhere, Category = "Simulation Reference Bone")
	bool bUseSeparateRotationReferenceBone = false;

	/** Select the bone providing the orientation of Reference Bone Space (e.g. root). */
	UPROPERTY(EditAnywhere, Category = "Simulation Reference Bone", Meta = (EditCondition = "bUseSeparateRotationReferenceBone"))
	FChaosClothAssetReferenceBoneSelection RotationReferenceBone;

	/** Automatically set the bone closest to the root with weights as the Reference Bone. */
	UPROPERTY(EditAnywhere, Transient, Category = "Simulation Reference Bone", Meta = (DisplayName = "Calculate Default"))
	FDataflowFunctionProperty CalculateDefaultReferenceBone;
};


