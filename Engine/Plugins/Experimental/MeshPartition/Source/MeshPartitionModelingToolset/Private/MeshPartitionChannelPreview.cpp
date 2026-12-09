// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionChannelPreview.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h" // FDynamicMeshUVOverlay
#include "Engine/Texture.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProfilingDebugging/CpuProfilerTrace.h" // TRACE_CPUPROFILER_EVENT_SCOPE
#include "MeshPartitionChannel.h" // FChannelPacking
#include "MeshPartitionChannelCollection.h" // FChannelTextureRenderer, FSectionChannels
#include "MeshPartitionDefinition.h" // UMeshPartitionDefinition, ChannelTextureParameterName
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionEditorUtils.h" // EditorUtils::GetOrCreateMaterialInstance

using namespace UE::Geometry;

namespace UE::MeshPartition
{

namespace MeshPartitionChannelPreviewLocals
{
	FMeshPartitionChannelPreview::FUVTopologyKey MakeUVTopologyKey(const FDynamicMesh3&	InPreviewMesh,
																   const FVector&		InScale,
																   const float			InTexelSize,
																   const bool			bInSeamErasure)
	{
		const FDynamicMeshUVOverlay* UVOverlay = InPreviewMesh.HasAttributes() && (InPreviewMesh.Attributes()->NumUVLayers() > 0)
												 ? InPreviewMesh.Attributes()->GetUVLayer(0)
												 : nullptr;

		FMeshPartitionChannelPreview::FUVTopologyKey Key;

		Key.Mesh = &InPreviewMesh;
		Key.bCanTrackTopology = InPreviewMesh.HasTopologyChangeStampEnabled();
		Key.TopologyChangeStamp = Key.bCanTrackTopology ? InPreviewMesh.GetTopologyChangeStamp() : 0;
		Key.bHasUVLayer = (UVOverlay != nullptr);
		Key.VertexCount = InPreviewMesh.VertexCount();
		Key.TriangleCount = InPreviewMesh.TriangleCount();
		Key.UVElementCount = UVOverlay ? UVOverlay->ElementCount() : 0;
		Key.MaxVertexID = InPreviewMesh.MaxVertexID();
		Key.MaxTriangleID = InPreviewMesh.MaxTriangleID();
		Key.MaxUVElementID = UVOverlay ? UVOverlay->MaxElementID() : 0;
		Key.Scale = InScale;
		Key.TexelSize = InTexelSize;
		Key.bSeamErasure = bInSeamErasure;

		return Key;
	}
} // namespace MeshPartitionChannelPreviewLocals

void FMeshPartitionChannelPreview::UpdateRenderTexture(const FDynamicMesh3& 			InPreviewMesh,
													   UMeshPartitionEditorComponent* 	InEditorComponent,
													   const FTransform& 				InPreviewTransform,
													   UObject* 						InOuter)
{
	if (!InEditorComponent)
	{
		return;
	}

	const UMeshPartitionDefinition* Definition = InEditorComponent->GetMegaMeshDefinition()
												 ? InEditorComponent->GetMegaMeshDefinition()
												 : UMeshPartitionDefinition::GetDefaultMegaMeshDefinition();

	const MeshPartition::FChannelMap ChannelMap = Definition->GetChannelMap();
	const float ChannelTexelSize = Definition->GetChannelTexelSize();
	const TextureGroup ChannelTextureGroup = Definition->GetChannelTextureGroup();
	// Seam erasure setup is only affordable once per topology. Meshes without topology tracking rebuild it every update.
	const bool bSeamErasure = Definition->GetChannelSeamErasure() && InPreviewMesh.HasTopologyChangeStampEnabled();
	constexpr bool bDownloadToAsset = false;
	const FUVTopologyKey TopologyKey = MeshPartitionChannelPreviewLocals::MakeUVTopologyKey(InPreviewMesh, InPreviewTransform.GetScale3D(), ChannelTexelSize, bSeamErasure);
	const bool bReuseCachedTopology = CachedUVTopology.IsSet() && TopologyKey.bCanTrackTopology && (CachedUVTopologyKey == TopologyKey);

	if (!bReuseCachedTopology)
	{
		CachedUVTopology = FChannelTextureRenderer::GenerateUVMeshTopology(InPreviewMesh, InPreviewTransform.GetScale3D(), ChannelTexelSize, bSeamErasure);
		CachedUVTopologyKey = TopologyKey;
	}

	if (!TopologyKey.bHasUVLayer || CachedUVTopology->Indices.IsEmpty())
	{
		return;
	}

	UTexture* PreviousChannelTexture = ChannelTexture;

	Tasks::TTask<MeshPartition::FSectionChannels> RenderSectionChannels = FChannelTextureRenderer::BuildTextureForSectionWithCachedTopology(
		InPreviewMesh,
		CachedUVTopology.GetValue(),
		InOuter,
		bDownloadToAsset,
		ChannelMap,
		ChannelTextureGroup,
		Definition->GetChannelMaxSupersampleResolution(),
		PreviousChannelTexture);

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::FMeshPartitionChannelPreview::WaitForChannelTexture);
		RenderSectionChannels.Wait();
	}

	MeshPartition::FSectionChannels SectionChannels = MoveTemp(RenderSectionChannels.GetResult());
	ChannelTable = MoveTemp(SectionChannels.Table);
	ChannelTexture = SectionChannels.Texture.Get();
	ChannelTexcoordDesc = SectionChannels.TexcoordMetrics;

	MID = MeshPartition::EditorUtils::GetOrCreateMaterialInstance(MID, InEditorComponent->GetEditorOverrideMaterial(), InOuter, TEXT("ModifierToolTargetMID"), RF_Transient);
	MID->SetTextureParameterValue(UE::MeshPartition::ChannelTextureParameterName, ChannelTexture);

	// The previous texture was replaced (its shape changed, or no channel is active anymore). Free its GPU memory now rather than
	//  at the next GC. Only textures we own are released; this excludes the shared default texture.
	if (PreviousChannelTexture && (PreviousChannelTexture != ChannelTexture) && (PreviousChannelTexture->GetOuter() == InOuter))
	{
		PreviousChannelTexture->ReleaseResource();
	}
}

void FMeshPartitionChannelPreview::ConfigurePreviewForRendering(UPrimitiveComponent* InPrimitiveComponent) const
{
	FChannelPacking::SetCustomPrimitiveData(InPrimitiveComponent, ChannelTable, ChannelTexcoordDesc);
}

} // namespace UE::MeshPartition
