// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityQuery.h"
#include "Mass/ExecutionContext.h"
#include "MassEngineRenderPoseFragments.h"
#include "MassEngineTypes.h"
#include "Math/Transform.h"
#include "UObject/NameTypes.h"

/** Everything a consumer of an entity's render pose needs: what to require, what to read and which signals to take. */
namespace UE::MassEngine::RenderPose
{
	/** Moves a simulated pose to the render pose. */
	inline void ApplyOffset(FTransform& InOutTransform, const FMassRenderOffsetFragment& RenderOffsetFragment)
	{
		InOutTransform.SetLocation(InOutTransform.GetLocation() + RenderOffsetFragment.Translation);
		InOutTransform.SetRotation((RenderOffsetFragment.Rotation * InOutTransform.GetRotation()).GetNormalized());
		InOutTransform.SetScale3D(InOutTransform.GetScale3D() + RenderOffsetFragment.Scale);
	}

	/** The entity's render pose: its simulated pose, moved by the render offset when it carries one. */
	inline FTransform GetRenderTransform(const FTransformFragment& TransformFragment, const FMassRenderOffsetFragment* RenderOffsetFragment)
	{
		FTransform Transform = TransformFragment.GetTransform();
		if (RenderOffsetFragment)
		{
			ApplyOffset(Transform, *RenderOffsetFragment);
		}
		return Transform;
	}

	/** Requires what FChunkView reads: the simulated pose, and the render offset where the archetype has one. */
	inline void AddRequirements(FMassEntityQuery& Query)
	{
		Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
		Query.AddRequirement<FMassRenderOffsetFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	}

	/**
	 * GetRenderTransform for every entity of a chunk, at the cost of one fragment lookup for the chunk.
	 * Every entity of a chunk has the same fragments, so the render offset is looked up once and then read by index.
	 * The chunk comes from a query that went through AddRequirements.
	 */
	struct FChunkView
	{
		explicit FChunkView(const FMassExecutionContext& Context)
			: TransformFragments(Context.GetFragmentView<FTransformFragment>())
			, RenderOffsetFragments(Context.GetFragmentView<FMassRenderOffsetFragment>())
		{
		}

		FTransform GetRenderTransform(const int32 EntityIndex) const
		{
			return RenderPose::GetRenderTransform(TransformFragments[EntityIndex], RenderOffsetFragments.IsEmpty() ? nullptr : &RenderOffsetFragments[EntityIndex]);
		}

		TConstArrayView<FTransformFragment> TransformFragments;

		/** Empty for a chunk whose archetype has no render offset. */
		TConstArrayView<FMassRenderOffsetFragment> RenderOffsetFragments;
	};

	/** The signals after which a render pose is read again. */
	inline TConstArrayView<FName> GetSignals()
	{
		static const FName Signals[] =
		{
			UE::Mass::Signals::TransformChanged,
			UE::Mass::Signals::RenderTransformChanged,
		};
		return Signals;
	}

	/** How many of an entity's signals are render pose signals, so a consumer can tell a pure move from a move with other changes. */
	inline int32 CountSignals(const TConstArrayView<FName> SignalsForEntity)
	{
		int32 NumSignals = 0;
		for (const FName Signal : GetSignals())
		{
			NumSignals += SignalsForEntity.Contains(Signal) ? 1 : 0;
		}
		return NumSignals;
	}
} // UE::MassEngine::RenderPose
