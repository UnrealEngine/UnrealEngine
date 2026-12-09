// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MeshPartitionChannel.h"
#include "MeshPartitionChannelCollection.h"
#include "MeshPartitionTransformer.h"

#include "MeshPartitionJointOptimizedLatticeTransformer.generated.h"

#define UE_API MESHPARTITIONEDITOR_API

namespace UE::MeshPartition::JointOptimizedLatticeTransformerPrivate
{
	struct FBuildEntry;
}

namespace UE::MeshPartition
{

USTRUCT(MinimalAPI, meta = (DisplayName = "Joint Optimized Lattice (Highly Experimental)"))
struct FJointOptimizedLatticeTransformer : public MeshPartition::FTransformer
{
	GENERATED_BODY()

public:
	UE_API virtual void Initialize(const MeshPartition::UMeshPartitionDefinition* InDefinition, const MeshPartition::FCommonBuildVariant& InVariant, MeshPartition::ETransformerMode InMode) override;
	UE_API virtual UE::Tasks::FTask Launch(MeshPartition::FTransformerContext& InTransformerContext) const override;

private:
	void BuildUnit(const MeshPartition::FTransformerContext& InTransformerContext, const int32 InUnitIndex, JointOptimizedLatticeTransformerPrivate::FBuildEntry& InOutBuildEntry) const;

	void ApplyUnits(MeshPartition::FTransformerContext& InTransformerContext, TArray<JointOptimizedLatticeTransformerPrivate::FBuildEntry>& InOutBuildEntries) const;

	/** Layout options from the definition */
	FChannelCollectionUVLayoutOptions LayoutOptions;

	/** Unwrap quality requested for preview sections */
	EChannelUVUnwrapQuality PreviewQuality = EChannelUVUnwrapQuality::Full;

	/** Channel to attribute id mapping */
	MeshPartition::FChannelMap ChannelMap;

	/** Texture group assigned to the rendered channel textures */
	TextureGroup ChannelTextureGroup = TEXTUREGROUP_Terrain_Weightmap;

	/** Largest resolution of supersampled channel texture bakes. 0 disables supersampling. */
	int32 ChannelMaxSupersampleResolution = 0;

	/** Adjust channel texels near UV seams so the two sides of each seam sample the same value */
	bool bChannelSeamErasure = false;

	/** Material cache texel size in world units */
	float MaterialCacheTexelSize = 0.0f;

	/** Whether the variant rasterizes channel textures */
	bool bBuildChannelResources = false;

	/** Whether the definition lays out its channels as a lattice */
	bool bDefinitionUsesLattice = false;
};

} // namespace UE::MeshPartition

#undef UE_API
