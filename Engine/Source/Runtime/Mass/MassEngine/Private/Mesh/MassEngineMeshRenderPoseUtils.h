// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityQuery.h"
#include "Mass/EntityView.h"
#include "Mass/ExecutionContext.h"
#include "MassEngineRenderPoseUtils.h"
#include "Math/Transform.h"
#include "Mesh/MassRenderTransformFragments.h"

namespace UE::MassEngine::Mesh
{
	/** The world transform a mesh is rendered at: its override when it has one, else the entity's render pose. */
	inline FTransform GetMeshRenderTransform(const FMassEntityView& View)
	{
		const FMassMeshRenderTransformOverrideFragment* RenderTransformOverrideFragment = View.GetFragmentDataPtr<FMassMeshRenderTransformOverrideFragment>();
		return RenderTransformOverrideFragment
			? RenderTransformOverrideFragment->Transform
			: UE::MassEngine::RenderPose::GetRenderTransform(View);
	}

	/** Whether the mesh behind View is rendered away from the simulated pose: it has an override, or its entity carries a render offset. */
	inline bool HasRenderOnlyPose(const FMassEntityView& View)
	{
		return View.GetFragmentDataPtr<FMassMeshRenderTransformOverrideFragment>() != nullptr || View.GetFragmentDataPtr<FMassRenderOffsetFragment>() != nullptr;
	}

	/** Requires what FMeshRenderPoseChunkView reads on top of UE::MassEngine::RenderPose::AddRequirements. */
	inline void AddMeshRenderTransformOverrideRequirement(FMassEntityQuery& Query)
	{
		Query.AddRequirement<FMassMeshRenderTransformOverrideFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	}

	/**
	 * GetMeshRenderTransform for every entity of a chunk, at the cost of one fragment lookup for the chunk.
	 * Every entity of a chunk has the same fragments, so the override and the render offset are looked up once and then read by index.
	 * The chunk comes from a query that went through both requirement functions.
	 */
	struct FMeshRenderPoseChunkView
	{
		explicit FMeshRenderPoseChunkView(const FMassExecutionContext& Context)
			: RenderPoseView(Context)
			, RenderTransformOverrideFragments(Context.GetFragmentView<FMassMeshRenderTransformOverrideFragment>())
		{
		}

		FTransform GetMeshRenderTransform(const int32 EntityIndex) const
		{
			return RenderTransformOverrideFragments.IsEmpty()
				? RenderPoseView.GetRenderTransform(EntityIndex)
				: RenderTransformOverrideFragments[EntityIndex].Transform;
		}

		UE::MassEngine::RenderPose::FChunkView RenderPoseView;

		/** Empty for a chunk whose archetype has no mesh override. */
		TConstArrayView<FMassMeshRenderTransformOverrideFragment> RenderTransformOverrideFragments;
	};
} // UE::MassEngine::Mesh
