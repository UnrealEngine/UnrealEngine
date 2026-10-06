// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

struct FMassEntityQuery;
struct FMassRenderStateBinding;

namespace UE::MassEngine::RenderState
{
	/**
	 * The fragments an entity authors to present a static mesh:
	 * the mesh, its visualization flags, and optionally its material overrides and editor visualization state.
	 * Shared with UMassInstantiateStaticMeshAndCreateISMRenderStateProcessor, whose ISM candidates author the same set.
	 */
	void ConfigureStaticMeshAuthoredRequirements(FMassEntityQuery& Query);

	/**
	 * The static mesh kind: one FStaticMeshSceneProxy per entity, through FMassStaticMeshRenderStateHelper.
	 * Entities tagged FMassRenderISMCandidateTag are left to the ISM batching processor.
	 */
	const FMassRenderStateBinding& GetStaticMeshBinding();
}
