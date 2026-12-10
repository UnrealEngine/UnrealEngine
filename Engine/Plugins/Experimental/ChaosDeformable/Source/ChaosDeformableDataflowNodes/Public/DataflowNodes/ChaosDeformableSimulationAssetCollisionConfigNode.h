// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "DataflowNodes/ChaosDeformableSimulationBaseConfigNode.h"
#include "ChaosDeformableSimulationAssetCollisionConfigNode.generated.h"


/** Collision (between assets) spring constraint forces (point-face) properties configuration node. */
USTRUCT(Meta = (DataflowDeformable))
struct FChaosDeformableSimulationAssetCollisionConfigNode final : public FChaosDeformableSimulationBaseConfigNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosDeformableSimulationAssetCollisionConfigNode, "DeformableSimulationAssetCollisionConfig", "Deformable", "Deformable Simulation Between-Asset Collision Config")

public:

	FChaosDeformableSimulationAssetCollisionConfigNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:

	/** Activating this node will enable collisions between assets.*/
	UPROPERTY(EditAnywhere, Category = "Asset Collision Properties")
	bool bUseAssetCollisions = true;

	/** The stiffness of the springs used to control asset collisions. */
	UPROPERTY(EditAnywhere, Category = "Asset Collision Properties", meta = (UIMin = "0", ClampMin = "0"))
	float AssetCollisionStiffness = 0.5f;

	/**
	 * Offset Geometric Contact search radius for detecting point-triangle pairs between asset surfaces. Must be greater than or equal to the repulsion radius.
	 * 0 disables asset collisions. There is no continuous collision: cover the distance a point travels in one substep, or fast surfaces pass through.
	 */
	UPROPERTY(EditAnywhere, Category = "Asset Collision Properties", meta = (UIMin = "0", ClampMin = "0.0"))
	float AssetCollisionSearchRadius = 0.f;

	/** Radius within which repulsion spring constraints are activated between asset surfaces. Must be greater than 0 and less than or equal to the search radius; 0 creates no repulsion. */
	UPROPERTY(EditAnywhere, Category = "Asset Collision Properties", meta = (UIMin = "0", ClampMin = "0.0"))
	float AssetCollisionRepulsionRadius = 0.f;

	virtual void AddLODInvariantProperties(FPropertyHelper& PropertyHelper) const override;
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
