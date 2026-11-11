// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Mass/EntityElementTypes.h"
#include "Mass/EntityFragments.h"
#include "Math/Quat.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"

#include "MassRenderTransformFragments.generated.h"

namespace UE::Mass::Signals
{
	/**
	 * The render-only pose (FMassRenderTransformOverrideFragment) changed while the simulated transform did not.
	 * Only render states consume it, so navigation and audio never re-read an unchanged simulated pose.
	 */
	inline const FName RenderTransformChanged = FName(TEXT("RenderTransformChanged"));
} // UE::Mass::Signals

/**
 * Render-only pose a render state draws in place of FTransformFragment, for client-side smoothing or presentation.
 * An override replaces the simulated transform, and an offset composes over the override or the simulated transform.
 * FTransformFragment stays the simulated pose: physics, audio, navigation and gameplay bounds never read this fragment.
 * Present only while an override or an offset is active.
 * A change is followed by a RenderTransformChanged signal so render states redraw.
 */
USTRUCT()
struct FMassRenderTransformOverrideFragment : public FMassFragment
{
	GENERATED_BODY()

	/** World transform drawn in place of the simulated one while bOverrideTransform is set. */
	UPROPERTY(VisibleAnywhere, Category = Debug)
	FTransform Transform;

	/** World translation added to the drawn pose while bApplyOffset is set. */
	UPROPERTY(VisibleAnywhere, Category = Debug)
	FVector OffsetTranslation = FVector::ZeroVector;

	/** Rotation applied about the drawn pose while bApplyOffset is set. */
	UPROPERTY(VisibleAnywhere, Category = Debug)
	FQuat OffsetRotation = FQuat::Identity;

	UPROPERTY(VisibleAnywhere, Category = Debug)
	bool bOverrideTransform = false;

	UPROPERTY(VisibleAnywhere, Category = Debug)
	bool bApplyOffset = false;
};

namespace UE::MassEngine::Mesh
{
	/**
	 * Composes a render-only offset over a drawn pose: a world translation, and a rotation about the pose.
	 * Shared with mesh_component::GetRenderTransform so both render paths draw the same pose.
	 */
	inline void ApplyRenderOffset(FTransform& InOutTransform, const FVector& Translation, const FQuat& Rotation)
	{
		InOutTransform.SetLocation(InOutTransform.GetLocation() + Translation);
		InOutTransform.SetRotation((Rotation * InOutTransform.GetRotation()).GetNormalized());
	}

	/** The world transform a render state draws for a simulated transform and the entity's render-only pose. */
	inline FTransform ComposeRenderTransform(const FTransform& SimulatedTransform, const FMassRenderTransformOverrideFragment& RenderTransformOverrideFragment)
	{
		FTransform Transform = RenderTransformOverrideFragment.bOverrideTransform ? RenderTransformOverrideFragment.Transform : SimulatedTransform;
		if (RenderTransformOverrideFragment.bApplyOffset)
		{
			ApplyRenderOffset(Transform, RenderTransformOverrideFragment.OffsetTranslation, RenderTransformOverrideFragment.OffsetRotation);
		}
		return Transform;
	}

	/** The world transform a render state draws: the render-only pose when the entity carries one, else the simulated transform. */
	inline FTransform GetRenderTransform(const FTransformFragment& TransformFragment, const FMassRenderTransformOverrideFragment* RenderTransformOverrideFragment)
	{
		return RenderTransformOverrideFragment
			? ComposeRenderTransform(TransformFragment.GetTransform(), *RenderTransformOverrideFragment)
			: TransformFragment.GetTransform();
	}

	/** Chunk form of GetRenderTransform; RenderTransformOverrideFragments is empty for a chunk whose archetype has no render-only pose. */
	inline FTransform GetRenderTransform(TConstArrayView<FTransformFragment> TransformFragments
		, TConstArrayView<FMassRenderTransformOverrideFragment> RenderTransformOverrideFragments
		, const int32 EntityIndex)
	{
		return RenderTransformOverrideFragments.IsEmpty()
			? TransformFragments[EntityIndex].GetTransform()
			: ComposeRenderTransform(TransformFragments[EntityIndex].GetTransform(), RenderTransformOverrideFragments[EntityIndex]);
	}
} // UE::MassEngine::Mesh
