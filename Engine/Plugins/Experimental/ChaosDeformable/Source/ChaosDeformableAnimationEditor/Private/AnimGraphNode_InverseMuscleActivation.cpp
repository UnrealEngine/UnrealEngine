// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimGraphNode_InverseMuscleActivation.h"

#include "Kismet2/CompilerResultsLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimGraphNode_InverseMuscleActivation)

#define LOCTEXT_NAMESPACE "AnimGraphNode_InverseMuscleActivation"

FText UAnimGraphNode_InverseMuscleActivation::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("NodeTitle", "Inverse Muscle Activation");
}

FText UAnimGraphNode_InverseMuscleActivation::GetTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Computes the muscle activations that statically hold the current pose against gravity and external forces, from the baked flesh muscles of a deformable asset, and writes them as animation curves (one per muscle MuscleActivationCurveName), e.g. as ML Deformer inputs.");
}

FText UAnimGraphNode_InverseMuscleActivation::GetMenuCategory() const
{
	return LOCTEXT("NodeCategory", "Chaos Deformable");
}

void UAnimGraphNode_InverseMuscleActivation::ValidateAnimNodeDuringCompilation(USkeleton* ForSkeleton, FCompilerResultsLog& MessageLog)
{
	Super::ValidateAnimNodeDuringCompilation(ForSkeleton, MessageLog);

	if (!Node.DeformableAsset)
	{
		MessageLog.Warning(*LOCTEXT("NoDeformableAsset", "@@ has no deformable asset; it passes the pose through.").ToString(), this);
	}
}

#undef LOCTEXT_NAMESPACE
