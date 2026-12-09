// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "MeshPartitionChannelCollection.h" // FChannelTextureRenderer::FChannelRenderUVMeshTopology

#include "MeshPartitionChannelPreview.generated.h"

#define UE_API MESHPARTITIONMODELINGTOOLSET_API

class UTexture;
class UMaterialInstanceDynamic;
class UPrimitiveComponent;

namespace UE::Geometry
{
class FDynamicMesh3;
}

namespace UE::MeshPartition
{
class UMeshPartitionEditorComponent;

/**
* Shared render state for showing a MeshPartition modifier edit preview with the real MeshPartition material
*/
USTRUCT()
struct FMeshPartitionChannelPreview
{
	GENERATED_BODY()

	/**
	 * Identifies what GenerateUVMeshTopology derives the cached topology from, so a stale cache can be detected.
	 */
	struct FUVTopologyKey
	{
		/** The mesh the change stamp was read from; stamps from different mesh objects are not comparable. */
		const UE::Geometry::FDynamicMesh3* Mesh = nullptr;

		/** FDynamicMesh3::GetTopologyChangeStamp, or 0 when tracking is disabled. */
		uint32 TopologyChangeStamp = 0;

		/** False when the mesh has topology tracking disabled, in which case the stamp is a constant and tells us nothing. */
		bool bCanTrackTopology = false;

		bool bHasUVLayer = false;
		int32 VertexCount = 0;
		int32 TriangleCount = 0;
		int32 UVElementCount = 0;
		int32 MaxVertexID = 0;
		int32 MaxTriangleID = 0;
		int32 MaxUVElementID = 0;
		FVector Scale = FVector::ZeroVector;
		float TexelSize = 0.0f;
		bool bSeamErasure = false;

		bool operator==(const FUVTopologyKey& InOther) const
		{
			return (Mesh == InOther.Mesh) && (TopologyChangeStamp == InOther.TopologyChangeStamp)
				&& (bCanTrackTopology == InOther.bCanTrackTopology) && (bHasUVLayer == InOther.bHasUVLayer)
				&& (VertexCount == InOther.VertexCount) && (TriangleCount == InOther.TriangleCount)
				&& (UVElementCount == InOther.UVElementCount) && (MaxVertexID == InOther.MaxVertexID)
				&& (MaxTriangleID == InOther.MaxTriangleID) && (MaxUVElementID == InOther.MaxUVElementID)
				&& (Scale == InOther.Scale) && (TexelSize == InOther.TexelSize) && (bSeamErasure == InOther.bSeamErasure);
		}
	};

	/**
	* Rasterize the channel texture from InPreviewMesh's weight layers and (re)create the dynamic material instance.
	* Blocks until the rasterization completes.
	*/
	UE_API void UpdateRenderTexture(const UE::Geometry::FDynamicMesh3& 	InPreviewMesh,
									UMeshPartitionEditorComponent* 		InEditorComponent,
									const FTransform& 					InPreviewTransform,
									UObject* 							InOuter);

	/** Resets the cached UV topology. */
	void InvalidateCachedTopology()
	{
		CachedUVTopology.Reset();
		CachedUVTopologyKey = FUVTopologyKey();
	}

	/** Push the channel packing / texcoord data to a tool preview primitive so the material samples correctly. */
	UE_API void ConfigurePreviewForRendering(UPrimitiveComponent* InPrimitiveComponent) const;

	/** The material instance that renders the channel texture, or null until UpdateRenderTexture has run. */
	UMaterialInstanceDynamic* GetMaterialInstance() const { return MID; }

	TArray<uint8> ChannelTable;
	FVector2f ChannelTexcoordDesc = FVector2f::ZeroVector;

	UPROPERTY()
	TObjectPtr<UTexture> ChannelTexture = nullptr;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MID = nullptr;

	TOptional<FChannelTextureRenderer::FChannelRenderUVMeshTopology> CachedUVTopology;
	FUVTopologyKey CachedUVTopologyKey;
};

/**
* Implemented by tool targets that can render a MeshPartition material preview, so a tool can push the channel
*  packing data to its preview component without knowing the concrete target class.
*/
UINTERFACE(MinimalAPI)
class UMeshPartitionChannelPreviewProvider : public UInterface
{
	GENERATED_BODY()
};

class IMeshPartitionChannelPreviewProvider
{
	GENERATED_BODY()

public:
	/** Push the channel packing / texcoord data needed by the MeshPartition material to a preview primitive. */
	virtual void ConfigurePreviewForRendering(UPrimitiveComponent* InPrimitiveComponent) const = 0;

	/**
	* Re-rasterize the channel texture from InPreviewMesh's weight layers and refresh the material instance.
	*/
	virtual void UpdateChannelPreviewTexture(const UE::Geometry::FDynamicMesh3& InPreviewMesh) = 0;
};

} // namespace UE::MeshPartition

#undef UE_API
