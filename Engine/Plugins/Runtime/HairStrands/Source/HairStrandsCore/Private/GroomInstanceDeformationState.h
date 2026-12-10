// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/ArrayView.h"
#include "GroomCacheData.h"
#include "HairStrandsInterface.h"
#include "RenderGraphFwd.h"

class FGlobalShaderMap;
class FSkeletalMeshLODRenderData;
struct FShaderPrintData;
struct FHairGroupInstance;
struct FRDGHairStrandsCullingData;

/**
 * Per-instance, per-frame deformation inputs and which interpolation passes they need. Single source for GroomManager and the GPU test hooks,
 * so both issue the same passes for the same instance state.
 */
struct FHairInstanceDeformationState
{
	int32 HairLODIndex = -1;
	int32 MeshLODIndex = -1;
	EGroomCacheType ActiveGroomCacheType = EGroomCacheType::None;
	EHairBindingType BindingType = EHairBindingType::NoneBinding;
	bool bSimulationEnable = false;
	bool bDeformationEnable = false;
	bool bGlobalDeformationEnable = false;

	bool UsesGuideCache() const
	{
		return ActiveGroomCacheType == EGroomCacheType::Guides;
	}

	bool NeedsGuideMeshUpdate() const
	{
		return MeshLODIndex >= 0 && BindingType == EHairBindingType::Skinning && (bGlobalDeformationEnable || bSimulationEnable || bDeformationEnable || UsesGuideCache());
	}

	bool NeedsGuideRBFSamples() const
	{
		return NeedsGuideMeshUpdate() && bGlobalDeformationEnable;
	}

	/** A guide cache writes its own offset. */
	bool NeedsGuideGPUPositionOffset() const
	{
		return NeedsGuideMeshUpdate() && !UsesGuideCache();
	}

	bool NeedsGuideCPUPositionOffset() const
	{
		return MeshLODIndex >= 0 && BindingType != EHairBindingType::Skinning && !UsesGuideCache() && (bSimulationEnable || bDeformationEnable);
	}

	/** Strands root triangles follow the mesh with skinning, and with RBF in any binding. */
	bool NeedsRenRootUpdate() const
	{
		return MeshLODIndex >= 0 && (BindingType == EHairBindingType::Skinning || bGlobalDeformationEnable);
	}

	bool NeedsStrandsCPUPositionOffset() const
	{
		return MeshLODIndex >= 0 && BindingType != EHairBindingType::Skinning && (bSimulationEnable || bDeformationEnable);
	}
};

/** Reads the instance's public data for this frame. */
void InitHairInstanceDeformationState(FHairInstanceDeformationState& Out, const FHairGroupInstance& Instance);

/** Guides follow the RBF deformation only when nothing else (simulation, deformer, guide cache) drives them. Reads Instance.Guides flags, not the state. */
bool NeedsGuideRBFDeformation(const FHairGroupInstance& Instance);

struct FHairStrandsInterpolationGuides
{
	bool bValidGuide = false;
	bool bUseSingleGuide = false;
	bool bHasSkinning = false;
};

FHairStrandsInterpolationGuides GetStrandsInterpolationGuides(const FHairGroupInstance& Instance, const FHairInstanceDeformationState& State, bool bNeedDeformation);

// Guide passes. Each checks its predicate; the position offset passes leave their outputs in external SRV access (read by Niagara).
void AddGuideMeshTrianglesPass(FRDGBuilder& GraphBuilder, FGlobalShaderMap* ShaderMap, FHairGroupInstance& Instance, const FHairInstanceDeformationState& State, const FHairMeshLODData& MeshLODData);
void AddGuideInitRBFSamplesPass(FRDGBuilder& GraphBuilder, FGlobalShaderMap* ShaderMap, FHairGroupInstance& Instance, const FHairInstanceDeformationState& State, const FHairMeshLODData& MeshLODData);
void AddGuideUpdateRBFSamplesPass(FRDGBuilder& GraphBuilder, FGlobalShaderMap* ShaderMap, FHairGroupInstance& Instance, const FHairInstanceDeformationState& State, const FHairMeshLODData& MeshLODData);
void AddGuideGPUPositionOffsetPass(FRDGBuilder& GraphBuilder, FGlobalShaderMap* ShaderMap, FHairGroupInstance& Instance, const FHairInstanceDeformationState& State);
void AddGuideCPUPositionOffsetPass(FRDGBuilder& GraphBuilder, FGlobalShaderMap* ShaderMap, FHairGroupInstance& Instance, const FHairInstanceDeformationState& State);
void AddGuideRBFDeformationPass(FRDGBuilder& GraphBuilder, FGlobalShaderMap* ShaderMap, FHairGroupInstance& Instance, const FHairInstanceDeformationState& State);

// Strands passes. Each checks its state predicate and appends the buffers to transition into Transitions; the caller issues the transition pass.
void AddStrandsMeshTrianglesPass(FRDGBuilder& GraphBuilder, FGlobalShaderMap* ShaderMap, FHairGroupInstance& Instance, const FHairInstanceDeformationState& State, const FHairMeshLODData& MeshLODData, TArray<FRDGBufferSRVRef>& Transitions);
void AddStrandsGPUPositionOffsetPass(FRDGBuilder& GraphBuilder, FGlobalShaderMap* ShaderMap, FHairGroupInstance& Instance, const FHairInstanceDeformationState& State, TArray<FRDGBufferSRVRef>& Transitions);
void AddStrandsCPUPositionOffsetPass(FRDGBuilder& GraphBuilder, FGlobalShaderMap* ShaderMap, FHairGroupInstance& Instance, const FHairInstanceDeformationState& State, TArray<FRDGBufferSRVRef>& Transitions);

/** Guides -> strands interpolation of one instance, with the argument selection GroomManager uses. ShaderPrintData may be null. */
void AddStrandsInterpolationPass(
	FRDGBuilder& GraphBuilder,
	FGlobalShaderMap* ShaderMap,
	EShaderPlatform ShaderPlatform,
	const FShaderPrintData* ShaderPrintData,
	FHairGroupInstance& Instance,
	const FHairInstanceDeformationState& State,
	const FHairStrandsInterpolationGuides& Guides,
	uint32 ActivePointCount,
	uint32 ActiveCurveCount,
	const FRDGHairStrandsCullingData& CullingData,
	FRDGBufferSRVRef PositionOffsetSRV,
	FRDGBufferSRVRef DeformerPositionSRV,
	FRDGBufferUAVRef PositionUAV);

/** Mesh sections of a manually skinned LOD, reading positions from the given deformed buffers. */
void FillHairMeshLODSections(
	const FSkeletalMeshLODRenderData& LODData,
	int32 LODIndex,
	TConstArrayView<uint32> UniqueSections,
	FRDGBufferSRVRef DeformedPositionSRV,
	FRDGBufferSRVRef DeformedPreviousPositionSRV,
	FRDGBufferSRVRef DeformedTangentSRV,
	FCachedGeometry& Out);
