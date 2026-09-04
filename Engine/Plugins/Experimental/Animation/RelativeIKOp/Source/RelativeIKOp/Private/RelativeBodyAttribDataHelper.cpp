// Copyright Epic Games, Inc. All Rights Reserved.

#include "RelativeBodyAttribDataHelper.h"

#include "Animation/AttributesContainer.h"
#include "Animation/AttributesRuntime.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"

bool FRelativeBodyAttribDataLoader::LoadAttribData(FRelativeBodyGraphData& OutGraphData, FRelativeBodyFrameData& OutFrameData, int32 RootBoneIndex, const USkeletalMeshComponent& SourceMeshComponent)
{
	const UE::Anim::FMeshAttributeContainer& Attribs = SourceMeshComponent.GetCustomAttributes();
	
	UE::Anim::FAttributeId GraphAttribId(FRelativeBodyGraphData::GetAttributeName(), RootBoneIndex, UE::Anim::BoneAttributeNamespace);
	UE::Anim::FAttributeId FrameAttribId(FRelativeBodyFrameData::GetAttributeName(), RootBoneIndex, UE::Anim::BoneAttributeNamespace);
	
	const FRelativeBodyGraphData* GraphData = Attribs.Find<FRelativeBodyGraphData>(GraphAttribId);
	if (!GraphData)
	{
		return false;
	}
	
	const FRelativeBodyFrameData* FrameData = Attribs.Find<FRelativeBodyFrameData>(FrameAttribId);
	if (!FrameData)
	{
		return false;
	}
	
	// Verify we've loaded compatible frame/graph data
	if (FrameData->LocalPairPts.Num() != GraphData->EdgeNodes.Num())
	{
		return false;
	}
	
	OutGraphData = *GraphData;
	OutFrameData = *FrameData;
	
	return true;
}

#if WITH_EDITOR

bool FRelativeBodyAttribDataLoader::LoadAttribDataFromSequence(FRelativeBodyGraphData& OutGraphData, FRelativeBodyFrameData& OutFrameData, int32 RootBoneIndex, UAnimSequence* Sequence, float FrameTime)
{
	if (!Sequence)
	{
		return false;
	}
	
	const IAnimationDataModel* Model = Sequence->GetDataModel();
	if (!Model)
	{
		return false;
	}

	const FName RootBoneName = Sequence->GetSkeleton()->GetReferenceSkeleton().GetBoneName(RootBoneIndex);

	const FAnimationAttributeIdentifier GraphAtribId = UAnimationAttributeIdentifierExtensions::CreateAttributeIdentifier(
		Sequence, FRelativeBodyGraphData::GetAttributeName(), RootBoneName, FRelativeBodyGraphData::StaticStruct());
	
	const FAnimatedBoneAttribute* GraphAttr = Model->FindAttribute(GraphAtribId);
	if (!GraphAttr)
	{
		return false;
	}

	const FAnimationAttributeIdentifier FrameAttribId = UAnimationAttributeIdentifierExtensions::CreateAttributeIdentifier(
		Sequence, FRelativeBodyFrameData::GetAttributeName(), RootBoneName, FRelativeBodyFrameData::StaticStruct());
	
	const FAnimatedBoneAttribute* FrameAttr = Model->FindAttribute(FrameAttribId);
	if (!FrameAttr)
	{
		return false;
	}

	OutGraphData = GraphAttr->Curve.Evaluate<FRelativeBodyGraphData>(0.0f);
	OutFrameData = FrameAttr->Curve.Evaluate<FRelativeBodyFrameData>(FrameTime);
	return true;
}

#endif // WITH_EDITOR
